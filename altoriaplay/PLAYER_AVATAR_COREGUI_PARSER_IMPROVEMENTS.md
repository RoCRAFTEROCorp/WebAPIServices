# AltoriaPlay – parser, avatar, Player and CoreGui improvements

This update addresses the serialization and rendering path between the Go platform API, the C++ dedicated game server, and the Qt/OpenGL Player.

## 1. File-format parser changes

The C++ format layer now exposes byte-buffer readers as well as file readers:

- `read_atpf_bytes` – ATPF place files, including their binary tail.
- `read_atpm_bytes` – ATPM model/item files.
- `read_atml_bytes` – ATML binary document files.
- `read_atxm_bytes` – ATXM XML envelope files.

The JSON parser accepts either `class` or `class_name`. Serialization retains untouched typed JSON properties (booleans, numbers, arrays and nested objects), while mutable string properties from the editor are applied as overrides. Float transforms are written with round-trip precision and the classic numeric locale.

ATXM parsing accepts either XML attribute order and either quote style, ignores legal whitespace in the Base64 payload, and rejects malformed Base64, unsupported root attributes, missing payload/root tags and trailing non-whitespace content. The Go backend also accepts the legacy `class_name` field (while emitting canonical `class`) and validates the logical instance hierarchy for ATPM, ATML and ATXM uploads instead of merely decoding their JSON/XML envelopes. Existing hierarchy validation remains active before C++ writing.

## 2. Public avatar asset delivery

The Go API now exposes:

`GET /altoriaplay-service/users/{user_id}/avatar/items/{item_id}/asset`

The handler only serves the binary asset when all of the following are true:

1. The item appears in that user's `user_avatar_items` table.
2. The user still owns the item in `user_inventory`.
3. The catalog item is published.
4. The asset is non-empty and within `formats.MaxAssetBytes`.

The response includes an ETag, a short public cache lifetime, `X-Content-Type-Options: nosniff`, an inline filename and the catalog asset type. It does not expose a user's general inventory.

## 3. Player avatar and model rendering

The Player now requests the authenticated user's appearance from `/users/me/avatar`. For remote users it requests `/users/{id}/avatar`, using the `account_user_id` carried in dedicated-server welcome/state messages. The platform account ID is deliberately kept separate from the transient network player ID.

The previous single blue placeholder cuboid has been replaced with a segmented R15-style procedural body. Head, torso, left/right arms and legs use the per-user `body_colors`. A basic gait animation helps distinguish moving players. Publicly equipped accessory assets are fetched through the restricted route above.

The model upload path also attempts to decode direct GLB/OBJ assets and model documents containing embedded GLB/OBJ bytes. Place `MeshPart` instances can resolve mesh data from `mesh_data_b64`, `mesh_b64`, `mesh_asset_id` or `mesh_id`, and are drawn using their actual mesh buffers when the embedded data is supported. A cube remains as a fallback for an unsupported or missing mesh.

## 4. CoreGui

The in-game HUD has been reorganized into a compact top bar with the player/session label, health bar, Backpack, Players and Chat controls. Keyboard shortcuts are `B` for Backpack, `Tab` for the player list and `Esc` for the in-game menu. The chat and player list are dockable side panels. Backpack opens a dedicated list dialog rather than a generic message box.

## 5. Verification

Verified in this environment:

- `go test ./internal/formats` – passed, including legacy `class_name` compatibility and strict ATPM/ATXM model validation.
- CMake headless build of the C++ core, dedicated server and test targets – passed.
- CTest – 4/4 tests passed: format round-trip, engine smoke, roadmap features and network protocol.

The Qt graphical Player target was not compiled here because Qt6 development libraries are not installed in this environment. The Go handler integration test was added, but `go test ./internal/handlers` cannot currently start because the uploaded project is missing `go.sum` entries for MySQL, PostgreSQL, SQLite and `golang.org/x/crypto` dependencies. These are environment/repository dependency limitations, not successful test results.

## 6. Current rendering limitations

This is an improvement to the existing renderer, not yet a full Roblox-equivalent avatar pipeline. The body is a procedural block-based rig, not a skinned character mesh. Accessory placement is approximate and based on asset type. The current Player renderer uses static GLB/OBJ geometry and base material colours; it does not yet implement texture image sampling, full PBR maps, skeletal skinning, animation clips, layered clothing deformation, or arbitrary avatar body meshes. Those require a richer avatar manifest and renderer/material pipeline shared by Studio and Player.

The ATPF parser preserves the binary tail byte-for-byte, but the schema supplied with this project does not define per-asset offsets/lengths, vertex stride/layout, index format, or the mapping between a tail segment and a `MeshPart`. The Player therefore cannot safely interpret arbitrary raw vertex/texture tail blocks yet. A versioned asset manifest (or a self-describing GLB/ATPM asset) is needed before that data can be rendered reliably.
