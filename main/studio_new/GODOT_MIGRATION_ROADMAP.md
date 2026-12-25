# Godot 4.8 migration roadmap

## Feature mapping

| Existing AltoriaPlay capability | Godot 4.8 layer | Status |
|---|---|---|
| Go HTTP backend, auth, token sessions | Reused without replacement | Integrated |
| Presence leases and friend presence | Shared autoload API; session heartbeats | Initial integration |
| Game listing and matchmaking | Launcher + `/games/{id}/join` | Initial integration |
| Dedicated servers and capacity leases | Godot headless server + built-in ENet | Initial integration |
| Ticket redemption | Server control-plane HTTP request | Requires live integration test |
| Player movement/camera | CharacterBody3D controller | Starter implementation |
| Studio hierarchy and inspector | Tree + property editor | Starter implementation |
| Project save/open | JSON project document | Initial local format |
| Luau scripting | Source text retained in Studio | Runtime bridge still required |
| ATPF/ATPM/ATML/ATXM formats | Existing native C++ codecs | Godot codec port required |
| Vulkan/OpenGL renderer | Godot renderer replaces native backend | Godot renderer configuration |
| Jolt physics | Godot PhysicsServer3D/Jolt extension evaluation | Not yet ported |
| Avatar, catalog, inventory, economy | Existing HTTP routes | API/UI integration pending |
| Friends, requests, chats, groups, forums | Existing HTTP routes | API/UI integration pending |
| Development assets, versions, chunked uploads | Existing HTTP routes | API/UI integration pending |
| Publishing and version history | Existing HTTP routes | ATPF export + API integration pending |
| Server-side Luau game simulation | Existing Luau runtime | Godot server VM bridge required |

## Recommended phases

1. **Transport correctness:** align Godot RPC names/authority, redeem-ticket response parsing, player identity assignment, reconnect and disconnect handling; integration tests over LAN and WAN.
2. **Project compatibility:** port ATPF reader/writer with binary asset tails and hash verification; round-trip fixtures against the native codec.
3. **Studio editor:** scene graph, 3D selection/manipulation gizmos, property reflection, undo/redo command stack, asset browser, script tabs, autosave/recovery.
4. **Luau:** embed Luau VM as a GDExtension or GDNative-style module for client/server parity; do not silently substitute GDScript for existing Luau.
5. **Player:** account/profile/avatar, discover/search, details, friends/presence/chat, inventory/catalog, game download/cache, loading/error/reconnect screens.
6. **Publishing:** game drafts, asset upload sessions/chunks, version creation, publish status, rollback.
7. **Dedicated runtime:** server-authoritative physics, player spawn/replication, RPC validation, rate limits, ticket-to-user binding, metrics, graceful unregister.
8. **Quality:** automated Godot headless tests, Go API contract tests, CI export presets for Windows/Linux, crash/lease tests.

## Production security requirements

- Never ship `ALTORIAPLAY_GAME_SERVER_KEY` in Player or Studio.
- Validate a one-use ticket on the dedicated server before accepting a peer.
- Bind authenticated user ID to the ENet peer on the server; never trust a client-supplied user ID.
- Apply per-RPC authority, payload limits, rate limits, and server-side validation.
- Use HTTPS for platform HTTP requests and protect server control-plane routes behind a private network or secret manager.
