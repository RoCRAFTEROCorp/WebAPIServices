# Building AltoriaPlay Studio on Windows

The desktop editor is a Qt 6 Widgets + Network + OpenGLWidgets application.
The project can additionally compile its Vulkan renderer and ENet networking
transport when their development dependencies are available.

## Requirements

- Visual Studio 2022 (MSVC 2022 x64 toolchain).
- CMake 3.24 or newer, available on `PATH`.
- Qt 6 MSVC 2022 x64 development kit, including Widgets, Network, OpenGL and
  OpenGLWidgets.
- LunarG Vulkan SDK when building with the Vulkan backend.
- Git and Internet access on first configuration for the pinned libcurl,
  Luau 0.750 and (unless installed locally) ENet v1.3.18 sources.

Do not use a MinGW Qt kit for this Visual Studio build.

## Install Vulkan SDK

Install the LunarG Vulkan SDK from <https://vulkan.lunarg.com/sdk/home>.
The installer sets `VULKAN_SDK` to the versioned SDK directory. Close and reopen
PowerShell/Visual Studio after installation, then check:

```powershell
$env:VULKAN_SDK
Test-Path "$env:VULKAN_SDK/Include/vulkan/vulkan.h"
Test-Path "$env:VULKAN_SDK/Lib/vulkan-1.lib"
```

Both `Test-Path` commands should return `True`. If the SDK is installed in a
custom directory, set `VULKAN_SDK` to its versioned root folder before running
CMake. The project also has an explicit include/library lookup as a fallback.

## Install or fetch ENet

CMake first checks package-manager targets, pkg-config and common include/library
paths. If none are available, it fetches and builds the pinned upstream ENet
v1.3.18 source by default. This requires Internet access on the first configure.

For an offline or managed build, install ENet with vcpkg:

```powershell
vcpkg install enet:x64-windows
```

Then pass the vcpkg toolchain file to CMake and disable fetching:

```powershell
-DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
-DALTORIA_FETCH_ENET=OFF `
-DALTORIA_REQUIRE_ENET=ON
```

## Configure the Qt kit

Studio requires a Qt 6.4+ **MSVC 2022 x64** kit with the Widgets, Network,
OpenGL and OpenGLWidgets components. Having Qt Creator installed, or having a
MinGW kit installed, is not sufficient for the Visual Studio 2022 generator.

Set `CMAKE_PREFIX_PATH` to the Qt kit directory, not its `lib/cmake/Qt6`
subdirectory. Replace the sample version with the one installed:

```powershell
$env:ALTORIA_QT6_PREFIX = 'C:\Qt\6.8.3\msvc2022_64'
$env:CMAKE_PREFIX_PATH = $env:ALTORIA_QT6_PREFIX
$env:QTDIR = $env:ALTORIA_QT6_PREFIX
```

You can locate the Qt package config from PowerShell with:

```powershell
Get-ChildItem C:\Qt -Filter Qt6Config.cmake -Recurse -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName
```

A valid path should look like
`C:\Qt\6.8.3\msvc2022_64\lib\cmake\Qt6\Qt6Config.cmake`.
The updated `BUILD-WINDOWS.bat` can auto-detect a complete kit in the standard
`C:\Qt\6.x.x\msvc2022_64` layout; otherwise set `ALTORIA_QT6_PREFIX`.

## Build (strict: Qt + Vulkan + ENet)

Run `BUILD-WINDOWS.bat` from this directory. The script configures into
`%LOCALAPPDATA%\AltoriaPlayStudioBuild`, requires Qt 6, Vulkan and ENet,
fetches ENet when it is not installed locally, then builds Release. Set
`ALTORIA_STUDIO_BUILD_DIR` before running the script to override the build
directory.

The script also needs Internet access on first configure to fetch pinned
libcurl/Luau sources and, by default, ENet if it is not installed.

## Manual commands

Run in PowerShell from this `studio` directory:

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt\6.8.3\msvc2022_64'
$build = "$env:LOCALAPPDATA\AltoriaPlayStudioBuild"
cmake -S . -B $build -G 'Visual Studio 17 2022' -A x64 `
  -DALTORIA_BUILD_GUI=ON -DALTORIA_REQUIRE_QT6=ON `
  -DALTORIA_ENABLE_LUAU=ON -DLUAU_EXTERN_C=ON -DLUAU_BUILD_SHARED=OFF `
  -DALTORIA_USE_VULKAN=ON -DALTORIA_REQUIRE_VULKAN=ON `
  -DALTORIA_FETCH_ENET=ON -DALTORIA_REQUIRE_ENET=ON
cmake --build $build --config Release --target altoria-studio altoria-player altoria-game-server --parallel
```

If Vulkan still cannot be found, remove the build directory (or use a fresh one)
and verify that `VULKAN_SDK` points to the versioned SDK root. CMake caches
library/include paths between configure runs.

## Tests

```powershell
$build = "$env:LOCALAPPDATA\AltoriaPlayStudioBuild"
ctest --test-dir $build -C Release --output-on-failure
```

## Without Qt (CLI and tests only)

A developer can configure without the Qt kit by leaving `ALTORIA_REQUIRE_QT6=OFF`.
CMake then builds the CLI target and prints a warning that the desktop GUI is
disabled. This is not the full graphical application.
