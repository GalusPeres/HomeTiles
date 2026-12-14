#!/usr/bin/env bash
set -Eeuo pipefail

# Injects the bounce-buffer resync object
# (tools/esp-idf-3.3.7-s3-lcd-resync) into the local Arduino ESP32 3.3.7
# installation and verifies the archive member. The first run keeps a copy of
# the stock archive next to it. See tools/esp-idf-3.3.7-s3-lcd-resync/README.md.
#
# Run it once after installing or updating the ESP32 core; local builds then
# pick up the patched archive.

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/.." && pwd)"

ARDUINO15_DIR="${ARDUINO15_DIR:-$HOME/.arduino15}"
CORE_VERSION="${ARDUINO_CORE_VERSION:-3.3.7}"
VARIANT="esp32s3-libs"
OBJECT_NAME="esp_lcd_panel_rgb.c.obj"
ARCHIVE_NAME="libesp_lcd.a"

TOOLS_DIR="$ARDUINO15_DIR/packages/esp32/tools"
AR_BIN="$(find "$TOOLS_DIR" -type f -path '*/bin/xtensa-esp32s3-elf-ar' -print -quit 2>/dev/null || true)"
[[ -n "$AR_BIN" && -x "$AR_BIN" ]] || {
    echo "ERROR: xtensa-esp32s3-elf-ar was not found in $TOOLS_DIR" >&2
    exit 1
}

FIXED_OBJECT="$REPO_ROOT/tools/esp-idf-3.3.7-s3-lcd-resync/$VARIANT/$OBJECT_NAME"
ARCHIVE="$TOOLS_DIR/$VARIANT/$CORE_VERSION/lib/$ARCHIVE_NAME"
[[ -f "$FIXED_OBJECT" ]] || {
    echo "ERROR: resync object not found: $FIXED_OBJECT" >&2
    exit 1
}
[[ -f "$ARCHIVE" ]] || {
    echo "ERROR: archive not found: $ARCHIVE" >&2
    exit 1
}

EXPECTED="$(sha256sum "$FIXED_OBJECT" | cut -d' ' -f1)"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

# Read the member without modifying the archive.
cp "$ARCHIVE" "$WORK_DIR/current.a"
(
    cd "$WORK_DIR"
    "$AR_BIN" x current.a "$OBJECT_NAME"
)
ACTUAL="$(sha256sum "$WORK_DIR/$OBJECT_NAME" | cut -d' ' -f1)"

if [[ "$ACTUAL" == "$EXPECTED" ]]; then
    echo "S3 RGB bounce-buffer resync object already applied ($VARIANT)"
    exit 0
fi

BACKUP="$ARCHIVE.hometiles-stock-backup"
[[ -f "$BACKUP" ]] || cp "$ARCHIVE" "$BACKUP"

cp "$FIXED_OBJECT" "$WORK_DIR/$OBJECT_NAME"
"$AR_BIN" rs "$ARCHIVE" "$WORK_DIR/$OBJECT_NAME"

# Verify the archive member now matches the checked-in object byte for byte.
rm -f "$WORK_DIR/$OBJECT_NAME"
cp "$ARCHIVE" "$WORK_DIR/current.a"
(
    cd "$WORK_DIR"
    "$AR_BIN" x current.a "$OBJECT_NAME"
)
ACTUAL="$(sha256sum "$WORK_DIR/$OBJECT_NAME" | cut -d' ' -f1)"
[[ "$ACTUAL" == "$EXPECTED" ]] || {
    echo "ERROR: verification failed for $OBJECT_NAME in $ARCHIVE" >&2
    exit 1
}

echo "S3 RGB bounce-buffer resync object patched and verified ($VARIANT)"
