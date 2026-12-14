@echo off
setlocal EnableExtensions

REM Build the Qt 6 desktop AltoriaPlay Studio with Visual Studio 2022 x64.
REM Discover CMake from PATH (CMake.org installer or Visual Studio) and keep
REM the build tree out of %TEMP% to avoid MSBuild incremental-build warnings.
for %%I in ("%~dp0.") do set "SOURCE_DIR=%%~fI"
if defined ALTORIA_STUDIO_BUILD_DIR (
    set "BUILD_DIR=%ALTORIA_STUDIO_BUILD_DIR%"
) else (
    REM Use a fresh build tree because CMAKE_TOOLCHAIN_FILE must be selected
    REM on the first configure and cannot safely be added to an old cache.
    set "BUILD_DIR=%LOCALAPPDATA%\AltoriaPlayStudioBuild-vcpkg"
)

REM Discover vcpkg even when this .bat is started by double-clicking it.
if not defined VCPKG_ROOT if exist "C:\dev\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=C:\dev\vcpkg"
if not defined VCPKG_ROOT if exist "%USERPROFILE%\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=%USERPROFILE%\vcpkg"
if not defined VCPKG_ROOT (
    echo ERROR: vcpkg was not found.
    echo Install vcpkg or set VCPKG_ROOT to its root folder.
    echo Example: set VCPKG_ROOT=C:\dev\vcpkg
    exit /b 1
)
if not exist "%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" (
    echo ERROR: vcpkg toolchain file not found:
    echo "%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake"
    echo Check VCPKG_ROOT. It must point to the vcpkg root folder.
    exit /b 1
)
if not exist "%VCPKG_ROOT%\vcpkg.exe" (
    echo ERROR: vcpkg.exe was not found in "%VCPKG_ROOT%".
    echo Run bootstrap-vcpkg.bat inside the vcpkg folder.
    exit /b 1
)
set "CMAKE_EXE="
for /f "delims=" %%I in ('where cmake 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
if not defined CMAKE_EXE if exist "%ProgramFiles%\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles%\CMake\bin\cmake.exe"
if not defined CMAKE_EXE if exist "%ProgramFiles(x86)%\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles(x86)%\CMake\bin\cmake.exe"
if not defined CMAKE_EXE if exist "%ProgramFiles%\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles%\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not defined CMAKE_EXE if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not defined CMAKE_EXE (
    echo ERROR: CMake was not found. Install CMake 3.25 or newer and add it to PATH.
    exit /b 1
)
if not exist "%SOURCE_DIR%\CMakeLists.txt" (
    echo ERROR: CMakeLists.txt was not found in "%SOURCE_DIR%".
    echo Place this script in altoriaplay\studio.
    exit /b 1
)

echo.
echo Ensuring Jolt Physics is installed for x64-windows...
"%VCPKG_ROOT%\vcpkg.exe" install joltphysics:x64-windows
if errorlevel 1 (
    echo ERROR: vcpkg could not install joltphysics:x64-windows.
    echo Check your Internet connection and vcpkg installation.
    exit /b 1
)

if not defined CMAKE_PREFIX_PATH if defined ALTORIA_QT6_PREFIX set "CMAKE_PREFIX_PATH=%ALTORIA_QT6_PREFIX%"
if not defined CMAKE_PREFIX_PATH if defined QTDIR set "CMAKE_PREFIX_PATH=%QTDIR%"
if not defined QTDIR if defined CMAKE_PREFIX_PATH set "QTDIR=%CMAKE_PREFIX_PATH%"

if not defined VULKAN_SDK (
    echo WARNING: VULKAN_SDK is not set in this terminal.
    echo Install the LunarG Vulkan SDK, then close and reopen this terminal.
    echo The SDK installer normally sets VULKAN_SDK automatically.
    echo.
) else (
    if not exist "%VULKAN_SDK%\Include\vulkan\vulkan.h" (
        echo ERROR: Vulkan headers not found under "%VULKAN_SDK%\Include".
        exit /b 1
    )
    if not exist "%VULKAN_SDK%\Lib\vulkan-1.lib" (
        echo ERROR: Vulkan loader library not found under "%VULKAN_SDK%\Lib".
        exit /b 1
    )
)

if not defined CMAKE_PREFIX_PATH (
    echo NOTE: CMAKE_PREFIX_PATH is not set.
    echo Install the Qt 6 MSVC 2022 x64 kit and set CMAKE_PREFIX_PATH to its kit folder.
    echo Example: set CMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
    echo.
)

echo.
echo Configuring AltoriaPlay Studio GUI...
echo CMake:  "%CMAKE_EXE%"
echo Source: "%SOURCE_DIR%"
echo Build:  "%BUILD_DIR%"
echo Qt:     "%CMAKE_PREFIX_PATH%"
echo.

"%CMAKE_EXE%" -S "%SOURCE_DIR%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows -DALTORIA_BUILD_GUI=ON -DALTORIA_BUILD_PLAYER=ON -DALTORIA_REQUIRE_QT6=ON -DALTORIA_ENABLE_LUAU=ON -DALTORIA_FETCH_ENET=ON -DALTORIA_REQUIRE_ENET=ON -DALTORIA_REQUIRE_JOLT=ON -DALTORIA_USE_VULKAN=ON -DALTORIA_REQUIRE_VULKAN=ON -DLUAU_EXTERN_C=ON -DLUAU_BUILD_SHARED=OFF
if errorlevel 1 (
    echo.
    echo ERROR: CMake configuration failed.
    echo Ensure Qt 6 MSVC 2022 x64, the LunarG Vulkan SDK, and vcpkg are installed.
    echo Ensure VULKAN_SDK is visible in this terminal and Jolt was installed for x64-windows.
    echo An Internet connection is needed on first configure to fetch pinned libcurl, ENet and Luau sources.
    exit /b 1
)

echo.
echo Building Release...
"%CMAKE_EXE%" --build "%BUILD_DIR%" --config Release --target altoria-studio altoria-player altoria-studio-cli altoria-game-server --parallel
if errorlevel 1 (
    echo.
    echo ERROR: AltoriaPlay Studio or dedicated-server build failed.
    exit /b 1
)

if exist "%BUILD_DIR%\package" rmdir /s /q "%BUILD_DIR%\package"
"%CMAKE_EXE%" --install "%BUILD_DIR%" --config Release --prefix "%BUILD_DIR%\package"
if errorlevel 1 (
    echo.
    echo ERROR: Could not stage the release package.
    exit /b 1
)

if defined QTDIR if exist "%QTDIR%\bin\windeployqt.exe" (
    echo.
    echo Deploying Qt runtime libraries into the release package...
    "%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime "%BUILD_DIR%\package\altoria-studio.exe"
    if errorlevel 1 (
        echo WARNING: windeployqt reported a Studio deployment problem. Check the output above.
    )
    if exist "%BUILD_DIR%\package\altoria-player.exe" (
        "%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime "%BUILD_DIR%\package\altoria-player.exe"
        if errorlevel 1 echo WARNING: windeployqt reported a Player deployment problem.
    )
)

echo.
echo SUCCESS: AltoriaPlay Studio, Player, CLI and local dedicated server built with required Jolt.
echo Release package:
echo "%BUILD_DIR%\package"
echo.
echo Local server executable:
echo "%BUILD_DIR%\package\altoria-game-server.exe"
echo.
exit /b 0
