# lobby_client_for_bsnes_with_rollback_netcode

A C++20 / SDL2 client designed to host emulator cores (e.g., Libretro) with deterministic savestate-based rollback netcode.

## Project Structure

- `src/app/` — Application lifecycle, SDL2 window/renderer loop, and input polling.
- `src/core/` — Emulator core host abstraction (dynamic core loading, frame stepping, savestate serialization).
- `src/netcode/` — Rollback netcode session management (input delay, frame prediction, state ring buffer, UDP transport).
- `src/ui/` — Client UI, lobby, and netcode telemetry overlays.

## Building (Windows / MSYS2 UCRT64 + Ninja)

```powershell
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

Run the client:

```powershell
.\build\rollback_client.exe
```
