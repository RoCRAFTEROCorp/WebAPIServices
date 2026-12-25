@echo off
setlocal EnableExtensions EnableDelayedExpansion

REM AltoriaPlay Windows Release build (Visual Studio 2022 x64).
for %%I in ("%~dp0.") do set "SOURCE_DIR=%%~fI"
if defined ALTORIA_STUDIO_BUILD_DIR (
    set "BUILD_DIR=%ALTORIA_STUDIO_BUILD_DIR%"
) else (
    set "BUILD_DIR=%LOCALAPPDATA%\AltoriaPlayStudioBuild-vcpkg"
)

REM --- vcpkg ---
if defined VCPKG_ROOT if not exist "%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT="
if not defined VCPKG_ROOT if exist "C:\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=C:\vcpkg"
if not defined VCPKG_ROOT if exist "C:\dev\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=C:\dev\vcpkg"
if not defined VCPKG_ROOT if exist "%USERPROFILE%\vcpkg\scripts\buildsystems\vcpkg.cmake" set "VCPKG_ROOT=%USERPROFILE%\vcpkg"
if not defined VCPKG_ROOT (
    echo ERROR: vcpkg toolchain file not found. Expected C:\vcpkg or VCPKG_ROOT.
    exit /b 1
)
if not exist "%VCPKG_ROOT%\vcpkg.exe" (
    echo ERROR: vcpkg.exe missing from "%VCPKG_ROOT%". Run bootstrap-vcpkg.bat.
    exit /b 1
)

REM --- CMake ---
set "CMAKE_EXE="
for /f "delims=" %%I in ('where cmake 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
if not defined CMAKE_EXE if exist "%ProgramFiles%\CMake\bin\cmake.exe" set "CMAKE_EXE=%ProgramFiles%\CMake\bin\cmake.exe"
if not defined CMAKE_EXE (
    echo ERROR: CMake was not found on PATH.
    exit /b 1
)
if not exist "%SOURCE_DIR%\CMakeLists.txt" (
    echo ERROR: CMakeLists.txt not found. Run this script from the extracted altoriaplay\studio project.
    exit /b 1
)

REM --- Qt 6 MSVC 2022 x64 ---
set "QT_KIT_ROOT="
if defined ALTORIA_QT6_PREFIX set "QT_KIT_ROOT=%ALTORIA_QT6_PREFIX%"
if not defined QT_KIT_ROOT if defined CMAKE_PREFIX_PATH set "QT_KIT_ROOT=%CMAKE_PREFIX_PATH%"
if not defined QT_KIT_ROOT if defined QTDIR set "QT_KIT_ROOT=%QTDIR%"
REM Qt6_DIR is normally ...\lib\cmake\Qt6; normalize it to the kit root.
if not defined QT_KIT_ROOT if defined Qt6_DIR (
    for %%I in ("%Qt6_DIR%\..\..\..") do set "QT_KIT_ROOT=%%~fI"
)
REM Search standard Qt Installer locations on C:, D:, and E:.
if not defined QT_KIT_ROOT (
    for %%R in (C:\Qt D:\Qt E:\Qt) do (
        for /d %%V in ("%%~R\6.*") do (
            if exist "%%~fV\msvc2022_64\lib\cmake\Qt6\Qt6Config.cmake" (
                set "QT_KIT_ROOT=%%~fV\msvc2022_64"
            )
        )
    )
)
if not defined QT_KIT_ROOT (
    echo ERROR: Could not locate Qt 6 MSVC 2022 x64.
    echo Qt may be installed, but this script needs the kit root, e.g. C:\Qt\6.8.3\msvc2022_64.
    echo Set ALTORIA_QT6_PREFIX to that exact folder before running this .bat.
    exit /b 1
)
if not exist "%QT_KIT_ROOT%\lib\cmake\Qt6\Qt6Config.cmake" (
    echo ERROR: Qt6Config.cmake not found under "%QT_KIT_ROOT%".
    echo This is not a Qt kit root. Expected ...\msvc2022_64.
    exit /b 1
)
for %%M in (Qt6Widgets Qt6Network Qt6OpenGL Qt6OpenGLWidgets) do (
    if not exist "%QT_KIT_ROOT%\lib\cmake\%%M\%%MConfig.cmake" (
        echo ERROR: Qt component %%M is missing from "%QT_KIT_ROOT%".
        echo Add this component for the MSVC 2022 x64 kit using Qt Maintenance Tool.
        exit /b 1
    )
)
set "QTDIR=%QT_KIT_ROOT%"
set "CMAKE_PREFIX_PATH=%QT_KIT_ROOT%"

REM --- LunarG Vulkan SDK ---
if not defined VULKAN_SDK if defined VK_SDK_PATH set "VULKAN_SDK=%VK_SDK_PATH%"
if not defined VULKAN_SDK (
    for %%R in (C:\VulkanSDK D:\VulkanSDK) do (
        for /d %%V in ("%%~R\*") do (
            if exist "%%~fV\Include\vulkan\vulkan.h" if exist "%%~fV\Lib\vulkan-1.lib" set "VULKAN_SDK=%%~fV"
        )
    )
)
if not defined VULKAN_SDK (
    echo ERROR: LunarG Vulkan SDK is not visible to this .bat.
    echo The SDK may be installed, but VULKAN_SDK is not set and no default SDK folder was found.
    echo Reopen the terminal after installation or set VULKAN_SDK to the versioned SDK folder.
    exit /b 1
)
if not exist "%VULKAN_SDK%\Include\vulkan\vulkan.h" (
    echo ERROR: Vulkan header missing: "%VULKAN_SDK%\Include\vulkan\vulkan.h"
    exit /b 1
)
if not exist "%VULKAN_SDK%\Lib\vulkan-1.lib" (
    echo ERROR: Vulkan loader library missing: "%VULKAN_SDK%\Lib\vulkan-1.lib"
    exit /b 1
)

REM --- Jolt through vcpkg ---
echo.
echo Ensuring Jolt Physics is installed...
"%VCPKG_ROOT%\vcpkg.exe" install joltphysics:x64-windows
if errorlevel 1 (
    echo ERROR: vcpkg could not install Jolt. Check vcpkg output above.
    exit /b 1
)

if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%" >nul 2>nul

echo.
echo Detected build dependencies:
echo   vcpkg:  "%VCPKG_ROOT%"
echo   Qt 6:   "%QT_KIT_ROOT%"
echo   Vulkan: "%VULKAN_SDK%"
echo   CMake:  "%CMAKE_EXE%"
echo   Build:  "%BUILD_DIR%"
echo.

echo Configuring AltoriaPlay...
"%CMAKE_EXE%" -S "%SOURCE_DIR%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" -DCMAKE_PREFIX_PATH="%QT_KIT_ROOT%" -DQt6_DIR="%QT_KIT_ROOT%\lib\cmake\Qt6" -DVCPKG_TARGET_TRIPLET=x64-windows -DVulkan_INCLUDE_DIR="%VULKAN_SDK%\Include" -DVulkan_LIBRARY="%VULKAN_SDK%\Lib\vulkan-1.lib" -DALTORIA_BUILD_GUI=ON -DALTORIA_BUILD_PLAYER=ON -DALTORIA_REQUIRE_QT6=ON -DALTORIA_ENABLE_LUAU=ON -DALTORIA_FETCH_ENET=ON -DALTORIA_REQUIRE_ENET=ON -DALTORIA_REQUIRE_JOLT=ON -DALTORIA_USE_VULKAN=ON -DALTORIA_REQUIRE_VULKAN=ON -DLUAU_EXTERN_C=ON -DLUAU_BUILD_SHARED=OFF > "%BUILD_DIR%\cmake-configure.log" 2>&1
set "CMAKE_RESULT=!ERRORLEVEL!"
type "%BUILD_DIR%\cmake-configure.log"
if not "!CMAKE_RESULT!"=="0" (
    echo.
    echo ERROR: CMake configuration failed. The exact diagnostic is shown above.
    echo Full log: "%BUILD_DIR%\cmake-configure.log"
    exit /b !CMAKE_RESULT!
)

echo.
echo Building Studio, Player, CLI and Dedicated Server...
"%CMAKE_EXE%" --build "%BUILD_DIR%" --config Release --target altoria-studio altoria-player altoria-studio-cli altoria-game-server --parallel
if errorlevel 1 (
    echo ERROR: Compilation failed. Review the compiler error above.
    exit /b 1
)

if exist "%BUILD_DIR%\package" rmdir /s /q "%BUILD_DIR%\package"
"%CMAKE_EXE%" --install "%BUILD_DIR%" --config Release --prefix "%BUILD_DIR%\package"
if errorlevel 1 (
    echo ERROR: Could not stage the release package.
    exit /b 1
)

if exist "%QTDIR%\bin\windeployqt.exe" (
    echo Deploying Qt runtime libraries...
    "%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime "%BUILD_DIR%\package\altoria-studio.exe"
    if errorlevel 1 echo WARNING: windeployqt reported a Studio deployment problem.
    if exist "%BUILD_DIR%\package\altoria-player.exe" (
        "%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime "%BUILD_DIR%\package\altoria-player.exe"
        if errorlevel 1 echo WARNING: windeployqt reported a Player deployment problem.
    )
)

echo.
echo SUCCESS: AltoriaPlay Studio, Player, CLI and Dedicated Server compiled.
echo Release package: "%BUILD_DIR%\package"
exit /b 0
