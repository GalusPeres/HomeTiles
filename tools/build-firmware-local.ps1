param(
    [Parameter(Mandatory = $true)]
    [string]$Profile,

    [string]$OutputDirectory,

    [string[]]$ExtraDefine = @(),

    [ValidateSet('auto', 'repo-short-tail', 'repo-a8204', 'repo-guition-jc8012-rx-single-block')]
    [string]$EspHostedRxVariant = 'auto',

    # Persistent Arduino build folder. Each profile/define set needs its own
    # folder: arduino-cli discards a folder whose build options changed, and a
    # cold build spends most of its time re-detecting libraries.
    [string]$BuildPath,

    # Skip the host suite only when it passed right before this build.
    [switch]$SkipTests,

    [switch]$Clean,

    # Reuse the last arduino-cli build in $BuildPath (tools/fast-build.mjs):
    # recompile changed sketch sources in parallel and relink, skipping the
    # serial library detection. Falls back to the full build when needed.
    [switch]$Fast,

    # Like -Fast, but never turns into a full build: that one empties the
    # warm cache first and takes over half an hour. Stops with an error and
    # leaves $BuildPath as it is when the cache cannot take the fast path.
    [switch]$FastOnly,

    # Compilers at once for the fast build (0 = one per CPU thread).
    [int]$Jobs = 0
)

$ErrorActionPreference = 'Stop'

if ($FastOnly) {
    if ($Clean) { throw '-FastOnly and -Clean exclude each other.' }
    $Fast = $true
}

$repoRoot = Split-Path $PSScriptRoot -Parent
$sketchProfiles = Join-Path $repoRoot 'sketch.yaml'
$hiddenSketchProfiles = Join-Path $repoRoot 'sketch.yaml.hometiles-local-build'
$arduinoCli = Join-Path $env:LOCALAPPDATA 'Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
# arduino-esp32 4.0.0 (ESP-IDF 6.1, mbedTLS 4) lives in its own data folder
# beside the LVGL folder, so the 3.3.7 installation of the IDE (and the
# release branch that still builds with it) stays untouched. Install it once:
#   $env:ARDUINO_DIRECTORIES_DATA = <this folder>
#   $env:ARDUINO_BOARD_MANAGER_ADDITIONAL_URLS = 'https://espressif.github.io/arduino-esp32/package_esp32_index.json'
#   arduino-cli core update-index; arduino-cli core install esp32:esp32@4.0.0
$coreVersion = '4.0.0'
$arduinoData = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Arduino\esp32-core-$coreVersion"
$arduinoEsp32 = Join-Path $arduinoData 'packages\esp32'
$env:ARDUINO_DIRECTORIES_DATA = $arduinoData
$libraries = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Arduino\libraries'
$repoLibraries = Join-Path $repoRoot 'third_party'
# LVGL 9.6.0 lives in its own folder so the shared sketchbook copy (LVGL 9.5.0,
# used by the other branches) stays untouched. arduino-cli ranks a --library
# folder above the sketchbook libraries. Install it once with
# `arduino-cli lib download lvgl@9.6.0` and unpack the zip into this folder.
$lvglVersion = '9.6.0'
$lvglLibrary = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Arduino\lvgl-$lvglVersion\lvgl"
# The Tab5 libraries in their first ESP-IDF 6 versions (M5Unified 0.2.20
# requires M5GFX 0.2.27), kept apart from the sketchbook copies the same way.
# Install each with `arduino-cli lib download <name>@<version>` and unpack the
# zip into its folder, renamed to the library name.
$m5gfxVersion = '0.2.27'
$m5gfxLibrary = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Arduino\m5gfx-$m5gfxVersion\M5GFX"
$m5unifiedVersion = '0.2.20'
$m5unifiedLibrary = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Arduino\m5unified-$m5unifiedVersion\M5Unified"
# GFX Library for Arduino 1.6.5 does not compile with ESP-IDF 6 and no release
# that does keeps its display classes. The build uses a copy with upstream's
# ESP-IDF 6 changes in its own folder (tools/arduino-gfx-1.6.5-idf6/README.md),
# made from the sketchbook copy by tools/arduino-gfx-idf6.mjs below.
$gfxLibrary = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Arduino\gfx-1.6.5-idf6\GFX_Library_for_Arduino'

if (-not (Test-Path -LiteralPath $arduinoCli)) {
    throw "Arduino CLI was not found: $arduinoCli"
}
if (-not (Test-Path -LiteralPath (Join-Path $arduinoEsp32 "hardware\esp32\$coreVersion\platform.txt"))) {
    throw "arduino-esp32 $coreVersion was not found in $arduinoData (see the install note above)."
}
$lvglProperties = Join-Path $lvglLibrary 'library.properties'
if (-not (Test-Path -LiteralPath $lvglProperties) -or
    -not (Get-Content -LiteralPath $lvglProperties | Where-Object { $_ -ceq "version=$lvglVersion" })) {
    throw "LVGL $lvglVersion was not found: $lvglLibrary"
}
foreach ($pinned in @(@($m5gfxLibrary, $m5gfxVersion), @($m5unifiedLibrary, $m5unifiedVersion))) {
    $properties = Join-Path $pinned[0] 'library.properties'
    if (-not (Test-Path -LiteralPath $properties) -or
        -not (Get-Content -LiteralPath $properties | Where-Object { $_ -ceq "version=$($pinned[1])" })) {
        throw "$(Split-Path $pinned[0] -Leaf) $($pinned[1]) was not found: $($pinned[0])"
    }
}
if (-not (Test-Path -LiteralPath $sketchProfiles)) {
    throw "Sketch profiles were not found: $sketchProfiles"
}
if (Test-Path -LiteralPath $hiddenSketchProfiles) {
    throw "Temporary profile file already exists: $hiddenSketchProfiles"
}

$node = Get-Command node -ErrorAction Stop
# Preserve the case-insensitive profile names accepted by PowerShell ValidateSet.
$Profile = $Profile.ToLowerInvariant()
$profileJson = & $node.Source (Join-Path $PSScriptRoot 'device-catalog.js') --profile $Profile
if ($LASTEXITCODE -ne 0) {
    throw "Unknown or invalid build profile: $Profile"
}
$buildProfile = $profileJson | ConvertFrom-Json
& $node.Source (Join-Path $PSScriptRoot 'generate-device-profiles.mjs') --check
if ($LASTEXITCODE -ne 0) {
    throw 'Generated device profiles are stale. Run tools/generate-device-profiles.mjs.'
}
& $node.Source (Join-Path $PSScriptRoot 'generate-web-assets.mjs') --check
if ($LASTEXITCODE -ne 0) {
    throw 'WebUI asset verification failed. Install host dependencies with npm ci --ignore-scripts, then run node tools/generate-web-assets.mjs.'
}
& $node.Source (Join-Path $PSScriptRoot 'arduino-gfx-idf6.mjs') `
    --library $gfxLibrary --from (Join-Path $libraries 'GFX_Library_for_Arduino')
if ($LASTEXITCODE -ne 0) {
    throw 'The ESP-IDF 6 copy of GFX Library for Arduino could not be prepared.'
}
# arduino-esp32 4.0.0 takes one interrupt per USB poll of an open serial monitor,
# which costs the draw core about 30 %; the connection check polls instead
# (tools/arduino-core-hwcdc.mjs). An already patched file is left untouched.
& $node.Source (Join-Path $PSScriptRoot 'arduino-core-hwcdc.mjs') `
    --core (Join-Path $arduinoEsp32 "hardware\esp32\$coreVersion")
if ($LASTEXITCODE -ne 0) {
    throw 'The USB serial fix for arduino-esp32 could not be applied.'
}
if (-not $SkipTests) {
    & $node.Source (Join-Path $PSScriptRoot 'run-tests.mjs')
    if ($LASTEXITCODE -ne 0) {
        throw 'Host regression suite failed.'
    }
}

if (-not $BuildPath) {
    $defineKey = ($ExtraDefine | Sort-Object) -join ','
    $suffix = ''
    if ($defineKey) {
        $hash = [System.Security.Cryptography.SHA256]::Create().ComputeHash([System.Text.Encoding]::UTF8.GetBytes($defineKey))
        $suffix = '-' + (($hash[0..3] | ForEach-Object { $_.ToString('x2') }) -join '')
    }
    # Own caches for the 4.0 toolchain: the 3.3.7 ones stay warm.
    $BuildPath = Join-Path $env:LOCALAPPDATA "arduino\sketches\hometiles-idf6-$Profile$suffix"
}
# Never reuse a build folder that holds an LVGL 9.5 build: sketch objects keep
# compiling against the old headers, and the warm caches of the other branches
# would be lost. The marker is rewritten after arduino-cli ran because a
# changed option set makes it wipe the folder.
$lvglMarker = Join-Path $BuildPath 'hometiles-lvgl-version.txt'
if ((Test-Path -LiteralPath (Join-Path $BuildPath 'build.options.json')) -and
    -not ((Test-Path -LiteralPath $lvglMarker) -and
          (Get-Content -LiteralPath $lvglMarker -Raw).Trim() -eq $lvglVersion)) {
    throw "Build cache $BuildPath was not built with LVGL $lvglVersion; use a separate -BuildPath."
}
function Write-LvglMarker {
    New-Item -ItemType Directory -Path $BuildPath -Force | Out-Null
    Set-Content -LiteralPath $lvglMarker -Value $lvglVersion -NoNewline -Encoding ascii
}
Write-LvglMarker
Write-Host "Build cache: $BuildPath"

$isNativeS3 = $buildProfile.chipFamily -eq 'ESP32-S3'
# Chips with their own Wi-Fi (S3, S31) link no ESP-Hosted objects.
$isNativeWifi = $isNativeS3 -or $buildProfile.chipFamily -eq 'ESP32-S31'

$profileLines = Get-Content -LiteralPath $sketchProfiles
$insideProfile = $false
$fqbn = $null
foreach ($line in $profileLines) {
    if ($line -match '^  ([^:\s][^:]*):\s*$') {
        $insideProfile = $Matches[1] -eq $Profile
        continue
    }
    if ($insideProfile -and $line -match '^    fqbn:\s*(.+?)\s*$') {
        $fqbn = $Matches[1]
        break
    }
}
if (-not $fqbn) {
    throw "FQBN for profile '$Profile' was not found in sketch.yaml."
}

if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path $repoRoot "build\local-safe-$Profile"
} elseif (-not [IO.Path]::IsPathRooted($OutputDirectory)) {
    $OutputDirectory = Join-Path $repoRoot $OutputDirectory
}
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null

$resolvedEspHostedRxVariant = if ($EspHostedRxVariant -ne 'auto') {
    $EspHostedRxVariant
} else {
    $buildProfile.rxVariant
}

if ($resolvedEspHostedRxVariant -eq 'repo-guition-jc8012-rx-single-block' -and
    $Profile -ne 'guition_jc8012p4a1') {
    throw 'The JC8012 single-block RX variant is limited to the exact Guition V1 profile.'
}
if ($resolvedEspHostedRxVariant -eq 'repo-short-tail') {
    # The 8-inch short-tail A/B object was built for ESP-Hosted 2.11.6 only.
    throw 'The short-tail RX experiment is not available for arduino-esp32 4.0.0.'
}

# The Arduino profile command reinstalls the ESP32 platform immediately before
# compiling and can silently overwrite the patched ESP-Hosted archive. Apply
# and verify the fixes first, then compile by FQBN while sketch.yaml is hidden.
if (-not $isNativeWifi) {
    & (Join-Path $PSScriptRoot 'apply-esp-hosted-fixes-local.ps1') `
        -EspHostedRxVariant $resolvedEspHostedRxVariant
    # A running camera stream survives flash writes:
    # tools/esp-idf-4.0.0-p4-camera-cache-safe/README.md.
    & (Join-Path $PSScriptRoot 'apply-p4-camera-cache-safe-local.ps1')
}
# exFAT and GPT microSD cards on every chip:
# tools/esp-idf-4.0.0-fatfs-exfat/README.md. Files already in place stay untouched.
& $node.Source (Join-Path $PSScriptRoot 'arduino-core-fatfs-exfat.mjs') `
    --tools (Join-Path $arduinoEsp32 'tools') --version $coreVersion
if ($LASTEXITCODE -ne 0) {
    throw 'exFAT and GPT support could not be applied to FatFs.'
}

$commonFlags = "-DLV_CONF_INCLUDE_SIMPLE -I$repoRoot -I$libraries"
# arduino-esp32 4.0 no longer ships TensorFlow Lite Micro, which the P4 wake
# word needs: HomeTiles builds it per P4 silicon variant
# (tools/esp-tflite-micro-4.0.0/README.md).
$tflmRoot = Join-Path $repoRoot 'tools\esp-tflite-micro-4.0.0'
$extraLibs = ''
if ($buildProfile.chipFamily -eq 'ESP32-P4') {
    $commonFlags += " -I$(Join-Path $tflmRoot 'include')"
    $tflmVariant = if ($buildProfile.siliconVariant -eq 'pre_v3') { 'esp32p4_es' } else { 'esp32p4' }
    $tflmLib = Join-Path $tflmRoot "lib\$tflmVariant"
    if (-not (Test-Path -LiteralPath (Join-Path $tflmLib 'libhometiles_tflm.a'))) {
        throw "TensorFlow Lite Micro library missing: $tflmLib"
    }
    $extraLibs = "-L$($tflmLib.Replace('\', '/')) -lhometiles_tflm"
}
# The S31's ROM script fixes these two names to the ROM's own older JPEG
# decoder, so LVGL's never got linked and every cover crashed (discussion #193).
# Under another name LVGL's is the one called, as in the release workflow.
if ($buildProfile.chipFamily -eq 'ESP32-S31') {
    $commonFlags += ' -Djd_prepare=lv_jd_prepare -Djd_decomp=lv_jd_decomp'
}
$extraDefineFlags = @()
foreach ($define in $ExtraDefine) {
    if ($define -notmatch '^[A-Za-z_][A-Za-z0-9_]*(=.*)?$') {
        throw "Invalid extra compiler define: $define"
    }
    $extraDefineFlags += "-D$define"
}
$cppFlags = "-DHOMETILES_CI_TARGET -D$($buildProfile.define) $($extraDefineFlags -join ' ') $commonFlags"
$cFlags = $cppFlags
$elfFlags = $buildProfile.elfFlags
# Every build links the short answers for LVGL's busiest functions
# (src/core/display/lvgl_fast_paths.cpp), as the release workflow does.
foreach ($lvglFunction in @('lv_display_send_event', 'lv_obj_get_style_prop_internal', 'lv_event_send',
        'lv_obj_send_event', 'lv_obj_set_local_style_prop', 'lv_label_set_text', 'lv_obj_refresh_ext_draw_size',
        'lv_obj_mark_layout_as_dirty', 'lv_obj_refresh_self_size', 'lv_obj_set_layout', 'lv_obj_refr_size',
        'lv_obj_set_parent', 'lv_obj_align_to', 'lv_obj_update_layout',
        'lv_draw_sw_blend_color_to_i1', 'lv_draw_sw_blend_color_to_rgb888',
        'lv_draw_sw_blend_color_to_rgb565_swapped', 'lv_draw_sw_blend_image_to_i1',
        'lv_draw_sw_blend_image_to_rgb888', 'lv_draw_sw_blend_image_to_rgb565_swapped')) {
    $elfFlags = ("$elfFlags -Wl,--wrap=$lvglFunction").Trim()
}
# Every S3 build links LVGL's per-object draw code into internal RAM
# (tools/s3-lvgl-iram/lvgl-iram.ld, measured b716-b735 on the Guition S3),
# as the release workflow does.
if ($isNativeS3) {
    $iramScript = (Join-Path $PSScriptRoot 's3-lvgl-iram\lvgl-iram.ld').Replace('\', '/')
    $elfFlags = ("$elfFlags -Wl,-T,$iramScript").Trim()
    # The camera's JPEG decoder (esp_new_jpeg) takes its memory from PSRAM
    # first (src/video/camera_stream.cpp), as the release workflow does.
    foreach ($jpegAlloc in @('jpeg_calloc', 'jpeg_calloc_inner', 'jpeg_calloc_align', 'jpeg_calloc_align_inner')) {
        $elfFlags = "$elfFlags -Wl,--wrap=$jpegAlloc"
    }
} elseif (-not $isNativeWifi) {
    # Every ESP32-P4 build finishes a Wi-Fi start that lost the C6's MAC answer
    # before the station comes up (issue #181,
    # src/network/hosted_wifi_start_guard.cpp), as the release workflow does.
    $elfFlags = ("$elfFlags -Wl,--wrap=esp_netif_action_connected").Trim()
    # Every ESP32-P4 build links LVGL's text and pixel fill code into
    # internal RAM (tools/p4-lvgl-iram, b840-b844 on the Guition V2), as the
    # release workflow does. Revision 3 names its RAM region sram_seg
    # instead of sram_low, so it has the same list in its own script. The
    # device profile names the silicon; the Tab5's board has no ChipVariant
    # option in its FQBN, and a wrong script puts the code at address 0.
    $iramName = if ($buildProfile.siliconVariant -eq 'pre_v3') { 'lvgl-iram.ld' } else { 'lvgl-iram-rev3.ld' }
    $iramScript = (Join-Path $PSScriptRoot "p4-lvgl-iram\$iramName").Replace('\', '/')
    $elfFlags = "$elfFlags -Wl,-T,$iramScript"
}

# The SDK flag file enables -fexceptions for all C++ code, but HomeTiles never
# throws or catches; the unwind tables only cost flash. compiler.cpp.extra_flags
# precedes that flag file in recipe.cpp.o.pattern, so repeat the platform.txt
# line and append -fno-exceptions after it (same override as the CI workflow).
$platformCppFlags = '-MMD -c "@{compiler.sdk.path}/flags/cpp_flags" {compiler.warning_flags} {compiler.optimization_flags} {compiler.common_werror_flags}'
$platformTxt = Join-Path $arduinoEsp32 "hardware\esp32\$coreVersion\platform.txt"
if (-not (Get-Content -LiteralPath $platformTxt | Where-Object { $_ -ceq "compiler.cpp.flags=$platformCppFlags" })) {
    throw "compiler.cpp.flags in $platformTxt changed; update the -fno-exceptions override."
}
$noExceptionsFlag = '-fno-exceptions'
# Windows PowerShell and legacy argument passing hand embedded quotes to native
# programs unescaped; escape them so arduino-cli receives the literal quotes.
$nativeQuote = if ($PSNativeCommandArgumentPassing -in @('Standard', 'Windows')) { '"' } else { '\"' }
$cppCompileFlags = "$($platformCppFlags.Replace('"', $nativeQuote)) $noExceptionsFlag"

Move-Item -LiteralPath $sketchProfiles -Destination $hiddenSketchProfiles
try {
    $buildArgs = @(
        '--fqbn', $fqbn,
        '--build-path', $BuildPath,
        '--libraries', $repoLibraries,
        '--library', $lvglLibrary,
        '--library', $m5gfxLibrary,
        '--library', $m5unifiedLibrary,
        '--library', $gfxLibrary,
        '--build-property', "compiler.c.extra_flags=$cFlags",
        '--build-property', "compiler.cpp.extra_flags=$cppFlags",
        '--build-property', "compiler.cpp.flags=$cppCompileFlags",
        '--build-property', "compiler.c.elf.extra_flags=$elfFlags",
        '--build-property', "build.extra_libs=$extraLibs")
    # arduino-esp32 4.0.0 offers no flash size menu for the ESP32-S31 and
    # assumes 4 MB; the HomeTiles partition table needs the board's 16 MB.
    if ($buildProfile.chipFamily -eq 'ESP32-S31') {
        $buildArgs += @('--build-property', 'build.flash_size=16MB')
    }
    $fastDone = $false
    if ($FastOnly) {
        $cacheState = & $node.Source (Join-Path $PSScriptRoot 'fast-build-check.mjs') --build-path $BuildPath --repo $repoRoot
        if ($LASTEXITCODE -ne 0) {
            throw "No fast build possible, nothing was changed in ${BuildPath}: $cacheState"
        }
    }
    [string[]]$jobArgs = @()
    if ($Jobs -gt 0) { $jobArgs = @('--jobs', "$Jobs") }
    if ($Fast -and -not $Clean) {
        # The expanded platform recipes only change with these arguments.
        $propsFile = Join-Path $BuildPath 'hometiles-fast-props.txt'
        $propsKeyFile = Join-Path $BuildPath 'hometiles-fast-props.key'
        $propsKey = $buildArgs -join '|'
        $cachedKey = if (Test-Path -LiteralPath $propsKeyFile) { Get-Content -LiteralPath $propsKeyFile -Raw } else { '' }
        if (-not (Test-Path -LiteralPath $propsFile) -or $cachedKey -ne $propsKey) {
            New-Item -ItemType Directory -Path $BuildPath -Force | Out-Null
            & $arduinoCli compile @buildArgs --show-properties=expanded $repoRoot |
                Out-File -LiteralPath $propsFile -Encoding utf8
            if ($LASTEXITCODE -ne 0) {
                throw "Reading the platform recipes failed for profile '$Profile'."
            }
            Set-Content -LiteralPath $propsKeyFile -Value $propsKey -NoNewline -Encoding utf8
        }
        & $node.Source (Join-Path $PSScriptRoot 'fast-build.mjs') `
            --build-path $BuildPath --repo $repoRoot --props $propsFile `
            --output-dir $OutputDirectory --expect-flags "$cppFlags $noExceptionsFlag" --fqbn $fqbn @jobArgs
        if ($LASTEXITCODE -eq 0) {
            $fastDone = $true
        } elseif ($FastOnly) {
            throw "Fast build stopped for profile '$Profile' (exit $LASTEXITCODE); no full build was started."
        } elseif ($LASTEXITCODE -eq 3) {
            Write-Host 'Falling back to the full arduino-cli build.'
        } else {
            throw "Fast build failed for profile '$Profile'."
        }
    }
    if (-not $fastDone) {
        [string[]]$cleanArgs = @()
        if ($Clean) {
            $cleanArgs += '--clean'
        }
        & $arduinoCli compile @cleanArgs @buildArgs `
            --export-binaries `
            --output-dir $OutputDirectory `
            $repoRoot
        if ($LASTEXITCODE -ne 0) {
            throw "Arduino build failed for profile '$Profile'."
        }
    }
}
finally {
    if (Test-Path -LiteralPath $hiddenSketchProfiles) {
        Move-Item -LiteralPath $hiddenSketchProfiles -Destination $sketchProfiles
    }
    Write-LvglMarker
}

$firmwareBin = Join-Path $OutputDirectory 'HomeTiles.ino.bin'
if (-not (Test-Path -LiteralPath $firmwareBin)) {
    $alternateBins = @(Get-ChildItem -LiteralPath $OutputDirectory -File -Filter '*.ino.bin')
    if ($alternateBins.Count -ne 1) {
        throw "Firmware binary was not created: $firmwareBin"
    }
    Copy-Item -LiteralPath $alternateBins[0].FullName -Destination $firmwareBin
}
$otaSlotBytes = 0x680000
$firmwareBytes = (Get-Item -LiteralPath $firmwareBin).Length
if ($firmwareBytes -gt $otaSlotBytes) {
    throw "Firmware is $firmwareBytes bytes, larger than the $otaSlotBytes-byte OTA slot."
}

$stringsToolName = if ($isNativeS3) {
    'xtensa-esp32s3-elf-strings.exe'
} else {
    'riscv32-esp-elf-strings.exe'
}
$stringsTool = Get-ChildItem `
    (Join-Path $arduinoEsp32 'tools') `
    -Recurse -Filter $stringsToolName |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $stringsTool) {
    throw "$stringsToolName was not found."
}

if (-not $isNativeWifi) {
    $firmwareStrings = & $stringsTool $firmwareBin
    $fatalAssertions = $firmwareStrings |
        Select-String -Pattern 'pkt_rxbuff|copy_buff'
    if ($fatalAssertions) {
        throw "Stock ESP-Hosted allocation assert found in $firmwareBin"
    }
    # ESP-Hosted 2.13.1 carries the raw PKT_LEN check and the pending drain
    # itself; the HomeTiles object adds the rules below
    # (tools/esp-hosted-4.0.0-fixes/README.md).
    $sdioRxBaseMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles SDIO RX on ESP-Hosted 2.13.1 (raw PKT_LEN check and pending drain upstream)'
    if (-not $sdioRxBaseMarker) {
        throw "ESP-Hosted 2.13.1 SDIO object marker missing from $firmwareBin"
    }
    # The release SDIO object parks a finished read for the drain task and
    # skips empty windows (ESP-Hosted 3.x backport, rx-drain-wait-empty-window.patch).
    # The 8-inch short-tail experiment keeps its older object.
    $sdioRxSlotWaitMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles SDIO RX parks reads for the drain task and skips empty windows (ESP-Hosted 3.x)'
    if ($resolvedEspHostedRxVariant -ne 'repo-short-tail' -and
        -not $sdioRxSlotWaitMarker) {
        throw "ESP-Hosted RX slot-wait marker missing from $firmwareBin"
    }
    # Frames padded to 4 bytes by C6 firmware 3.x (rx-frame-padding.patch).
    $sdioRxFramePaddingMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles SDIO RX follows 4-byte frame padding (co-processor firmware 3.x)'
    if ($resolvedEspHostedRxVariant -ne 'repo-short-tail' -and
        -not $sdioRxFramePaddingMarker) {
        throw "ESP-Hosted RX frame-padding marker missing from $firmwareBin"
    }
    # RPC wrappers never copy from a missing answer (rpc-missing-response-checks.patch).
    $rpcMissingAnswerMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles RPC %s: no answer from the co-processor, nothing copied'
    if (-not $rpcMissingAnswerMarker) {
        throw "ESP-Hosted RPC missing-answer checks missing from $firmwareBin"
    }
    # Synchronous RPCs are serialized and their answers routed by UID
    # (rpc-sync-serialization-2.13.1.patch).
    $rpcSyncMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles RPC sync serialization active'
    if (-not $rpcSyncMarker) {
        throw "ESP-Hosted RPC sync serialization missing from $firmwareBin"
    }
    # The C6 version line survives Arduino's log macros (src/network/hosted_wifi_start_guard.cpp).
    $coprocessorVersionMarker = $firmwareStrings |
        Select-String -SimpleMatch 'ESP-Hosted host %lu.%lu.%lu, C6 firmware'
    if (-not $coprocessorVersionMarker) {
        throw "C6 firmware version line missing from $firmwareBin"
    }
    $sdioRxSingleBlockMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles Issue30 RX single-block workaround active: max_blocks_per_CMD53=1'
    if ($resolvedEspHostedRxVariant -eq 'repo-guition-jc8012-rx-single-block' -and
        -not $sdioRxSingleBlockMarker) {
        throw "ESP-Hosted JC8012 single-block RX marker missing from $firmwareBin"
    }
    if ($resolvedEspHostedRxVariant -ne 'repo-guition-jc8012-rx-single-block' -and
        $sdioRxSingleBlockMarker) {
        throw "Unexpected JC8012 single-block RX marker found in $firmwareBin"
    }
    $firmwareMap = Join-Path $OutputDirectory 'HomeTiles.ino.map'
    $firmwareMapText = if (Test-Path -LiteralPath $firmwareMap) { Get-Content -LiteralPath $firmwareMap -Raw } else { '' }
    # A linked CSI controller is the rebuilt object, the only one that checks
    # the camera callbacks for IRAM. Boards without a built-in camera (the
    # Guition JC1060P470C) link no CSI, as in the release workflow.
    if ($firmwareMapText.Contains('esp_cam_ctlr_csi.c.obj')) {
        $cacheSafeCameraMarker = $firmwareStrings |
            Select-String -SimpleMatch 'on_trans_finished callback not in IRAM'
        if (-not $cacheSafeCameraMarker) {
            throw "Cache-safe P4 camera objects missing from $firmwareBin"
        }
    }
    # LVGL's text and pixel fill code sits in internal RAM (tools/p4-lvgl-iram).
    if (-not $firmwareMapText.Contains('.iram0.hometiles_lvgl')) {
        throw "LVGL RAM code section missing from $firmwareMap"
    }
    $hasJc8012SdioWrapper = (Test-Path -LiteralPath $firmwareMap) -and
        ((Get-Content -LiteralPath $firmwareMap -Raw).Contains('__wrap_esp_hosted_get_default_sdio_config'))
    if ($Profile -eq 'guition_jc8012p4a1' -and -not $hasJc8012SdioWrapper) {
        throw "JC8012 V1 SDIO configuration wrapper missing from $firmwareMap"
    }
    if ($Profile -eq 'waveshare_7b_rev3' -and -not $hasJc8012SdioWrapper) {
        throw "Waveshare 7B rev3 SDIO configuration wrapper missing from $firmwareMap"
    }
    if ($Profile -eq 'guition_jc4880p443_portrait_rev3' -and -not $hasJc8012SdioWrapper) {
        throw "JC4880P443 rev3 SDIO configuration wrapper missing from $firmwareMap"
    }
    if ($Profile -eq 'elecrow_crowpanel_10_1_v10' -and -not $hasJc8012SdioWrapper) {
        throw "CrowPanel 10.1 V1.0 SDIO configuration wrapper missing from $firmwareMap"
    }
    if ($Profile -ne 'guition_jc8012p4a1' -and $Profile -ne 'waveshare_7b_rev3' -and $Profile -ne 'elecrow_crowpanel_10_1_v10' -and $Profile -ne 'guition_jc4880p443_portrait_rev3' -and $hasJc8012SdioWrapper) {
        throw "Unexpected SDIO configuration wrapper found in $firmwareMap"
    }
    $hasWifiStartGuard = (Test-Path -LiteralPath $firmwareMap) -and
        ((Get-Content -LiteralPath $firmwareMap -Raw).Contains('__wrap_esp_netif_action_connected'))
    if (-not $hasWifiStartGuard) {
        throw "Wi-Fi start guard (esp_netif_action_connected wrapper) missing from $firmwareMap"
    }
}
# A firmware that links FatFs links its exFAT build (tools/esp-idf-4.0.0-fatfs-exfat).
$fatfsMap = Join-Path $OutputDirectory 'HomeTiles.ino.map'
$fatfsMapText = if (Test-Path -LiteralPath $fatfsMap) { Get-Content -LiteralPath $fatfsMap -Raw } else { '' }
if ($fatfsMapText.Contains('libfatfs.a(ff.c.obj)') -and -not $fatfsMapText.Contains('.text.load_xdir')) {
    throw "FatFs without exFAT linked into $firmwareBin (tools/arduino-core-fatfs-exfat.mjs)"
}

$hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $firmwareBin).Hash
Write-Host "Firmware compilation completed: $firmwareBin"
Write-Host "SHA256: $hash"
if (-not $isNativeWifi) {
    Write-Host "ESP-Hosted RX variant: $resolvedEspHostedRxVariant"
}
