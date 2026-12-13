# AltoriaPlay Studio — Qt 6 / C++ implementation status

This update builds on the Phase 1 archive and delivers the editor/runtime and
platform-management increments that can be implemented against the APIs present
in this repository. It is not a claim that AltoriaPlay now has feature parity
with Roblox Studio or a production game runtime.

## Phase 1 — desktop editor foundation (included)

- Qt 6 desktop application with Explorer, Properties, Luau source editor,
  Output, menus, toolbars and local place workflows.
- New/open/save/save-as for `.ATPF`; `.ATXM`, `.ATML` and legacy `.ATPM`
  import/export compatibility.
- Roblox-inspired DataModel document tree, service roots and structural
  validation.
- Basic Part/Folder/Script/LocalScript authoring and property editing.
- AltoriaPlay sign-in, online game/model discovery, game drafts and publication.
- `BaseSettings.xml` provides the platform API base URL after build.

## Phase 2 — scene editor (implemented core; advanced tools remain)

- Hardware-backed Qt `QOpenGLWidget` viewport targeting OpenGL 3.3 core.
- Perspective camera, orbit, pan, zoom, depth testing, shaded box geometry,
  scene grid, material color presets and selected-object axis display.
- Select/Move/Rotate/Scale tools with keyboard shortcuts 1–4.
- Document-level Undo/Redo history (up to 100 snapshots).
- Base terrain creation as a large anchored grass Part; this is a starter
  baseplate, not a sculptable heightfield terrain system.
- Import/export model hierarchy and custom material color editing.
- Not yet included: multi-selection, snapping, robust ray-based gizmo handles,
  terrain sculpt/paint tools, mesh import, PBR texture/material graphs and
  renderer integration for arbitrary imported meshes.

## Phase 3 — scripting and play test (initial runtime integration)

- Official Luau compiler/VM remains an optional CMake-fetched dependency for
  the Qt desktop build.
- Mutable DataModel bindings: `Instance.new`, service lookup, child traversal,
  property/position/attribute mutation, reparenting, destroy and `BindableEvent`
  Connect/Fire/Disconnect.
- Restricted VM removes OS, filesystem, dynamic-loader and debug entry points;
  scripts have a time budget, 1 MiB source cap and 64 MiB VM allocator budget.
- Play captures an edit snapshot, runs existing Script/LocalScript sources once
  as startup scripts, simulates physics on a timer and restores the edit
  document on Stop.
- This is not yet a full Roblox-compatible API: there is no persistent VM
  scheduler, `task.wait`/coroutines, separate server/client contexts, networking,
  full typed value semantics, full property reflection, signal lifecycle across
  different script VMs, autocomplete or complete diagnostics. In builds without
  the Luau dependency, scripts are not executed and Output reports that fact.

## Phase 4 — projects, assets and publishing (repository API workflows)

- Local version snapshots are saved under `.altoria_versions` before a local
  project file is overwritten; users can browse and reopen those snapshots.
- Online games can be listed, opened, edited, drafted, published, versioned,
  downloaded by version and deleted by their owner.
- Every successful game publication stores an immutable ATPF version snapshot
  with version number, SHA-256 digest and creation timestamp.
- Development asset manager supports list, metadata update, download and delete;
  selected DataModel subtrees can be uploaded as `.ATML` development assets.
- Game dependency manager can link and unlink owned development assets; the API
  enforces ownership and returns whether republishing is required. Studio unwraps
  the service's standard `{ok,data}` response envelope for all list/create flows.
- Catalog model manager supports browse, download, publish, metadata update and
  deletion when the backend permits removal (no inventory/avatar references).
- New endpoints are owner-scoped. Deletion returns a conflict/error if an asset
  is still referenced. API routes are registered in the same server as the
  existing game/catalog routes.
- Not yet included: resumable/chunked uploads, thumbnail generation, moderation
  dashboards, project branching, collaborative editing or archival/restore.

## Phase 5 — rendering, physics and execution (usable foundation, not complete)

- The Studio viewport now draws perspective 3D geometry with the Qt OpenGL 3.3
  pipeline. Its current scene primitive renderer covers Parts, MeshParts as box
  proxies, SpawnLocations and Terrain/baseplate instances.
- Built-in physics handles gravity, ground-plane contact and AABB collisions
  between dynamic and anchored/static boxes (the current shape collision is an
  AABB approximation, not a full rigid-body contact solver). An optional Jolt backend is still
  selected when Jolt is available at configure time.
- Play/Stop integrates the physics world with the document and rolls runtime
  transforms back on Stop.
- Not yet included: a production renderer with mesh/animation/skinning, PBR,
  shadows, post-processing, Vulkan swapchain/presentation, sound, a production-grade character controller, a packaged standalone player, deterministic replication or an
  end-to-end live game-hosting runtime. Publishing stores ATPF place data on the
  platform; it does not provision a live server process by itself.

## Validation performed for this update

- Linux C++ core configured and built with CMake/Ninja.
- C++ core also built with `-Wall -Wextra -Wpedantic -Werror`.
- CTest: `altoria-studio-format-roundtrip` and `altoria-studio-engine-smoke`
  both pass. The engine smoke test includes a dynamic box settling on a static
  platform as well as DataModel and Luau-availability checks.
- Go files were formatted with `gofmt`. Full Go tests could not run because
  this environment cannot download the modules declared in `go.mod` and the
  checkout has no `go.sum` entries for them.
- Qt 6, Qt OpenGLWidgets and the Luau fetched source are unavailable in this
  environment. Therefore the Qt desktop target, OpenGL viewport and Luau-enabled
  C++ branch have not been compiled here. A Windows MSVC + Qt 6 build remains
  necessary before treating the desktop release as verified.

## Windows desktop build requirements

- Visual Studio 2022 x64 with MSVC and CMake 3.24+.
- Qt 6 MSVC 2022 x64 with Widgets, Network, OpenGL and OpenGLWidgets.
- Graphics driver supporting desktop OpenGL 3.3 core profile.
- Git and Internet access on first configure for pinned libcurl/Luau fetches.
- Set `CMAKE_PREFIX_PATH` to the Qt kit and run `BUILD-WINDOWS.bat` from this
  directory. Do not mix the MSVC build with a MinGW Qt kit.


## Avatar and playtest update

- Studio can insert a basic R15-style placeholder character into `Workspace`.
  The model contains a `Humanoid`, a hidden `HumanoidRootPart`, and 15 visible
  body-part `Part` instances with editable body colors.
- The Humanoid exposes editable `Health`, `MaxHealth`, `WalkSpeed` and
  `JumpPower` properties in the Properties panel.
- The platform client can request the authenticated account appearance from
  `GET /altoriaplay-service/users/me/avatar`. The response's body colors and
  equipped-item metadata are stored on the Studio character. The current
  viewport applies the body colors; it does not yet load/render accessory meshes,
  clothing textures, layered clothing or dynamic-head assets.
- Play automatically creates a controllable placeholder avatar. When Studio
  has a saved account token, it asynchronously fetches the latest account
  appearance and replaces the placeholder. `WASD` moves the character and
  `Space` jumps. Stop restores the original edit document.
- This is a first playable character foundation, not a complete Humanoid
  implementation. It does not yet include Motor6D joints, animation playback,
  avatar mesh/skin rendering, accessory attachment, collision-aware character
  controller, swimming/climbing/seated states, damage/death/respawn, server
  replication, or Roblox-compatible Humanoid events and APIs.


## Windows build compatibility follow-up

- Luau 0.750 is configured with `LUAU_EXTERN_C=ON` and `LUAU_BUILD_SHARED=OFF`.
  This makes the VM's `lua_*` and compiler's `luau_*` APIs use the C linkage
  expected by `luau_runtime.cpp`, resolving the reported class of MSVC
  unresolved-external linker errors.
- The Windows build script discovers CMake from `PATH` or common install paths
  and uses `%LOCALAPPDATA%\AltoriaPlayStudioBuild` by default rather than
  `%TEMP%`. `ALTORIA_STUDIO_BUILD_DIR` can override that location.
- The Linux platform-independent C++ core was rebuilt after these edits and
  both CTest tests passed. A Qt 6.12.1 + MSVC 2022 GUI build has not been run in
  this environment; the updated Windows package still requires that final
  verification on the target machine.
