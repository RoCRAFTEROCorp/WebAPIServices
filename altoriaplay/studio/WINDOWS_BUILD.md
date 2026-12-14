# Building AltoriaPlay Studio on Windows

The desktop editor is a Qt 6 Widgets + Network + OpenGLWidgets application. Its
viewport requests a desktop OpenGL 3.3 core context. The GUI target is
`altoria-studio.exe`; the separate `altoria-studio-cli.exe` contains diagnostic
and automation commands.

## Requirements

- Visual Studio 2022 (MSVC 2022 x64 toolchain).
- CMake 3.24 or newer, available on `PATH` (the build script also checks common
  CMake installation paths).
- Qt 6 MSVC 2022 x64 development kit, including **Widgets**, **Network**,
  **OpenGL** and **OpenGLWidgets**. The MinGW Qt kit is not compatible with
  MSVC builds.
- Git and Internet access on first configuration to fetch the pinned libcurl,
  official Luau 0.750 source, and (by default) Jolt Physics v5.7.0.

Install Qt using the Qt online installer, selecting a Qt 6 `msvc2022_64` kit.
Do not select a MinGW kit for this Visual Studio build.

## Configure the Qt kit

Set `CMAKE_PREFIX_PATH` to the Qt kit directory, not to the `lib/cmake/Qt6`
subdirectory. Example (replace the version if another one is installed):

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt.12.1\msvc2022_64'
$env:QTDIR = $env:CMAKE_PREFIX_PATH
```

Then run `BUILD-WINDOWS.bat` from `altoriaplay\studio` or double-click it.
The script configures into `%LOCALAPPDATA%\AltoriaPlayStudioBuild` (outside
`%TEMP%`, avoiding MSBuild's temporary-directory incremental-build warning),
requires Qt 6, fetches the pinned Luau 0.750 source for the GUI and builds
Release. Set `ALTORIA_STUDIO_BUILD_DIR` before running the script to override
the build directory.

The Luau C API is built with `LUAU_EXTERN_C=ON` and static libraries. This is
required because `luau_runtime.cpp` includes Luau's C API headers using C
linkage. The setting is forced by the top-level CMake configuration to avoid
stale or default-off cache values.

## Manual commands

Run in PowerShell from this `studio` directory:

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt.12.1\msvc2022_64'
$build = "$env:LOCALAPPDATA\AltoriaPlayStudioBuild"
cmake -S . -B $build -G 'Visual Studio 17 2022' -A x64 `
  -DALTORIA_BUILD_GUI=ON -DALTORIA_REQUIRE_QT6=ON -DALTORIA_ENABLE_LUAU=ON `
  -DALTORIA_ENABLE_JOLT=ON -DALTORIA_FETCH_JOLT=ON `
  -DLUAU_EXTERN_C=ON -DLUAU_BUILD_SHARED=OFF
cmake --build $build --config Release --target altoria-studio --parallel
```

The executable is `%LOCALAPPDATA%\AltoriaPlayStudioBuild\Releaseltoria-studio.exe`.
`BaseSettings.xml` is copied alongside it once; later builds preserve local edits.
The batch file runs `windeployqt --release --compiler-runtime` when `QTDIR` is
set and `windeployqt.exe` exists, copying Qt runtime dependencies next to the
application.

## Tests

```powershell
$build = "$env:LOCALAPPDATA\AltoriaPlayStudioBuild"
cmake --build $build --config Release --target altoria-studio-format-tests --parallel
cmake --build $build --config Release --target altoria-studio-engine-tests --parallel
ctest --test-dir $build -C Release --output-on-failure
```

## Without Qt (CLI and tests only)

A developer can configure without the Qt kit by leaving
`ALTORIA_REQUIRE_QT6=OFF`. CMake then builds the CLI target named
`altoria-studio` and prints a warning that the desktop GUI is disabled. This is
not the full graphical application.

## Jolt Physics

The Studio build includes the Jolt adapter in `src/physics/jolt-backend.cpp`.
CMake first checks for an installed `Jolt` package; if it is not present and
`ALTORIA_FETCH_JOLT=ON`, it fetches the official `v5.7.0` release from
`jrouwe/JoltPhysics` using its `Build` CMake subdirectory. Jolt is linked as a
static library and selected automatically by `create_physics_world()`.

The standard `BUILD-WINDOWS.bat` enables both `ALTORIA_ENABLE_JOLT` and
`ALTORIA_FETCH_JOLT`. The first configure therefore needs Git and network
access. The dependency is stored in the CMake FetchContent cache and is not
downloaded again on every incremental build.

To build without Jolt, run from `cmd.exe`:

```bat
set ALTORIA_ENABLE_JOLT=OFF
BUILD-WINDOWS.bat
```

To use an already installed Jolt package without downloading it, set
`ALTORIA_ENABLE_JOLT=ON` and `ALTORIA_FETCH_JOLT=OFF`, and pass the package
location through `Jolt_DIR` or `CMAKE_PREFIX_PATH`.

The `altoria-studio-engine-smoke` test checks that `backend_name()` is `Jolt`
when `ALTORIA_HAS_JOLT` is compiled in. This catches builds that accidentally
fall back to the built-in physics implementation.


### MSVC runtime consistency (Jolt)

The top-level CMake configuration sets `CMP0091` to `NEW` and selects
`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL` before
`project()`. This keeps Studio and its dependencies on `/MD` (`/MDd` in Debug).
For the fetched Jolt build, `USE_STATIC_MSVC_RUNTIME_LIBRARY=OFF` is forced;
otherwise Jolt's upstream default is `/MT`, which produces `LNK2038` runtime
mismatch errors when linking `altoria-studio.exe`.

If an older build tree has already compiled Jolt with `/MT`, delete its generated
Jolt build directory once and rebuild:

```bat
rmdir /s /q "%LOCALAPPDATA%\AltoriaPlayStudioBuild\_deps\altoria_jolt-build"
BUILD-WINDOWS.bat
```
