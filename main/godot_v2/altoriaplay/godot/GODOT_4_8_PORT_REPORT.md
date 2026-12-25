# AltoriaPlay Godot 4.8 port — implementation report

## What was added

The uploaded source archive had a mature Go HTTP backend and a C++/Qt Studio/Player tree, but no Godot project. This change adds a parallel Godot 4.8 project at `altoriaplay/godot/` and leaves the existing native implementation in place.

### Godot client
- Login/logout and persistent bearer-token settings.
- HTTP client using the existing `/altoriaplay-service` namespace and JSON envelope.
- Online presence from authenticated session, Studio activity leases, game activity leases, multi-session heartbeat, and graceful lease release.
- Public game discovery, matchmaking request advertising ENet, game download to local file.
- ENet client, one-use ticket submission and accepted/rejected response.
- Friend, presence, profile, avatar, inventory, catalog, group, forum, chat, development asset, game version and publish-status API helpers.
- Starter first-person controller and reusable game-world/player scenes.

### Godot Studio
- Project hierarchy, instance add/remove, editable name/property inspector.
- 3D preview viewport, Luau source text retention, local JSON project save/open, play-test placeholder.
- Studio presence lease starts when Studio opens and ends when Studio closes; it does not end a concurrent game lease.

### Dedicated game server
- Headless launch mode and Godot's built-in `ENetMultiplayerPeer`.
- Existing internal register/heartbeat/ticket-redemption endpoints.
- Server secret read only from `ALTORIAPLAY_GAME_SERVER_KEY`.
- Server validates one-use join tickets through the Go backend before accepting a peer as authenticated.

### Backend adjustment
- Presence precedence changed to `in_game` (3) > `in_studio` (2) > `online` (1) > `offline` (0), matching foreground gameplay semantics.
- Updated Go presence tests to assert game priority and Studio restoration after the game session ends.

## Not yet feature-complete

This is the first functional migration layer, not a finished replacement for the native product. The following large areas still require implementation and parity testing:

- ATPF/ATPM/ATML/ATXM binary codec and binary asset-tail round-trip.
- Luau VM embedding and parity with existing server/client script APIs; Luau is currently preserved as source text in Studio, not executed by Godot.
- Full scene editor (selection, transform gizmos, undo/redo, multi-select, terrain, material/lighting tools, asset browser, autosave/recovery).
- Complete Player screens and workflows for avatar customization, catalog purchases, economy, groups, forums, direct/group chat, friend requests, settings, and inventory.
- Upload sessions/chunk transfer, asset versioning, draft/publish workflow and publish status UI.
- Server-authoritative replicated gameplay, RPC allow-lists, per-peer rate limits, spawn/despawn replication, physics replication, reconnect and server shutdown orchestration.
- Dedicated exported Player and Studio builds, platform-specific export presets, automated Godot headless tests and Windows CI.

## Verification

- Go files were formatted with `gofmt`.
- `go test ./internal/handlers` was attempted but could not start because this upload has no `go.sum` entries for mysql, pgx, modernc SQLite and x/crypto dependencies.
- Godot 4.8 is not installed in the build environment, so project import/parser validation and a Godot runtime build were not possible.
- ENet handshake and server registration must be tested with a live Go backend, matching `ALTORIAPLAY_GAME_SERVER_KEY`, a published game version, and reachable UDP port.
