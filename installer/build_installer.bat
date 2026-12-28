@echo off
setlocal
set "ISCC=C:\Program Files (x86)\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" (
    echo [ERROR] Inno Setup 6 not found at "%ISCC%"
    exit /b 1
)

for /f "tokens=3 delims= " %%v in ('findstr /C:"#define ROLLBACK_CLIENT_APP_VERSION" "%~dp0..\src\core\AppVersion.hpp"') do set "APP_VER=%%~v"
if "%APP_VER%"=="" set "APP_VER=1.0.0"

echo Building installer v%APP_VER%...
if not exist "%~dp0output" mkdir "%~dp0output"
echo %APP_VER%> "%~dp0output\version.txt"
"%ISCC%" /DAppVersion=%APP_VER% "%~dp0RollbackClientSetup.iss"
if errorlevel 1 exit /b 1

powershell -NoProfile -Command ^
  "$exe = '%~dp0..\build\Super Bbattle.exe'; if (-not (Test-Path $exe)) { $exe = '%~dp0..\build\rollback_client.exe' };" ^
  "$setup = '%~dp0output\Bbattle.exe'; if (-not (Test-Path $setup)) { $setup = '%~dp0output\RollbackClientSetup-v%APP_VER%.exe' };" ^
  "$sha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower();" ^
  "$inst_sha = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower();" ^
  "$sz = (Get-Item $setup).Length;" ^
  "Set-Content -Path '%~dp0output\exe_sha256.txt' -Value $sha -Encoding ASCII;" ^
  "Set-Content -Path '%~dp0output\url.txt' -Value '/api/update/download' -Encoding ASCII;" ^
  "$json = [ordered]@{ version='%APP_VER%'; exe_sha256=$sha; installer_sha256=$inst_sha; size=$sz; package_type='installer'; url='/api/update/download' } | ConvertTo-Json;" ^
  "[System.IO.File]::WriteAllText('%~dp0output\update_manifest.json', $json, (New-Object System.Text.UTF8Encoding $false))"

echo.
echo [OK] Installer ready in %~dp0output\ (v%APP_VER%)
echo [OK] Version files:   %~dp0output\version.txt, exe_sha256.txt, url.txt
echo [OK] Update manifest: %~dp0output\update_manifest.json
