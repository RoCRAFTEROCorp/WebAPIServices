# Qt 6 discovery fix

The Windows build script previously relied on `CMAKE_PREFIX_PATH`, `ALTORIA_QT6_PREFIX`, or `QTDIR` being set manually. It now searches the standard Qt Online Installer layout under `C:\Qt\6.*\msvc2022_64` and accepts a kit only when the Qt6 package config and all required component config files exist.

Before configuring CMake, the script validates `Qt6Config.cmake`, `Qt6WidgetsConfig.cmake`, `Qt6NetworkConfig.cmake`, `Qt6OpenGLConfig.cmake`, and `Qt6OpenGLWidgetsConfig.cmake`, sets `QTDIR`, and passes both `CMAKE_PREFIX_PATH` and `Qt6_DIR` explicitly.

If Qt is installed elsewhere, set `ALTORIA_QT6_PREFIX` to the kit root (for example `D:\Qt\6.8.3\msvc2022_64`) before launching the batch file. The kit must match Visual Studio 2022 x64; MinGW kits are not compatible with this generator.

This source-level fix was inspected for consistency. A real Windows/MSVC/Qt build cannot be claimed from this environment.


## Windows build diagnostics update

The Windows build script now validates the exact Qt kit, Vulkan SDK and vcpkg
paths before invoking CMake. It checks all required Qt CMake component configs,
resolves Vulkan headers and loader library, passes explicit Vulkan paths to
CMake, and prints the full configure output. A failed configure writes
`cmake-configure.log` in the build directory so the first real CMake error is
visible. The former generic final message should no longer mask the cause.

Qt auto-detection searches `C:\Qt`, `D:\Qt`, and `E:\Qt` for a
`6.*\msvc2022_64` kit. For a custom location, set `ALTORIA_QT6_PREFIX` to
the kit root before launching the batch file. Vulkan auto-detection accepts
`VULKAN_SDK`, `VK_SDK_PATH`, and standard `C:\VulkanSDK` / `D:\VulkanSDK`
versioned directories.
