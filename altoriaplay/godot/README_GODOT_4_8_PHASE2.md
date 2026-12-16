# AltoriaPlay Godot 4.8 — Phase 2

This folder adds a Godot-native Player/Studio client and a headless Godot dedicated-server target while retaining the existing Go HTTP backend. The backend routes and format contract are sourced from the sibling `../cmd/server` and `../internal/formats` packages.

## Open and check

1. Install Godot 4.8 Standard (not .NET) and its Windows export templates.
2. Open `project.godot` from this folder.
3. Run the format codec smoke test:

   ```powershell
   godot --headless --path . --script res://tests/format_codec_smoke.gd
   ```

4. Run editor import and GDScript validation:

   ```powershell
   godot --headless --path . --editor --quit
   ```

## Build separate Windows apps

Run from this directory in PowerShell:

```powershell
.\build\build-windows.ps1 -Godot "C:\Godot\Godot_v4.8-stable_win64.exe"
```

This exports:

- `build/windows/AltoriaPlayPlayer.exe`
- `build/windows/AltoriaPlayStudio.exe`
- `build/windows/AltoriaPlayServer.exe`

The Studio build automatically opens the Studio workspace after login. The Player build opens the Player experience browser. The server build switches directly to the headless dedicated-server scene.

## Build the Luau VM GDExtension

The VM bridge is native C++ and uses Luau's compiler/VM through GDExtension. Build it on Windows with CMake, Visual Studio 2022 C++ tools, Git and network access to FetchContent dependencies:

```powershell
.\build\build-windows.ps1 -Godot "C:\Godot\Godot_v4.8-stable_win64.exe" -BuildLuauExtension
```

The DLL is copied into `bin/windows/altoria_luau.dll`. The bridge removes OS, IO, debug and package-loading globals before executing user scripts. It currently exposes the Luau language runtime, not a complete Roblox-style `game`, `workspace`, Instance or engine API binding layer.

## Run the dedicated server

Start the Go HTTP backend first. Then set the shared server key and run the exported server executable:

```powershell
$env:ALTORIAPLAY_GAME_SERVER_KEY = "YOUR_32_PLUS_CHARACTER_SERVER_SECRET"
.\build\windows\AltoriaPlayServer.exe --headless -- --game-id=123 --game-version=1 --host=YOUR_PUBLIC_HOST --port=7777 --max-players=32 --api=https://YOUR_API_HOST
```

The same `ALTORIAPLAY_GAME_SERVER_KEY` value must be configured in the Go backend process. Do not ship the server key in Player or Studio builds.

## Implemented format contract

- ATPF v1: `ATPF` magic, little-endian uint32 version, little-endian uint32 JSON payload length, JSON `ATDocument`, then optional opaque binary tail.
- ATPM v1 and ATML v1: their respective 4-byte magic, same 8-byte version/length header, JSON document payload with no trailing bytes.
- ATXM v1: XML `<altoria format="atxm" version="1"><payload>BASE64(JSON)</payload></altoria>`.
- The GDScript codec preserves ATPF binary tail bytes and validates the 16-number transforms and parent graph. Asset binary payloads are preserved in `data_b64` as defined by the backend document type.

## Known limitations

This is a meaningful Godot port expansion, not yet full parity with every native Qt Studio/Player feature. The editor currently has a translate gizmo (not rotate/scale gizmos), basic undo/redo, a box-based 3D preview, and local binary asset import/upload. The Player screens are functional starter interfaces over existing APIs, but advanced social moderation, complete avatar try-on, full economy workflows, chat composition, and pagination still need dedicated UX.

The dedicated server authenticates one-use tickets and simulates movement on the server before replicating player snapshots. Its current simulation is intentionally small: it does not yet use a full server-side collision world, rollback/lag compensation, prediction reconciliation, anti-cheat validation or production interest management. The Luau VM does not yet expose the full Altoria DataModel API.

Godot 4.8, export templates, MSVC and the native extension dependencies were not available in the editing environment. Run the smoke test and editor import checks on your Windows machine before treating the executables as release-ready.
