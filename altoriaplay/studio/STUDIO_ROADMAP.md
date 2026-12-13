# AltoriaPlay Studio — Qt 6 / C++ implementation roadmap

This repository contains the first integrated desktop-editor foundation. It is
not yet a complete game engine or a drop-in Roblox Studio replacement. The
following status is explicit so that later phases can build on stable pieces.

## Phase 1 — desktop editor foundation (included)

- Qt 6 Widgets desktop application (`altoria-studio.exe`) with Explorer,
  Properties, Luau editor, Output panel, menus, toolbars and a central scene
  editing view.
- New/open/save/save-as local place workflows.
- Place files: `.ATPF`; XML documents: `.ATXM`; model documents: `.ATML`;
  legacy `.ATPM` read/write compatibility.
- DataModel document tree with core services, stable instance identifiers,
  parent-child relations and structural validation.
- Basic editing: create Part/Folder/Script/LocalScript, delete subtrees, edit
  name/position/size/anchored properties, rotate, scale, select and move Parts.
- Official Luau compiler/VM fetched by CMake for the Qt desktop build. The
  current editor runner executes scripts in a restricted VM with a read-only
  DataModel snapshot; it is not yet a full game simulation runtime.
- AltoriaPlay account sign-in, create game, browse/download public games,
  list/manage own games and drafts, save private ATPF drafts, publish games,
  browse/download catalog models, list/manage own models and publish ATML.
- Backend support for private game listing/draft storage, owned catalog listing,
  and the ATML model container.
- `BaseSettings.xml` is copied beside the desktop executable without replacing
  an existing user-edited file.

## Phase 2 — full scene/editor pipeline (not yet complete)

- Replace the current isometric QPainter scene preview with a real interactive
  3D viewport connected to the existing renderer abstraction.
- Add camera orbit/pan, transform gizmos, multi-selection, snapping, undo/redo,
  terrain tools, material editor, asset browser and import pipeline.
- Expand the DataModel API with mutable instance/property bindings, typed value
  objects, attributes, events and lifecycle semantics.

## Phase 3 — scripting and play-test runtime (not yet complete)

- Expand the Luau bridge from a read-only editor snapshot to controlled,
  mutable DataModel APIs and server/client execution contexts.
- Add Script lifecycle, event connections, scheduler, task APIs, output/source
  diagnostics, autocomplete and API documentation.
- Add Play/Stop simulation, deterministic test hooks and runtime isolation.

## Phase 4 — platform asset and project management (partially integrated)

- Existing API workflows are wired for listing/downloading/publishing games and
  models, and saving private game drafts.
- Add complete metadata editing, deletion/archive, version history, thumbnails,
  moderation state and resumable uploads when corresponding API endpoints and
  permissions exist.

## Build requirements

- Windows desktop build: Visual Studio 2022 x64, Qt 6 MSVC 2022 x64 with
  Widgets/Network, CMake 3.24+, Git and Internet access for the first dependency
  fetch (libcurl and Luau).
- Run `BUILD-WINDOWS.bat` from this `studio` directory. It uses the configured
  Visual Studio Community CMake executable and a short build directory under
  `%TEMP%`.
- Set `CMAKE_PREFIX_PATH` (or `ALTORIA_QT6_PREFIX`) to the Qt `msvc2022_64`
  kit directory. A MinGW Qt build cannot be linked with MSVC.

## Validation performed in this development environment

- C++ core configured and built with CMake/Ninja on Linux.
- CTest format/DataModel round-trip and invalid-hierarchy tests passed.
- Go `internal/formats` and `internal/config` tests passed.
- Qt 6 was not installed in this environment, so the Qt GUI target and Luau
  integration have not been compiled here. A real Windows/MSVC build remains
  required before release.
- `go test ./...` could not run because this checkout lacks `go.sum` entries
  for the server's MySQL, PostgreSQL, SQLite and bcrypt modules. The targeted
  format/config packages do pass.
