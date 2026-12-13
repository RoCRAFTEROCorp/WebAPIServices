# AltoriaPlay Studio — roadmap implementation status

This document records what is present in this source package and what still
requires work or backend infrastructure. “Implemented” below means a source
implementation exists; it does not imply that the Qt/MSVC desktop build or a
production deployment has been verified in this environment.

## Phase 1 — desktop editor foundation

- Qt 6 desktop application with Explorer, Properties, Luau source editor,
  Output, menus, toolbars and local place workflows.
- New/open/save/save-as for `.ATPF`; `.ATXM`, `.ATML` and legacy `.ATPM`
  import/export compatibility.
- Roblox-inspired DataModel document tree, service roots and structural
  validation; default `RunService` and its `Heartbeat`, `Stepped` and
  `RenderStepped` signals are included.
- Basic Part/Folder/Script/LocalScript authoring and property editing.
- AltoriaPlay sign-in, online game/model discovery, game drafts and publication.
- Login compatibility improvements: both `username` and `email` fields are
  sent; credential JSON is escaped; a returned token is checked through
  `/auth/me`; logout attempts server-side revocation.
- `BaseSettings.xml` provides the platform API base URL after build.

## Phase 2 — scene editor

Implemented source features:

- OpenGL 3.3 core `QOpenGLWidget` viewport, perspective camera, orbit/pan/zoom,
  depth testing, grid, selected-object axis display and shaded geometry.
- Select/Move/Rotate/Scale tools; Ctrl/Shift multi-selection in the viewport
  and Explorer; ray-based object picking and ray/axis gizmo hit testing.
- Configurable move/rotate/scale snapping and multi-object transforms.
- Document Undo/Redo history (up to 100 snapshots).
- Editable heightfield `Terrain` data with raise/lower/flatten/smooth and
  material-paint brushes. The UI accepts terrain-local brush centre/radius;
  it is not yet a drag-and-paint sculpt cursor.
- Wavefront OBJ import with face triangulation, UV/normal parsing and rendered
  triangle geometry. OBJ material-library/texture import is not implemented.
- Project thumbnail capture to PNG and local project branches/snapshots.

Remaining editor work: pivot editing, hierarchy-aware grouping/align/duplicate,
full multi-selection transform gizmos, viewport brush cursor/stroke undo,
terrain chunk LOD, more mesh formats, material graph/texture authoring, and
complete GPU resource lifetime management.

## Phase 3 — scripting, characters and Playtesting

Implemented source features:

- Optional official Luau compiler/VM fetched by CMake and configured with
  `LUAU_EXTERN_C=ON` and static libraries for the C API used by Studio.
- Restricted persistent play-session VM with 1 MiB source cap, 64 MiB VM
  allocator cap, bounded coroutine count, instruction time budget per resume,
  and an aggregate scheduler budget per play tick.
- `task.wait`, `task.spawn`, `task.defer`, `task.delay` and `task.cancel` are
  provided for Studio-managed coroutines. `task.wait` returns elapsed simulated
  time when resumed.
- Server and client scripts run in separate Luau VMs. These are isolated script
  globals/contexts in one local process; they currently share the in-process
  DataModel and do not implement authoritative network replication.
- DataModel scripting includes service lookup, Instance creation, child
  traversal, property/position/attribute mutation, reparent/destroy, and
  `BindableEvent` Connect/Fire/Disconnect.
- Play ticks drive server Heartbeat/Stepped and client Heartbeat/RenderStepped
  callbacks. Errors and script output are sent to Output.
- Basic R15 placeholder rig, 15 Motor6D relationship instances, procedural
  preview motion, health/death state, WASD movement, jump and manual respawn.
- Avatar appearance request reads account body colors and item metadata. The
  current viewport still uses placeholder handles for catalog accessories when
  real mesh/texture payloads are not available.
- Play captures the edit document and Stop restores it.

Remaining scripting/character work: client/server DataModel replication and
ownership, `Players`/character lifecycle parity, complete signal lifecycle and
argument semantics, scheduler timers beyond basic task calls, proper typed
property reflection, task error correlation, debugger/breakpoints/autocomplete,
full animation authoring/playback with Motor6D transform solving, collision-
aware capsule character movement, swim/climb/seated states, and real avatar
mesh/clothing/accessory asset loading.

In builds where the optional Luau dependency is disabled or unavailable, scripts
are not executed; Studio reports this in Output.

## Phase 4 — projects, assets and publishing

Implemented source features:

- Local project version snapshots before an existing ATPF file is overwritten.
- Local project branches with create/commit/checkout/delete operations.
- Development asset list, metadata update, download and delete; selected
  DataModel subtrees can be uploaded as `.ATML` development assets.
- Before a downloaded development asset overwrites an existing local file,
  Studio stores a local per-asset snapshot in the application's data directory.
  Local snapshots can be browsed and restored. These are workstation backups,
  not immutable versions on the platform API.
- Project viewport thumbnail capture to PNG.
- Online games can be listed, opened, edited, drafted, published, versioned,
  downloaded by version and deleted by their owner.
- Catalog model manager supports browse, download, publish, metadata update and
  deletion when backend ownership/reference constraints permit it.
- Game dependency manager can link and unlink owned development assets.

Remaining platform work: server-backed immutable asset-version endpoints,
resumable/chunked uploads (the current API uses single-request uploads with a
50 MiB limit), automatic thumbnail upload/API storage, project archival/restore,
branch merges, collaboration locks/merging and presence-aware live co-editing,
moderation dashboards, and full content hash verification on downloaded assets.
The current repository API does not expose a collaboration or upload-session
contract, so Studio does not invent one.

## Phase 5 — rendering, physics, audio and execution

Implemented source features:

- OpenGL 3.3 viewport draws Parts, imported OBJ triangles, heightfield terrain,
  SpawnLocations and basic placeholder geometry.
- The material shader includes a GGX-style direct-light PBR approximation with
  editable metallic/roughness values and a simple ambient term.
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
- The Windows build script now builds Studio, CLI and the local server, stages
  an installable release folder, and runs `windeployqt` against the staged
  desktop executable when available.

Remaining production runtime work: shadow maps, image-based lighting, material
textures/maps, renderer post-processing, full mesh GPU skinning, asset streaming,
spatial audio, production collision/contact solver, complete server-side Luau,
validated client input handling, authentication/anti-cheat/rate limiting,
client replication, persistence, crash recovery, server health/metrics, cloud
host provisioning and a packaged end-user player. The local development server
is not an AltoriaPlay public hosting service, and publishing an ATPF does not
provision a live server.

## Validation performed for this source update

- Platform-independent C++ core configured and built with CMake/Ninja and
  `-Wall -Wextra -Wpedantic -Werror`.
- CTest: `altoria-studio-format-roundtrip`, `altoria-studio-engine-smoke`, and
  `altoria-studio-roadmap-features` pass (3/3). The roadmap suite covers ray
  picking, multi-selection transform/snapping, terrain edit/serialization,
  OBJ triangulation, CPU skinning, character state/death/respawn, animation
  interpolation, branch safety and local asset version restore.
- The desktop Qt GUI, Qt OpenGL viewport, optional Qt Multimedia branch and
  Luau-enabled play-session implementation have not been compiled here because
  the environment has no Qt 6 kit and cannot fetch Luau from GitHub.
- Go backend tests were not run in this environment; its module dependencies
  could not be fetched in the earlier validation session.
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
