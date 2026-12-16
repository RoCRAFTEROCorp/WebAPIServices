# Godot 4.8 migration – implementation status

This update hardens and extends the Godot implementation. It does **not** claim complete production parity with the former Qt/C++ application. A full zero-defect guarantee is impossible without running the exact Godot 4.8 editor/exporter and live backend integration tests on the target platforms.

## Implemented or strengthened in this update

- Rebuilt the platform HTTP autoload with typed response parsing, URL validation, login/restore/logout, persistent settings, presence-session heartbeats and best-effort close cleanup.
- Added typed API facade methods for games, friends, profiles, inventory, catalog, groups, forums and chats.
- Rebuilt ENet autoload and aligned the snapshot/player signals consumed by `game_world.gd`.
- Corrected the game client input RPC name mismatch.
- Reworked the dedicated server control flow: server-key validation, registration, heartbeat, ticket redemption against the backend's registered redemption route, peer-to-user binding, bounded movement input, server-side movement simulation, snapshots and unregister request on shutdown.
- Studio save now writes ATPF through the format codec instead of writing plain JSON with an `.atpf` extension.
- Added ATPF file opening and local asset import with a 50 MiB cap, Base64 preservation and SHA-256 metadata.
- Added the Luau service as an autoload when its native extension is available.

## Still not complete / requires integration work

- Luau DataModel parity (`game`, `workspace`, Instance classes, signals, services, replication bindings) is not implemented by the current extension; the existing VM bridge is a restricted execution foundation only.
- Studio still needs production transform gizmos, viewport picking, rotation/scale tools, robust command-based undo/redo for every operation, asset thumbnails/metadata, autosave recovery, collaborative editing and full property reflection.
- Player still needs complete polished screens and endpoint-specific workflows for avatars, catalog purchase, wallet, inventory, friend requests, group walls/announcements, forums, chats, search, game details, download/cache and join flow. The current launcher exposes API-backed data views, not all mutation workflows.
- Asset import is local only. Authenticated multipart/chunked upload, upload resume, server-side hash verification, asset versioning and publish transaction flow require exact endpoint contract wiring.
- Dedicated simulation is a minimal authoritative movement loop, not a complete physics/game runtime. Collision worlds, server-side Godot physics scene loading, reconciliation/prediction, RPC quotas, anti-cheat, per-user rate limits, secure ticket replay protection and disconnect lease integration need further work.
- Windows/Linux export presets exist, but release artifacts, signing, crash reporting and CI matrix validation have not been run here.

## Required validation on the target machine

Run with the official Godot 4.8 executable from this folder:

```powershell
godot --headless --path . --editor --quit
```

Then run:

```powershell
godot --headless --path . --script res://tests/format_codec_smoke.gd
```

Run the backend contract tests from `altoriaplay`:

```powershell
go test ./...
```

Finally test a LAN session with two clients and a dedicated server. Do not expose the server control-plane key to Player or Studio builds.

## Security note

The server redeems join tickets through `POST /altoriaplay-service/internal/game-servers/{server_id}/tickets/redeem` and associates the returned user ID with the ENet peer. If the deployed backend returns a different JSON envelope, adapt `_unwrap()`/`_redeem_ticket()` to that contract; do not fall back to trusting a user ID supplied by the client.
