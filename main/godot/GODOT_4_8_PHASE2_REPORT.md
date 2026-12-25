# AltoriaPlay Godot 4.8 — Phase 2 integration report

This update is based on the Go backend's `internal/formats/atpf.go` and the registered HTTP routes in `cmd/server/main.go` from the supplied source archive.

## Integrated in this source update

- GDScript format codec for ATPF, ATPM, ATML and ATXM v1, matching the backend's 12-byte little-endian binary headers, JSON payloads, ATPF binary tail and ATXM XML/Base64 envelope. The codec validates names, IDs, parent references, transforms, instance count and asset count.
- Studio now creates and edits a scene hierarchy, shows a 3D preview, selects objects, edits names and position, adds/deletes parts, has undo/redo actions, opens/saves ATPF and imports binary assets.
- Asset Browser reads development assets and uploads imported binary assets through the backend's chunked upload session endpoints; the same uploader can target an existing asset ID to create a new asset version.
- The backend development-asset upload validator now accepts ATML v1 as a first-class format, matching the existing ATML decoder and catalog allow-list.
- Studio publishes an ATPF byte stream through the existing game publish route and records the returned game ID.
- Player launcher exposes Friends, Friend Requests, Catalog, Inventory, Wallet/Transactions, Groups, Forums and Chats through the existing API methods.
- Player game presence starts only after the dedicated server has redeemed the one-use ticket and accepted the peer, not when matchmaking merely returns a ticket.
- ENet client/server signals now include a real `disconnected` signal, fixing a launcher connection to a missing signal.
- Dedicated server tracks authenticated peers, accepts input messages only from authenticated peers, simulates simple movement server-side, and sends state snapshots to connected clients.
- Windows export presets and a PowerShell build script are included.
- A Luau GDExtension source/CMake project is included. It fetches godot-cpp and Luau at build time, compiles bytecode and executes scripts in a VM with OS/IO/debug/package globals removed.

## Important limitations / next engineering phase

- Studio includes a functional 3-axis translate gizmo plus inspector position editing and visual selection. Rotate/scale gizmos, snapping, local/world modes and a complete transactional undo/redo command stack remain future work.
- The 3D editor preview currently instantiates Part-like objects as boxes. glTF/GLB import is retained as binary asset data and uploaded, but automatic model/material/texture import and asset placement are not yet complete.
- Player exposes actionable starter screens for friends/friend requests, catalog purchases, avatar data, inventory, wallet/transactions, groups, forums and chats. They are not yet full production UX with every moderation, purchase, wear/remove, messaging and pagination flow.
- Asset upload is implemented for a selected local asset and the API supports creating a new version against an existing asset ID. Asset version browsing, rollback and upload-resume UI remain to be added.
- Game publishing supports create-game-then-publish, cloud draft saving and version-history display. Publish status detail and version rollback UI remain to be wired.
- The server-side movement simulation is authoritative for position snapshots, but collision/physics currently uses a simple bounded vertical integration, not Godot PhysicsServer3D world collision, lag compensation, prediction/reconciliation, anti-cheat validation or production replication.
- Luau GDExtension is source-integrated but must be compiled for each target platform. It is not bundled as a prebuilt DLL/SO, and the CMake FetchContent build needs internet access and the matching Godot 4.8 editor/export templates.
- The Windows presets use the same launcher project for Player/Studio (Studio opens as an in-app editor) and a separate headless server executable. They require Godot 4.8 export templates.

## Validation

No Godot executable or Godot 4.8 export templates are installed in the editing environment, so GDScript parser/import validation and native extension compilation could not be run here. The scripts were statically reviewed and obvious runtime signal/API mismatches in the previous port were corrected. Run `build/build-windows.ps1` on a Windows machine with Godot 4.8 installed to perform the authoritative import and export checks.

## Defects corrected in the previous Godot scripts

- Added the missing `AltoriaGameNet.disconnected` signal and connected the MultiplayerAPI disconnect callback.
- Fixed Player game-list parsing so it accepts the backend's normal `data: [...]` response as well as a `{games: [...]}` wrapper.
- Corrected the Player presence transition so matchmaking ticket creation does not mark a user In Game before the dedicated server accepts the ticket.
- Fixed Studio's generated transform matrix from 13 values to the required 16-value column-major 4x4 transform.
- Added missing platform API wrappers used by the new Player/Studio screens, corrected friend-request JSON (`to_user_id`) and chat message JSON (`body`), and fixed asset upload chunk request wiring.
- Added ATML to the backend development-asset upload format normalizer and validator; it was already present in the format package and default asset type allow-list but was not accepted by the upload handler.

## Checks performed in this workspace

- `go test ./internal/formats` passed.
- `gofmt` completed for the modified Go handler and its ATML upload test.
- Static GDScript checks passed for indentation consistency, `res://` references, scene resource references and cross-script autoload member references.
- `go test ./internal/handlers` could not run because this source archive has no required `go.sum` entries for the configured SQL drivers and crypto dependency.
- Godot 4.8 is not installed here, so the GDScript parser, editor import, GDExtension compiler/linker and Windows export presets still need to be exercised on the target machine with the included PowerShell checks.
