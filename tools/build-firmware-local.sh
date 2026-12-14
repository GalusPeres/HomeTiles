#!/usr/bin/env bash
set -Eeuo pipefail

# HomeTiles local firmware build for CachyOS / Linux.
# Default target: Waveshare ESP32-S3 Touch LCD 7"

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/.." && pwd)"

PROFILE="waveshare_s3_touch_lcd_7"
OUTPUT_DIR=""
BUILD_PATH=""
CLEAN=0
SKIP_TESTS=0
PRINT_FQBN=0
EXTRA_DEFINES=()
DEBUG_LEVEL=""

LVGL_VERSION="9.6.0"
LVGL_LIBRARY="$HOME/Arduino/lvgl-${LVGL_VERSION}/lvgl"

SKETCH_PROFILES="$REPO_ROOT/sketch.yaml"
HIDDEN_PROFILES="$REPO_ROOT/sketch.yaml.hometiles-local-build"

ARDUINO_CLI="$(command -v arduino-cli || true)"
NODE="$(command -v node || true)"

die() {
    echo "ERROR: $*" >&2
    exit 1
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --output-dir)
            OUTPUT_DIR="$2"; shift 2 ;;
        --build-path)
            BUILD_PATH="$2"; shift 2 ;;
        --extra-define)
            EXTRA_DEFINES+=("$2"); shift 2 ;;
        --debug-level)
            DEBUG_LEVEL="$2"; shift 2 ;;
        --clean)
            CLEAN=1; shift ;;
        --skip-tests)
            SKIP_TESTS=1; shift ;;
        --print-fqbn)
            PRINT_FQBN=1; shift ;;
        --help|-h)
            cat <<'EOF'
Usage:
  tools/build-firmware-local.sh [options]

Options:
  --output-dir DIR     Firmware output directory
  --build-path DIR     Persistent Arduino build cache
  --extra-define NAME  Extra compiler define (repeatable)
  --debug-level LEVEL  Override the Arduino core debug level of the profile:
                       none, error, warn, info, debug or verbose
                       (changes only the DebugLevel FQBN menu option)
  --clean              Force a clean Arduino build
  --skip-tests         Skip the host regression suite
  --print-fqbn         Print the resolved FQBN and exit (no build)
  --help               Show this help

Target profile: waveshare_s3_touch_lcd_7
EOF
            exit 0 ;;
        *)
            die "Unknown option: $1" ;;
    esac
done

if [[ -n "$DEBUG_LEVEL" ]]; then
    case "$DEBUG_LEVEL" in
        none|error|warn|info|debug|verbose) ;;
        *)
            die "Invalid debug level: $DEBUG_LEVEL (expected none, error, warn, info, debug or verbose)." ;;
    esac
fi

# Read the FQBN for the selected profile from sketch.yaml and apply the
# optional DebugLevel override. Only that single menu token may change:
# partition scheme, flash mode/size, PSRAM, cores and upload settings must
# stay byte-identical. [^,]* is used inside a sed expression because a bash
# glob replacement would let its trailing * cross the separating commas and
# drop every option that follows DebugLevel.
resolve_fqbn() {
    local fqbn new_fqbn old_rest new_rest

    [[ -f "$SKETCH_PROFILES" ]] || die "Missing sketch.yaml."

    fqbn="$(awk -v profile="$PROFILE" '
        /^  [^:]+:[[:space:]]*$/ {
            name=$0
            sub(/^  /, "", name)
            sub(/:[[:space:]]*$/, "", name)
            inside=(name == profile)
            next
        }
        inside && /^    fqbn:[[:space:]]*/ {
            sub(/^    fqbn:[[:space:]]*/, "")
            print
            exit
        }
    ' "$SKETCH_PROFILES")"

    [[ -n "$fqbn" ]] || die "Could not find FQBN for $PROFILE in sketch.yaml."

    if [[ -n "$DEBUG_LEVEL" ]]; then
        [[ "$fqbn" == *DebugLevel=* ]] ||
            die "FQBN for $PROFILE does not contain a DebugLevel option: $fqbn"

        new_fqbn="$(printf '%s' "$fqbn" |
            sed -E "s/(^|,)DebugLevel=[^,]*(,|\$)/\1DebugLevel=$DEBUG_LEVEL\2/")"

        [[ "$new_fqbn" == *"DebugLevel=$DEBUG_LEVEL"* ]] ||
            die "Could not set DebugLevel=$DEBUG_LEVEL in the FQBN: $fqbn"

        # Remove the DebugLevel token from both strings and compare the rest,
        # so a rewrite that drops or reorders another option is rejected.
        old_rest="$(printf '%s' "$fqbn" |
            sed -E 's/(^|,)DebugLevel=[^,]*(,|$)/\1\2/; s/^,//; s/,,/,/g; s/,$//')"
        new_rest="$(printf '%s' "$new_fqbn" |
            sed -E 's/(^|,)DebugLevel=[^,]*(,|$)/\1\2/; s/^,//; s/,,/,/g; s/,$//')"

        [[ "$old_rest" == "$new_rest" ]] ||
            die "DebugLevel override changed other FQBN options: $fqbn -> $new_fqbn"

        fqbn="$new_fqbn"
    fi

    printf '%s\n' "$fqbn"
}

if [[ "$PRINT_FQBN" -eq 1 ]]; then
    resolve_fqbn
    exit 0
fi

[[ -n "$ARDUINO_CLI" ]] || die "arduino-cli was not found."
[[ -n "$NODE" ]] || die "Node.js was not found."
[[ -f "$SKETCH_PROFILES" ]] || die "Missing sketch.yaml."
[[ ! -e "$HIDDEN_PROFILES" ]] || die "Temporary profile file already exists: $HIDDEN_PROFILES"

# Select library directory.
if [[ -d "$REPO_ROOT/third_party" ]] &&
   find "$REPO_ROOT/third_party" -maxdepth 2 -name library.properties -print -quit | grep -q .; then
    LIBRARIES="$REPO_ROOT/third_party"
else
    LIBRARIES="$HOME/Arduino/libraries"
fi

[[ -d "$LIBRARIES" ]] || die "Arduino library directory not found: $LIBRARIES"
[[ -f "$LVGL_LIBRARY/library.properties" ]] || die "LVGL $LVGL_VERSION not found at $LVGL_LIBRARY"

grep -Fxq "version=$LVGL_VERSION" "$LVGL_LIBRARY/library.properties" ||
    die "The LVGL library at $LVGL_LIBRARY is not version $LVGL_VERSION."

echo "Repository: $REPO_ROOT"
echo "Profile:    $PROFILE"
echo "Libraries:  $LIBRARIES"
echo "LVGL:       $LVGL_LIBRARY"
if [[ -n "$DEBUG_LEVEL" ]]; then
    echo "DebugLevel: $DEBUG_LEVEL (diagnostic build)"
else
    echo "DebugLevel: unchanged from sketch.yaml"
fi

# Validate device profile.
PROFILE_JSON="$("$NODE" "$SCRIPT_DIR/device-catalog.js" --profile "$PROFILE")" ||
    die "Invalid build profile: $PROFILE"

BUILD_DEFINE="$("$NODE" -e 'const p=JSON.parse(process.argv[1]); process.stdout.write(p.define)' "$PROFILE_JSON")"
CHIP_FAMILY="$("$NODE" -e 'const p=JSON.parse(process.argv[1]); process.stdout.write(p.chipFamily)' "$PROFILE_JSON")"

# S3 RGB panels keep their frame alignment after lost DMA EOF interrupts:
# tools/esp-idf-3.3.7-s3-lcd-resync/README.md.
if [[ "$CHIP_FAMILY" == "ESP32-S3" ]]; then
    "$SCRIPT_DIR/apply-s3-lcd-resync-local.sh"
fi

"$NODE" "$SCRIPT_DIR/generate-device-profiles.mjs" --check ||
    die "Generated device profiles are stale."

"$NODE" "$SCRIPT_DIR/generate-web-assets.mjs" --check ||
    die "WebUI asset verification failed. Run npm ci --ignore-scripts and node tools/generate-web-assets.mjs."

if [[ "$SKIP_TESTS" -eq 0 ]]; then
    "$NODE" "$SCRIPT_DIR/run-tests.mjs" ||
        die "Host regression suite failed."
fi

# Resolve the FQBN for the selected profile, applying the optional DebugLevel
# override. Every other menu option stays exactly as recorded in sketch.yaml.
FQBN="$(resolve_fqbn)"

# Persistent build directory. A different debug level produces different
# CORE_DEBUG_LEVEL objects, so it gets its own cache and output directory
# instead of mixing stale objects into the release cache.
DEBUG_SUFFIX=""
if [[ -n "$DEBUG_LEVEL" ]]; then
    DEBUG_SUFFIX="-debug-$DEBUG_LEVEL"
fi

if [[ -z "$BUILD_PATH" ]]; then
    DEFINE_KEY="$(printf '%s\n' "${EXTRA_DEFINES[@]}" | sort | paste -sd, -)"
    SUFFIX=""
    if [[ -n "$DEFINE_KEY" ]]; then
        SUFFIX="-$(
            printf '%s' "$DEFINE_KEY" |
                sha256sum |
                cut -c1-8
        )"
    fi
    BUILD_PATH="$HOME/.cache/arduino/hometiles-lvgl96-${PROFILE}${SUFFIX}${DEBUG_SUFFIX}"
fi

LVGL_MARKER="$BUILD_PATH/hometiles-lvgl-version.txt"

if [[ -f "$BUILD_PATH/build.options.json" ]]; then
    [[ -f "$LVGL_MARKER" ]] &&
    [[ "$(tr -d '\r\n' < "$LVGL_MARKER")" == "$LVGL_VERSION" ]] ||
        die "Build cache was not built with LVGL $LVGL_VERSION. Use a separate --build-path."
fi

mkdir -p "$BUILD_PATH"
printf '%s' "$LVGL_VERSION" > "$LVGL_MARKER"

echo "Build cache: $BUILD_PATH"
echo "FQBN:        $FQBN"

if [[ -z "$OUTPUT_DIR" ]]; then
    OUTPUT_DIR="$REPO_ROOT/build/local-safe-$PROFILE$DEBUG_SUFFIX"
elif [[ "$OUTPUT_DIR" != /* ]]; then
    OUTPUT_DIR="$REPO_ROOT/$OUTPUT_DIR"
fi

mkdir -p "$OUTPUT_DIR"

# Compiler flags.
COMMON_FLAGS="-DLV_CONF_INCLUDE_SIMPLE -I$REPO_ROOT -I$LIBRARIES"
EXTRA_DEFINE_FLAGS=""

for define in "${EXTRA_DEFINES[@]}"; do
    [[ "$define" =~ ^[A-Za-z_][A-Za-z0-9_]*(=.*)?$ ]] ||
        die "Invalid extra compiler define: $define"
    EXTRA_DEFINE_FLAGS+=" -D$define"
done

CPP_FLAGS="-DHOMETILES_CI_TARGET -D$BUILD_DEFINE${EXTRA_DEFINE_FLAGS} $COMMON_FLAGS"
C_FLAGS="$CPP_FLAGS"

ELF_FLAGS="$("$NODE" -e 'const p=JSON.parse(process.argv[1]); process.stdout.write(p.elfFlags || "")' "$PROFILE_JSON")"

# Match the ESP32 platform's C++ flags, but disable exceptions.
PLATFORM_TXT="$HOME/.arduino15/packages/esp32/hardware/esp32/3.3.7/platform.txt"
[[ -f "$PLATFORM_TXT" ]] || die "ESP32 platform.txt not found: $PLATFORM_TXT"

PLATFORM_CPP_FLAGS='-MMD -c "@{compiler.sdk.path}/flags/cpp_flags" {compiler.warning_flags} {compiler.optimization_flags} {compiler.common_werror_flags}'

grep -Fxq "compiler.cpp.flags=$PLATFORM_CPP_FLAGS" "$PLATFORM_TXT" ||
    die "compiler.cpp.flags in platform.txt has changed; review the -fno-exceptions override."

CPP_COMPILE_FLAGS="$PLATFORM_CPP_FLAGS -fno-exceptions"

echo
echo "Starting Arduino build..."
echo

# Temporarily hide sketch.yaml, as the Windows build does.
mv "$SKETCH_PROFILES" "$HIDDEN_PROFILES"

restore_profiles() {
    if [[ -f "$HIDDEN_PROFILES" ]]; then
        mv "$HIDDEN_PROFILES" "$SKETCH_PROFILES"
    fi
    mkdir -p "$BUILD_PATH"
    printf '%s' "$LVGL_VERSION" > "$LVGL_MARKER"
}
trap restore_profiles EXIT INT TERM

BUILD_ARGS=(
    --fqbn "$FQBN"
    --build-path "$BUILD_PATH"
    --libraries "$LIBRARIES"
    --library "$LVGL_LIBRARY"
    --build-property "compiler.c.extra_flags=$C_FLAGS"
    --build-property "compiler.cpp.extra_flags=$CPP_FLAGS"
    --build-property "compiler.cpp.flags=$CPP_COMPILE_FLAGS"
    --build-property "compiler.c.elf.extra_flags=$ELF_FLAGS"
)

CLEAN_ARGS=()
if [[ "$CLEAN" -eq 1 ]]; then
    CLEAN_ARGS+=(--clean)
fi

"$ARDUINO_CLI" compile \
    "${CLEAN_ARGS[@]}" \
    "${BUILD_ARGS[@]}" \
    --export-binaries \
    --output-dir "$OUTPUT_DIR" \
    "$REPO_ROOT" ||
    die "Arduino build failed."

# Ensure the expected firmware filename exists.
FIRMWARE_BIN="$OUTPUT_DIR/HomeTiles.ino.bin"

if [[ ! -f "$FIRMWARE_BIN" ]]; then
    mapfile -t ALTERNATE_BINS < <(find "$OUTPUT_DIR" -maxdepth 1 -type f -name '*.ino.bin')
    [[ "${#ALTERNATE_BINS[@]}" -eq 1 ]] ||
        die "Firmware binary was not created: $FIRMWARE_BIN"
    cp "${ALTERNATE_BINS[0]}" "$FIRMWARE_BIN"
fi

# Check OTA slot size.
OTA_SLOT_BYTES=$((0x680000))
FIRMWARE_BYTES="$(stat -c '%s' "$FIRMWARE_BIN")"

if (( FIRMWARE_BYTES > OTA_SLOT_BYTES )); then
    die "Firmware is $FIRMWARE_BYTES bytes, larger than the $OTA_SLOT_BYTES-byte OTA slot."
fi

# SHA256 checksum.
HASH="$(sha256sum "$FIRMWARE_BIN" | awk '{print $1}')"

echo
echo "Firmware compilation completed:"
echo "$FIRMWARE_BIN"
echo "Size:       $FIRMWARE_BYTES bytes"
echo "SHA256:     $HASH"
if [[ -n "$DEBUG_LEVEL" ]]; then
    echo "DebugLevel: $DEBUG_LEVEL"
fi
