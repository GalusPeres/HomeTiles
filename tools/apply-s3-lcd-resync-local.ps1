# Injects the RGB bounce-buffer resync object
# (tools/esp-idf-3.3.7-s3-lcd-resync) into the local Arduino ESP32 3.3.7
# installation and verifies the archive member. The first run keeps a copy of
# the stock archive next to it. See tools/esp-idf-3.3.7-s3-lcd-resync/README.md.
$ErrorActionPreference = 'Stop'

$coreVersion = '3.3.7'
$arduinoEsp32 = Join-Path $env:LOCALAPPDATA 'Arduino15\packages\esp32'
$ar = Get-ChildItem (Join-Path $arduinoEsp32 'tools') -Recurse -Filter 'xtensa-esp32s3-elf-ar.exe' |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $ar) {
    throw 'xtensa-esp32s3-elf-ar.exe was not found in the Arduino ESP32 installation.'
}

$repoRoot = Split-Path $PSScriptRoot -Parent
$fixDirectory = Join-Path $repoRoot 'tools\esp-idf-3.3.7-s3-lcd-resync\esp32s3-libs'
$objectName = 'esp_lcd_panel_rgb.c.obj'
$object = Join-Path $fixDirectory $objectName
if (-not (Test-Path -LiteralPath $object)) {
    throw "Resync object not found: $object"
}

$archive = Join-Path $arduinoEsp32 "tools\esp32s3-libs\$coreVersion\lib\libesp_lcd.a"
if (-not (Test-Path -LiteralPath $archive)) {
    throw "Archive not found: $archive"
}

$expected = (Get-FileHash -Algorithm SHA256 -LiteralPath $object).Hash
$verifyDirectory = Join-Path $env:TEMP ("hometiles-s3-lcd-resync-" + [Guid]::NewGuid())
New-Item -ItemType Directory -Path $verifyDirectory | Out-Null
Push-Location $verifyDirectory
try {
    & $ar x $archive $objectName
    $actual = if (Test-Path -LiteralPath $objectName) {
        (Get-FileHash -Algorithm SHA256 -LiteralPath $objectName).Hash
    } else {
        ''
    }
    if ($actual -ne $expected) {
        $backup = "$archive.hometiles-stock-backup"
        if (-not (Test-Path -LiteralPath $backup)) {
            Copy-Item -LiteralPath $archive -Destination $backup
        }
        & $ar rs $archive $object
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to inject $objectName into $archive"
        }
        Remove-Item -LiteralPath $objectName -Force -ErrorAction SilentlyContinue
        & $ar x $archive $objectName
        if ($LASTEXITCODE -ne 0 -or
            (Get-FileHash -Algorithm SHA256 -LiteralPath $objectName).Hash -ne $expected) {
            throw "Verification failed for $objectName in $archive"
        }
        Write-Host 'S3 RGB bounce-buffer resync object patched and verified (esp32s3-libs)'
    } else {
        Write-Host 'S3 RGB bounce-buffer resync object already applied (esp32s3-libs)'
    }
}
finally {
    Pop-Location
    Remove-Item -LiteralPath $verifyDirectory -Recurse -Force
}
