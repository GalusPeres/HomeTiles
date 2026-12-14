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
    [switch]$Fast
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path $PSScriptRoot -Parent
$sketchProfiles = Join-Path $repoRoot 'sketch.yaml'
$hiddenSketchProfiles = Join-Path $repoRoot 'sketch.yaml.hometiles-local-build'
$arduinoCli = Join-Path $env:LOCALAPPDATA 'Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
$libraries = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Arduino\libraries'
$repoLibraries = Join-Path $repoRoot 'third_party'
# LVGL 9.6.0 lives in its own folder so the shared sketchbook copy (LVGL 9.5.0,
# used by the other branches) stays untouched. arduino-cli ranks a --library
# folder above the sketchbook libraries. Install it once with
# `arduino-cli lib download lvgl@9.6.0` and unpack the zip into this folder.
$lvglVersion = '9.6.0'
$lvglLibrary = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Arduino\lvgl-$lvglVersion\lvgl"

if (-not (Test-Path -LiteralPath $arduinoCli)) {
    throw "Arduino CLI was not found: $arduinoCli"
}
$lvglProperties = Join-Path $lvglLibrary 'library.properties'
if (-not (Test-Path -LiteralPath $lvglProperties) -or
    -not (Get-Content -LiteralPath $lvglProperties | Where-Object { $_ -ceq "version=$lvglVersion" })) {
    throw "LVGL $lvglVersion was not found: $lvglLibrary"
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
    $BuildPath = Join-Path $env:LOCALAPPDATA "arduino\sketches\hometiles-lvgl96-$Profile$suffix"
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

# The Arduino profile command reinstalls the ESP32 platform immediately before
# compiling and can silently overwrite the patched ESP-Hosted archive. Apply
# and verify the fixes first, then compile by FQBN while sketch.yaml is hidden.
if (-not $isNativeS3) {
    & (Join-Path $PSScriptRoot 'apply-esp-hosted-3.3.7-fixes-local.ps1') `
        -EspHostedRxVariant $resolvedEspHostedRxVariant
    # The panel keeps refreshing during flash writes (no blue flash):
    # tools/esp-idf-3.3.7-p4-cache-safe/README.md.
    & (Join-Path $PSScriptRoot 'apply-p4-cache-safe-local.ps1')
}
else {
    # S3 RGB panels keep their frame alignment after lost DMA EOFs:
    # tools/esp-idf-3.3.7-s3-lcd-resync/README.md.
    & (Join-Path $PSScriptRoot 'apply-s3-lcd-resync-local.ps1')
}

$commonFlags = "-DLV_CONF_INCLUDE_SIMPLE -I$repoRoot -I$libraries"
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
# Every S3 build links LVGL's per-object draw code into internal RAM
# (tools/s3-lvgl-iram/lvgl-iram.ld, measured b716-b735 on the Guition S3),
# as the release workflow does.
if ($isNativeS3) {
    $iramScript = (Join-Path $PSScriptRoot 's3-lvgl-iram\lvgl-iram.ld').Replace('\', '/')
    $elfFlags = ("$elfFlags -Wl,-T,$iramScript").Trim()
} else {
    # Every ESP32-P4 build finishes a Wi-Fi start that lost the C6's MAC answer
    # before the station comes up (issue #181,
    # src/network/hosted_wifi_start_guard.cpp), as the release workflow does.
    $elfFlags = ("$elfFlags -Wl,--wrap=esp_netif_action_connected").Trim()
}

# The SDK flag file enables -fexceptions for all C++ code, but HomeTiles never
# throws or catches; the unwind tables only cost flash. compiler.cpp.extra_flags
# precedes that flag file in recipe.cpp.o.pattern, so repeat the platform.txt
# line and append -fno-exceptions after it (same override as the CI workflow).
$platformCppFlags = '-MMD -c "@{compiler.sdk.path}/flags/cpp_flags" {compiler.warning_flags} {compiler.optimization_flags} {compiler.common_werror_flags}'
$platformTxt = Join-Path $env:LOCALAPPDATA 'Arduino15\packages\esp32\hardware\esp32\3.3.7\platform.txt'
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
        '--build-property', "compiler.c.extra_flags=$cFlags",
        '--build-property', "compiler.cpp.extra_flags=$cppFlags",
        '--build-property', "compiler.cpp.flags=$cppCompileFlags",
        '--build-property', "compiler.c.elf.extra_flags=$elfFlags")
    $fastDone = $false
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
            --output-dir $OutputDirectory --expect-flags "$cppFlags $noExceptionsFlag" --fqbn $fqbn
        if ($LASTEXITCODE -eq 0) {
            $fastDone = $true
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
    (Join-Path $env:LOCALAPPDATA 'Arduino15\packages\esp32\tools') `
    -Recurse -Filter $stringsToolName |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $stringsTool) {
    throw "$stringsToolName was not found."
}

if (-not $isNativeS3) {
    $firmwareStrings = & $stringsTool $firmwareBin
    $fatalAssertions = $firmwareStrings |
        Select-String -Pattern 'pkt_rxbuff|copy_buff'
    if ($fatalAssertions) {
        throw "Stock ESP-Hosted allocation assert found in $firmwareBin"
    }
    $rpcSerializationMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles RPC sync serialization active'
    if (-not $rpcSerializationMarker) {
        throw "ESP-Hosted RPC serialization marker missing from $firmwareBin"
    }
    $sdioRxRecoveryMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles SDIO RX recovery active (a8204f9 raw PKT_LEN + pending drain)'
    if (-not $sdioRxRecoveryMarker) {
        throw "ESP-Hosted PKT_LEN/pending RX recovery marker missing from $firmwareBin"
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
    # The C6 version line survives Arduino's log macros (src/network/hosted_wifi_start_guard.cpp).
    $coprocessorVersionMarker = $firmwareStrings |
        Select-String -SimpleMatch 'ESP-Hosted host %lu.%lu.%lu, C6 firmware'
    if (-not $coprocessorVersionMarker) {
        throw "C6 firmware version line missing from $firmwareBin"
    }
    $sdioRxShortTailMarker = $firmwareStrings |
        Select-String -SimpleMatch 'HomeTiles SDIO RX 512-byte padding disabled (CMD53 short tail, 4-byte aligned)'
    if ($resolvedEspHostedRxVariant -eq 'repo-short-tail' -and
        -not $sdioRxShortTailMarker) {
        throw "ESP-Hosted short-tail CMD53 RX marker missing from $firmwareBin"
    }
    if ($resolvedEspHostedRxVariant -ne 'repo-short-tail' -and
        $sdioRxShortTailMarker) {
        throw "Unexpected ESP-Hosted short-tail CMD53 RX marker found in baseline build: $firmwareBin"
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
    $obsoletePktLenDrop = $firmwareStrings |
        Select-String -SimpleMatch 'PKT_LEN reg all-ones (bus read error); dropping read'
    if ($obsoletePktLenDrop) {
        throw "Obsolete masked PKT_LEN drop path found in $firmwareBin"
    }
    $cacheSafeDisplayMarker = $firmwareStrings |
        Select-String -SimpleMatch 'on_full_trans_done not in IRAM'
    if (-not $cacheSafeDisplayMarker) {
        throw "Cache-safe P4 display/camera DMA objects missing from $firmwareBin"
    }

    $firmwareMap = Join-Path $OutputDirectory 'HomeTiles.ino.map'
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
    if ($Profile -ne 'guition_jc8012p4a1' -and $Profile -ne 'waveshare_7b_rev3' -and $Profile -ne 'guition_jc4880p443_portrait_rev3' -and $hasJc8012SdioWrapper) {
        throw "Unexpected SDIO configuration wrapper found in $firmwareMap"
    }
    $hasWifiStartGuard = (Test-Path -LiteralPath $firmwareMap) -and
        ((Get-Content -LiteralPath $firmwareMap -Raw).Contains('__wrap_esp_netif_action_connected'))
    if (-not $hasWifiStartGuard) {
        throw "Wi-Fi start guard (esp_netif_action_connected wrapper) missing from $firmwareMap"
    }
}

$hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $firmwareBin).Hash
Write-Host "Firmware compilation completed: $firmwareBin"
Write-Host "SHA256: $hash"
if (-not $isNativeS3) {
    Write-Host "ESP-Hosted RX variant: $resolvedEspHostedRxVariant"
}
