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
- Git and Internet access on first configuration if CMake must fetch libcurl
  or the pinned official Luau 0.750 source.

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
