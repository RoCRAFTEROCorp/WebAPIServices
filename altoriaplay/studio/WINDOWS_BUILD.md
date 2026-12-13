# Building AltoriaPlay Studio on Windows

The desktop editor is a Qt 6 Widgets + Network + OpenGLWidgets application. Its viewport requests a desktop OpenGL 3.3 core context. The GUI target is
`altoria-studio.exe`; the separate `altoria-studio-cli.exe` contains diagnostic
and automation commands.

## Requirements

- Visual Studio 2022 (MSVC 2022 x64 toolchain).
- CMake 3.24 or newer. `BUILD-WINDOWS.bat` uses the Visual Studio-bundled CMake
  at the exact Community path configured in the project.
- Qt 6 MSVC 2022 x64 development kit, including **Widgets**, **Network**, **OpenGL** and **OpenGLWidgets**.
  The MinGW Qt kit is not compatible with MSVC builds.
- Internet access for the first configuration if CMake must fetch libcurl or
  the pinned official Luau source.

Install Qt using the Qt online installer, selecting a Qt 6 `msvc2022_64` kit.
Do not select a MinGW kit for this Visual Studio build.

## Configure the Qt kit

Set `CMAKE_PREFIX_PATH` to the Qt kit directory, not to the `lib/cmake/Qt6`
subdirectory. Example (replace the version if another one is installed):

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt\6.8.3\msvc2022_64'
$env:QTDIR = $env:CMAKE_PREFIX_PATH
```

Then run `BUILD-WINDOWS.bat` from `altoriaplay\studio` or double-click it.
The script configures into `%TEMP%\AltoriaPlayStudioBuild`, requires Qt 6,
fetches the pinned Luau 0.750 source for the GUI and builds Release.

## Manual commands

Run in PowerShell from this `studio` directory:

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt\6.8.3\msvc2022_64'
$cmake = 'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$build = "$env:TEMP\AltoriaPlayStudioBuild"
& $cmake -S . -B $build -G 'Visual Studio 17 2022' -A x64 `
  -DALTORIA_BUILD_GUI=ON -DALTORIA_REQUIRE_QT6=ON -DALTORIA_ENABLE_LUAU=ON
& $cmake --build $build --config Release --target altoria-studio --parallel
```

The executable is `%TEMP%\AltoriaPlayStudioBuild\Release\altoria-studio.exe`.
`BaseSettings.xml` is copied alongside it once; later builds preserve local edits.
If running on a machine without Qt installed, deploy its runtime dependencies by
running `windeployqt.exe --release path\to\altoria-studio.exe` from the Qt kit.

## Tests

```powershell
& $cmake --build $build --config Release --target altoria-studio-format-tests
& ctest --test-dir $build -C Release --output-on-failure
```

## Without Qt (CLI and tests only)

A developer can configure without the Qt kit by leaving
`ALTORIA_REQUIRE_QT6=OFF`. CMake then builds the CLI target named
`altoria-studio` and prints a warning that the desktop GUI is disabled. This is
not the full graphical application.
