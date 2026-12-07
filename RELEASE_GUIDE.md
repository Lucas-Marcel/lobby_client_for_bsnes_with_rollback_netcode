# Release, GitHub Upload & SHA-256 Guide

Checklist for building, publishing to GitHub, and updating the auto-updater SHA-256 on the VM.

---

## 1. Always Bump `ROLLBACK_CLIENT_BUILD_REV` Before Building
`AutoUpdater` only triggers an update when `ROLLBACK_CLIENT_APP_VERSION` or **`rollback_client.exe`'s SHA-256** changes.  
If you only edited `bsnes.exe` or bundled assets, **increment `ROLLBACK_CLIENT_BUILD_REV` in `src/core/AppVersion.hpp`** so `rollback_client.exe` gets a new SHA-256:

```cpp
#define ROLLBACK_CLIENT_APP_VERSION "1.0.0"
#define ROLLBACK_CLIENT_BUILD_REV 4   // increment for every new release
```

---

## 2. Build Binaries & Installer (Windows PowerShell)

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"

# Rebuild bsnes.exe (only needed if emulators/bsnes-netplay changed)
make -C D:\Client_for_emulators_with_rollback_netcode\emulators\bsnes-netplay\bsnes -j4

# Rebuild rollback_client.exe
cmake --build D:\Client_for_emulators_with_rollback_netcode\build -j4

# Build Inno Setup installer + exe_sha256.txt + update_manifest.json
cmd /c D:\Client_for_emulators_with_rollback_netcode\installer\build_installer.bat
```

Read the generated SHA-256 and installer size from `installer\output\update_manifest.json` (and `installer\output\exe_sha256.txt`).

---

## 3. Commit & Push to GitHub (`main`)

> **Important:** Clear the default Windows Credential Manager helper (`-c credential.helper=`) and use `gh` so `git push` never hangs on a hidden credential prompt. Never commit `build/server_host.txt` or server IPs.

```powershell
$env:GIT_TERMINAL_PROMPT = "0"
git -C D:\Client_for_emulators_with_rollback_netcode add <files>
git -C D:\Client_for_emulators_with_rollback_netcode -c user.name="Lucas-Marcel" -c user.email="Lucas-Marcel@users.noreply.github.com" commit -m "Your commit message"
git -C D:\Client_for_emulators_with_rollback_netcode -c credential.helper= -c credential.helper="!gh auth git-credential" push origin main
```

---

## 4. Upload Installer to GitHub Release (`v1.0.0`)

> The repository (`Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode`) must remain **public** so `URLDownloadToFileA` in `AutoUpdater` can download release assets without authentication (private repos return HTTP 404).

```powershell
gh release upload v1.0.0 `
  D:\Client_for_emulators_with_rollback_netcode\installer\output\RollbackClientSetup-v1.0.0.exe `
  D:\Client_for_emulators_with_rollback_netcode\installer\output\update_manifest.json `
  --repo Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode --clobber
```

---

## 5. Update the VM (Single-Line SSH Commands)

> Always paste **single-line** commands into the VM SSH terminal (multi-line pastes can get mangled).

### Update SHA-256 & Installer Size
Replace `<EXE_SHA256>` and `<SIZE_BYTES>` with the values from `installer\output\update_manifest.json`:

```bash
echo "<EXE_SHA256>" > ~/rollback-lobby/updates/exe_sha256.txt && echo "<SIZE_BYTES>" > ~/rollback-lobby/updates/size.txt
```

### Verify `url.txt` (one-time check)
Ensure `~/rollback-lobby/updates/url.txt` points to the real GitHub username (not `<YOUR_USER>`):

```bash
echo "https://github.com/Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode/releases/download/v1.0.0/RollbackClientSetup-v1.0.0.exe" > ~/rollback-lobby/updates/url.txt
```

### Pull Updated Server Files (only if `server/` changed)

```bash
cd ~/rollback-lobby && curl -fsSL https://raw.githubusercontent.com/Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode/main/server/rollback_lobby_server.py -o rollback_lobby_server.py && curl -fsSL https://raw.githubusercontent.com/Lucas-Marcel/lobby_client_for_bsnes_with_rollback_netcode/main/server/relay_fast.c -o relay_fast.c && gcc -O3 -shared -fPIC -pthread relay_fast.c -o relay_fast.so && pkill -f rollback_lobby_server.py ; nohup python3 rollback_lobby_server.py > lobby.log 2>&1 &
```

### Verify Server Status

```bash
ps aux | grep rollback_lobby_server && tail -n 15 ~/rollback-lobby/lobby.log
```
