# AltoriaPlay Godot 4.8 companion implementation

This is an additive Godot 4.8 project under `altoriaplay/godot/`. It preserves the existing Go HTTP backend and C++ Studio/Player in the repository; it does not overwrite the proven clients. Godot's built-in `ENetMultiplayerPeer` is used for the game transport.

## Included in this first migration layer

- Godot launcher with configurable backend URL, login/logout, game discovery and matchmaking UI.
- Shared HTTP API client with bearer authentication and the existing `/altoriaplay-service` route namespace.
- Presence leases: Studio session start, game session start, independent heartbeats and per-app end; login itself provides Online through the backend auth session. The Go backend remains the source of truth and its 60-second lease handles process crashes.
- ENet client connection bootstrap using the matchmaking response.
- Godot dedicated server mode: ENet listener, authenticated server registration, 10-second server heartbeat, capacity reporting, one-use join ticket redemption using the existing server control-plane key. A dead server registration expires through the backend's 35-second heartbeat lease.
- Initial Studio shell with project hierarchy, editable properties, Luau source preservation, local project JSON save/open, and play-test viewport.
- First-person CharacterBody3D controller.

## Run

Open this folder in Godot 4.8. Set the API URL in the launcher (default `http://127.0.0.1:8080`). The server binary is run headlessly with:

```sh
ALTORIAPLAY_GAME_SERVER_KEY="<32+ character server secret>" godot --headless --path altoriaplay/godot -- --game-id=123 --game-version=1 --host=your.public.host --port=7777 --max-players=32 --api=https://api.example.com
```

The API server must have `ALTORIAPLAY_GAME_SERVER_KEY` set to the same secret. The dedicated server advertises `transport: enet`; matchmaking clients request ENet only.

## Existing backend contracts used

- `POST /auth/login`, `GET /auth/me`, `POST /auth/logout`
- `POST /presence/sessions/studio/start`
- `POST /presence/sessions/games/{game_id}/start`
- `POST /presence/sessions/{session_id}/heartbeat`, `DELETE /presence/sessions/{session_id}`
- `GET /games`, `GET /games/mine`, `POST /games/{id}/join`
- `POST /internal/game-servers/register`, `PUT /internal/game-servers/{server_id}/heartbeat`, `DELETE /internal/game-servers/{server_id}`
- `POST /internal/game-servers/{server_id}/tickets/redeem`

All paths above are prefixed with `/altoriaplay-service`.

## Important migration boundaries

This is a substantial foundation, not a claim that every existing native feature has already been ported. The source archive has a broad native Studio/Player and Go API, including social, avatar, catalog, economy, groups, forums, asset versioning, chunked uploads, publishing, and ATPF. The Godot client in this first migration layer exposes authentication, games, friends/presence API helpers, Studio hierarchy/inspector, and matchmaking. The remaining feature parity work is listed in `GODOT_MIGRATION_ROADMAP.md`.

The client/server ENet RPC handshake and ticket redemption are wired to the exact backend response (`data.user_id`) but still need integration testing against a live backend and a real public network. The server key is never sent to Player or Studio. The Godot project cannot be compiled in this environment because the Godot 4.8 editor/runtime is not installed.

## C# platform client

The project now includes `AltoriaPlay.csproj`, the `AltoriaPlayApi` C# autoload,
`PlatformHub.cs`, and `scenes/platform_hub.tscn`. See
[`README_CSHARP_PLATFORM.md`](README_CSHARP_PLATFORM.md) for the full backend endpoint
coverage, authentication boundary, and launch instructions. The original GDScript gameplay
and Studio runtime remain intact for compatibility.
