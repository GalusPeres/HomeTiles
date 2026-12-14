param(
    [ValidateSet('repo-a8204', 'repo-guition-jc8012-rx-single-block')]
    [string]$EspHostedRxVariant = 'repo-a8204'
)

# Injects the HomeTiles ESP-Hosted 2.13.1 objects (tools/esp-hosted-4.0.0-fixes)
# into both ESP32-P4 variants of the local arduino-esp32 4.0.0 installation and
# verifies every archive member. The first run keeps a copy of each stock
# archive next to it. 'repo-a8204' keeps its name from 3.3.7: it is the release
# variant of every P4 profile; the exact Guition V1 profile adds the
# single-block SDIO port object, every other profile gets the stock one back.
$ErrorActionPreference = 'Stop'

$coreVersion = '4.0.0'
$arduinoEsp32 = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Arduino\esp32-core-$coreVersion\packages\esp32"
$ar = Get-ChildItem (Join-Path $arduinoEsp32 'tools\esp-rv32') -Recurse -Filter 'riscv32-esp-elf-ar.exe' |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $ar) {
    throw "riscv32-esp-elf-ar.exe was not found in $arduinoEsp32."
}

$repoRoot = Split-Path $PSScriptRoot -Parent
$fixDirectory = Join-Path $repoRoot 'tools\esp-hosted-4.0.0-fixes'

foreach ($variant in @('esp32p4-libs', 'esp32p4_es-libs')) {
    $archive = Join-Path $arduinoEsp32 "tools\$variant\$coreVersion\lib\libespressif__esp_hosted.a"
    if (-not (Test-Path -LiteralPath $archive)) {
        throw "ESP-Hosted archive not found: $archive"
    }
    $backup = "$archive.hometiles-unpatched-backup"
    if (-not (Test-Path -LiteralPath $backup)) {
        Copy-Item -LiteralPath $archive -Destination $backup
    }

    # sdio_drv, rpc_wrap, port_esp_hosted_host_os, rpc_core, rpc_slave_if
    $objects = @(Get-ChildItem -LiteralPath (Join-Path $fixDirectory $variant) -Filter '*.obj')
    if ($objects.Count -ne 5) {
        throw "Expected five ESP-Hosted objects in $(Join-Path $fixDirectory $variant)"
    }
    if ($variant -eq 'esp32p4_es-libs') {
        $portVariant = if ($EspHostedRxVariant -eq 'repo-guition-jc8012-rx-single-block') {
            'guition-jc8012-rx-single-block'
        } else {
            'stock'
        }
        $portObject = Join-Path (Join-Path (Join-Path $fixDirectory $portVariant) $variant) 'port_esp_hosted_host_sdio.c.obj'
        if (-not (Test-Path -LiteralPath $portObject)) {
            throw "ESP-Hosted SDIO port object not found: $portObject"
        }
        $objects += Get-Item -LiteralPath $portObject
    }

    $archiveChanged = $false
    $verifyDirectory = Join-Path $env:TEMP ("hometiles-esp-hosted-verify-" + [Guid]::NewGuid())
    New-Item -ItemType Directory -Path $verifyDirectory | Out-Null
    Push-Location $verifyDirectory
    try {
        foreach ($object in $objects) {
            $memberPath = Join-Path $verifyDirectory $object.Name
            Remove-Item -LiteralPath $memberPath -Force -ErrorAction SilentlyContinue
            & $ar x $archive $object.Name
            if ($LASTEXITCODE -ne 0) {
                throw "Failed to extract $($object.Name) from $archive"
            }
            $expected = (Get-FileHash -Algorithm SHA256 $object.FullName).Hash
            $actual = if (Test-Path -LiteralPath $memberPath) { (Get-FileHash -Algorithm SHA256 $memberPath).Hash } else { '' }
            if ($actual -eq $expected) {
                continue
            }
            & $ar rs $archive $object.FullName
            if ($LASTEXITCODE -ne 0) {
                throw "Failed to inject $($object.Name) into $archive"
            }
            $archiveChanged = $true
            Remove-Item -LiteralPath $memberPath -Force -ErrorAction SilentlyContinue
            & $ar x $archive $object.Name
            if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $memberPath) -or
                (Get-FileHash -Algorithm SHA256 $memberPath).Hash -ne $expected) {
                throw "Verification failed for $($object.Name) in $archive"
            }
        }
    }
    finally {
        Pop-Location
        Remove-Item -LiteralPath $verifyDirectory -Recurse -Force
    }

    $status = if ($archiveChanged) { 'patched and verified' } else { 'already patched' }
    Write-Host "ESP-Hosted 2.13.1 $status ($EspHostedRxVariant): $archive"
}
