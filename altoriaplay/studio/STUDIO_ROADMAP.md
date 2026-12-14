# AltoriaPlay Studio — roadmap implementation status

This roadmap records source-level implementation, not a claim that every target
has been tested on every operating system or that the platform is a production
multiplayer hosting service. “Implemented” means that code and a test or UI path
exist in this repository. Qt/MSVC and the optional Luau branch still require a
Windows build-and-run check.

## Phase 1 — desktop editor foundation

Implemented:

- Qt 6 desktop application with Explorer, Properties, Luau source editor,
  Output, menus, toolbars and local place workflows.
- New/open/save/save-as for `.ATPF`; `.ATXM`, `.ATML` and legacy `.ATPM`
  import/export compatibility.
- Roblox-inspired DataModel document tree, service roots and structural
  validation. Default documents contain Workspace, Players, Lighting,
  ReplicatedStorage, ServerScriptService, StarterGui, SoundService,
  ServerStorage, StarterPlayer and RunService services.
- Basic Part/Folder/Script/LocalScript authoring and property editing.
- AltoriaPlay sign-in, online game/model discovery, game drafts and publication.
- Login compatibility improvements: credential JSON escaping, email/username
  sent through the matching login field, token verification through `/auth/me`,
  server-side logout revocation attempt, and API-host details in diagnostics.
- `BaseSettings.xml` provides the platform API base URL after build.
- Crash recovery snapshots are written atomically to the application data
  directory while a dirty edit session is idle. Startup offers recovery of the
  previous active session; successful explicit saves clear the recovery file.

Remaining:

- A complete settings/preferences window, configurable autosave policy,
  recovery history browser and multi-window/multi-document workflow.
- Qt desktop packaging still needs a clean Windows MSVC + Qt 6.12.1 build and
  runtime smoke test before release certification.

## Phase 2 — scene editor

Implemented:

- OpenGL 3.3 core `QOpenGLWidget` viewport, perspective camera, orbit/pan/zoom,
  depth testing, grid, selected-object axis display and shaded geometry.
- Select/Move/Rotate/Scale tools; Ctrl/Shift multi-selection in the viewport
  and Explorer; ray-based object picking and ray/axis gizmo hit testing.
- Configurable move/rotate/scale snapping and multi-object transforms.
- Duplicate, hierarchy-aware grouping/ungrouping, axis alignment, custom
  selection pivot and reset-pivot operations.
- Document Undo/Redo history (up to 100 snapshots).
- Editable heightfield `Terrain` data with raise/lower/flatten/smooth and
  material-paint brushes. Interactive viewport brush mode supports mouse
  strokes and brush feedback; terrain edits are captured in document history.
- Mesh import for glTF 2.0 binary `.glb`, Wavefront OBJ, ASCII/binary STL,
  and ASCII PLY. GLB import reads embedded binary geometry, mesh primitives,
  scene-node transforms, normals, UV0 and PBR base-colour/metallic/roughness
  factors; it validates container/accessor bounds and triangle indices. Imported
  GLB primitives and supported material factors are rendered in the viewport.
- Selected Parts/MeshParts/Model hierarchies can be exported to GLB 2.0. Export
  bakes supported instance transforms, emits triangle primitives, UVs, normals
  and PBR material factors. The importer/exporter have round-trip tests.
- Project thumbnail capture to PNG and local project branches/snapshots.

Remaining:

- Robust transform gizmos with full handle constraints, rotation rings,
  nonuniform scaling, pivot editing in the viewport and multi-object local vs.
  world coordinate modes.
- Binary PLY, textual `.gltf` with external resources, FBX and robust OBJ
  material-library/texture import. GLB texture/image payloads, skinning,
  morph targets, animation clips, and sparse accessors are not yet imported.
- Terrain chunk LOD, sculpt brush falloff preview, painting across material
  layers and terrain collision mesh generation.
- Material graph/texture authoring, PBR texture maps, instancing, mesh LOD and
  complete GPU resource lifetime/context-loss handling.

## Phase 3 — scripting, characters and Playtesting

Implemented:

- Optional official Luau compiler/VM fetched by CMake and configured with
  `LUAU_EXTERN_C=ON` and static libraries for the C API used by Studio.
- Restricted persistent play-session VM with 1 MiB source cap, 64 MiB VM
  allocator cap, bounded coroutine count, instruction time budget per resume,
  and an aggregate scheduler budget per play tick.
- Studio-managed `task.wait`, `task.spawn`, `task.defer`, `task.delay` and
  `task.cancel`; `task.wait` returns elapsed simulated time when resumed.
- Server and client scripts run in separate Luau VMs. These are isolated script
  globals/contexts in one local process; they currently share the in-process
  DataModel and do not implement authoritative network replication.
- DataModel scripting includes service lookup, Instance creation, child
  traversal, property/position/attribute mutation, reparent/destroy, and
  `BindableEvent` Connect/Fire/Disconnect.
- Server scripts can enumerate `Players:GetPlayers()`. Client scripts receive
  `Players.LocalPlayer`; a test Player and R15 character are created before the
  play VMs start. `Player.Character` and `Player:GetProperty("Character")`
  expose the current character reference, and `CharacterAdded` is available as
  a BindableEvent when the runtime avatar is refreshed.
- Play ticks drive server Heartbeat/Stepped and client Heartbeat/RenderStepped
  callbacks. Errors and script output are sent to Output.
- Basic R15 placeholder rig, 15 Motor6D relationship instances, procedural
  preview motion, health/death state, WASD movement, jump and manual respawn.
- Avatar appearance request reads account body colors and item metadata. The
  current viewport still uses placeholder handles for catalog accessories when
  real mesh/texture payloads are not available.
- Play captures the edit document and Stop restores it.

Remaining:

- Full `Players` lifecycle, real `PlayerAdded`/`PlayerRemoving` semantics,
  event arguments for all signal types, signal disconnection/cleanup across
  script shutdown, and complete Roblox-style property reflection/value types.
- Server/client DataModel replication, authority and ownership; separate
  process security boundaries and a real networked player client.
- Scheduler timer semantics and cancellation edge cases, script lifecycle
  correlation, diagnostics panel, breakpoint/step debugger, autocomplete,
  static analysis and richer stack traces.
- Full animation editor/runtime with keyframe authoring, Motor6D transform
  solving and asset-backed animation playback.
- Collision-aware capsule controller, slopes, stepping, swim/climb/seated
  states, damage/death/respawn events and input rebinding.
- Real avatar mesh, layered clothing, dynamic head and accessory mesh/texture
  asset loading rather than placeholder accessory handles.

In builds where the optional Luau dependency is disabled or unavailable, scripts
are not executed; Studio reports this in Output. The Luau-enabled code path has
not been compiled in this Linux environment because the pinned Luau source could
not be fetched here.

## Phase 4 — projects, assets and publishing

Implemented:

- Local project version snapshots before an existing ATPF file is overwritten.
- Local project branches with create/commit/checkout/delete operations.
- Project crash recovery and local thumbnail capture.
- Development asset list, metadata update, download and delete; selected
  DataModel subtrees can be uploaded as `.ATML` development assets or exported
  as GLB 2.0 binary mesh assets (`asset_type=mesh`, `format=glb`). The API
  validates GLB headers, chunk structure, glTF version and embedded-buffer size.
- Before a downloaded development asset overwrites an existing local file,
  Studio stores a local per-asset snapshot in the application's data directory.
  Local snapshots can be browsed and restored.
- Server-backed immutable development-asset versions: initial upload creates
  version 1; owner-only version listing/download is available; uploading new
  content to an existing asset ID creates the next immutable version while
  preserving earlier version blobs and SHA-256 digests.
- Resumable chunk upload API with owner-bound 24-hour sessions, 64 KiB–4 MiB
  chunk limits, per-chunk and whole-file SHA-256 validation, duplicate-chunk
  idempotence, status lookup, cancellation and atomic completion. Studio uses
  1 MiB chunks and can query server status/retry after an interrupted request.
- Online games can be listed, opened, edited, drafted, published, versioned,
  downloaded by version and deleted by their owner.
- Catalog model manager supports browse, download, publish, metadata update and
  deletion when backend ownership/reference constraints permit it. Studio can
  publish selected geometry as a GLB `MeshPart` catalog item and download GLB
  catalog items back to `.glb` files for import into a place.
- Game dependency manager can link and unlink owned development assets.

Remaining:

- Persisted client-side upload manifests and a dedicated “resume after Studio
  restart” UI. Server sessions remain resumable for 24 hours, but the current
  desktop retry flow resumes in the active app session.
- Automatic thumbnail upload/API storage and project archive/restore endpoints.
- Branch diff/merge, conflict resolution, branch protection and remote project
  version control.
- Collaboration locks, presence-aware live co-editing and conflict-free
  synchronization. The repository currently has no collaboration service.
- Moderation dashboards, signed download manifests, CDN/object storage and
  richer dependency integrity checks across all asset/catalog flows.

The chunked-upload/version API contract is documented in
`STUDIO_ASSET_UPLOAD_API.md`. It is additive to the existing single-request
asset upload route for backward compatibility.

## Phase 5 — rendering, physics, audio and execution

Implemented:

- OpenGL 3.3 viewport draws Parts, imported GLB/OBJ/STL/ASCII-PLY triangles,
  heightfield terrain, SpawnLocations and basic placeholder geometry. GLB
  primitives retain per-primitive material grouping and supported PBR factors.
- The material shader includes a GGX-style direct-light PBR approximation
  with editable metallic/roughness values and a simple ambient term.
- CPU reference skinning for four bone influences per vertex and a validated
  animation keyframe interpolation utility exist in the engine core. The
  viewport does not yet execute a GPU skeletal skinning pipeline or a full
  animation clip controller.
- Built-in physics handles gravity, ground-plane contact and AABB collisions
  between box bodies; optional Jolt is selected when found at configure time.
- WAV preview and local Sound instances are available when Qt Multimedia is
  installed. This is not a spatial audio mixer.
- `altoria-game-server` is a self-hosted headless development server that loads
  an ATPF, simulates basic physics and exposes a small TCP/optional ENet
  development protocol (welcome, ping, snapshot and state broadcast).
- Dedicated server defaults to loopback binding; public binds require an
  authentication token of at least 32 characters. Authenticated peers are
  rate-limited, unsupported/unvalidated client commands are rejected, runtime
  tick/network counters are exposed, and optional ATPF save-on-shutdown is
  supported.
- The Windows build script builds Studio, CLI and the local server, stages an
  installable release folder, and runs `windeployqt` against the staged desktop
  executable when available.

Remaining:

- Shadow maps, image-based lighting, environment probes, material texture maps,
  renderer post-processing, HDR/tonemapping and GPU skeletal skinning.
- Asset streaming/LOD, spatial audio mixing and sound emitters/listeners.
- Production collision/contact solver, continuous collision detection,
  deterministic simulation, complete server-side Luau and validated player
  input handling.
- Real authenticated client connections, authoritative state replication,
  persistence of player state, crash recovery/checkpointing and production
  server health/metrics/observability.
- Cloud host provisioning, matchmaking, process supervision, deployment
  rollback, a packaged end-user player and secure public live-game hosting.

The local development server is not an AltoriaPlay public hosting service, and
publishing an ATPF does not provision a live server. Public bind token checks
are a basic transport gate, not a full authentication/anti-cheat protocol.

## Validation performed for this source update

- Platform-independent C++ core configured and built with CMake/Ninja and
  `-Wall -Wextra -Wpedantic -Werror`.
- CTest: `altoria-studio-format-roundtrip`, `altoria-studio-engine-smoke`, and
  `altoria-studio-roadmap-features` pass (3/3). The roadmap suite covers ray
  picking, multi-selection transforms/snapping, hierarchy editing, terrain
  edits/serialization, OBJ/STL/PLY parsing, CPU skinning, character state,
  animation interpolation, branch/path safety, local asset version restore,
  project recovery, and dedicated-server safety configuration.
- Go backend source and tests were formatted with `gofmt`. Go tests could not
  be executed here because the upload has no `go.sum` and the environment
  cannot fetch the required Go modules (MySQL, pgx, modernc SQLite and x/crypto).
- The Qt desktop GUI, Qt OpenGL viewport, optional Qt Multimedia branch and
  Luau-enabled play-session implementation have not been compiled here because
  the environment has no Qt 6 kit and cannot fetch Luau from GitHub.
- A Windows MSVC 2022 + Qt 6.12.1 build and runtime smoke test remain required.

## Windows desktop build requirements

- Visual Studio 2022 x64 with MSVC and CMake 3.25+.
- Qt 6 MSVC 2022 x64 with Widgets, Network, OpenGL and OpenGLWidgets; Qt
  Multimedia is optional for WAV preview.
- Graphics driver supporting desktop OpenGL 3.3 core profile.
- Git and Internet access on first configure for pinned libcurl/Luau sources.
- Set `CMAKE_PREFIX_PATH` to the Qt kit and run `BUILD-WINDOWS.bat` from this
  directory. Do not mix the MSVC build with a MinGW Qt kit.
- The script stages a release package at
  `%LOCALAPPDATA%\AltoriaPlayStudioBuild\package` containing the desktop Studio,
  CLI and local dedicated server. Run Studio from that staged folder so its
  server executable is found beside it.


## Modernization follow-up

See [PLAYER_AND_ENGINE_ARCHITECTURE.md](PLAYER_AND_ENGINE_ARCHITECTURE.md) for
the standalone Player lifecycle, transport v2 design, authoritative simulation,
physics/rendering release gates and the social API client additions. The Player
application itself and production Vulkan/replication systems remain future
implementation work; they are not represented as complete by this source update.
