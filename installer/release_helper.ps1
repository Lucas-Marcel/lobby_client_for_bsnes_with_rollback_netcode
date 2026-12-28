# Super Bbattle one-command release helper
# Usage: powershell -ExecutionPolicy Bypass -File installer\release_helper.ps1
param(
    [switch]$BumpRev
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if ($BumpRev) {
    $verFile = Join-Path $root "src\core\AppVersion.hpp"
    $content = Get-Content $verFile -Raw
    if ($content -match '#define ROLLBACK_CLIENT_BUILD_REV (\d+)') {
        $nextRev = [int]$matches[1] + 1
        $content = $content -replace '#define ROLLBACK_CLIENT_BUILD_REV \d+', "#define ROLLBACK_CLIENT_BUILD_REV $nextRev"
        Set-Content -Path $verFile -Value $content -NoNewline
        Write-Host "[OK] Bumped ROLLBACK_CLIENT_BUILD_REV -> $nextRev" -ForegroundColor Green
    }
}

$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
Write-Host "[1/3] Building Super Bbattle.exe..." -ForegroundColor Cyan
cmake --build build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }

Write-Host "[2/3] Building installer Bbattle.exe..." -ForegroundColor Cyan
$batPath = Join-Path $root "installer\build_installer.bat"
& $batPath
if ($LASTEXITCODE -ne 0) { throw "Installer build failed (exit $LASTEXITCODE)." }

$manifest = Get-Content (Join-Path $root "installer\output\update_manifest.json") -Raw | ConvertFrom-Json
$sha = $manifest.exe_sha256
$size = $manifest.size
$ver = $manifest.version

$builtExe = Join-Path $root "build\Super Bbattle.exe"
$actualSha = (Get-FileHash $builtExe -Algorithm SHA256).Hash.ToLower()
if ($sha -ne $actualSha) {
    throw "Manifest SHA-256 mismatch! built=$actualSha manifest=$sha (stale installer detected)."
}

Write-Host ""
Write-Host "=== [3/3] READY TO PUBLISH v$ver ===" -ForegroundColor Green
Write-Host "1) Upload installer\output\Bbattle.exe and update_manifest.json to:"
Write-Host "   https://github.com/Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode/releases/tag/v$ver"
Write-Host ""
Write-Host "2) Paste this into your VM SSH:"
Write-Host "SRV_DIR=`"/root/rollback-lobby`" && mkdir -p `"`$SRV_DIR/updates`" && curl -L -o `"`$SRV_DIR/updates/Bbattle.exe`" `"https://github.com/Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode/releases/download/v$ver/Bbattle.exe`" && curl -L -o `"`$SRV_DIR/updates/update_manifest.json`" `"https://github.com/Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode/releases/download/v$ver/update_manifest.json`" && printf `"$ver`" > `"`$SRV_DIR/updates/version.txt`" && printf `"$sha`" > `"`$SRV_DIR/updates/exe_sha256.txt`" && printf `"$size`" > `"`$SRV_DIR/updates/size.txt`""
