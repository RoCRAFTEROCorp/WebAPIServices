@echo off
setlocal EnableExtensions

REM Build the Qt 6 desktop AltoriaPlay Studio with Visual Studio 2022 x64.
REM This script intentionally uses the exact Visual Studio-bundled CMake path
REM requested for this project, for both configure and build operations.
for %%I in ("%~dp0.") do set "SOURCE_DIR=%%~fI"
REM Use standalone CMake first. Qt 6.8+ requires CMake 3.25 or newer;
REM the CMake bundled with some VS 2022 installations may still be 3.24.
set "BUILD_DIR=%LOCALAPPDATA%\APStudioBuild"
if not defined LOCALAPPDATA set "BUILD_DIR=%USERPROFILE%\APStudioBuild"
set "CMAKE_EXE=C:\Program Files\CMake\bin\cmake.exe"
if not exist "%CMAKE_EXE%" set "CMAKE_EXE="
if not defined CMAKE_EXE (
    for /f "delims=" %%I in ('where cmake 2^>nul') do if not defined CMAKE_EXE set "CMAKE_EXE=%%I"
)
if not defined CMAKE_EXE (
    set "CMAKE_EXE=C:\Program Files\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    if not exist "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" set "CMAKE_EXE=C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
)

if not exist "%CMAKE_EXE%" (
    echo ERROR: CMake was not found. Install CMake 3.25 or newer and add it to PATH.
    exit /b 1
)
for /f "tokens=3" %%V in ('"%CMAKE_EXE%" --version 2^>nul ^| findstr /b /c:"cmake version"') do set "CMAKE_VERSION=%%V"
if not defined CMAKE_VERSION (
    echo ERROR: Could not read the CMake version from "%CMAKE_EXE%".
    exit /b 1
)
for /f "tokens=1,2 delims=." %%A in ("%CMAKE_VERSION%") do (
    set "CMAKE_MAJOR=%%A"
    set "CMAKE_MINOR=%%B"
)
if %CMAKE_MAJOR% LSS 3 (
    echo ERROR: CMake %CMAKE_VERSION% is too old. Qt requires CMake 3.25 or newer.
    exit /b 1
)
if %CMAKE_MAJOR% EQU 3 if %CMAKE_MINOR% LSS 25 (
    echo ERROR: CMake %CMAKE_VERSION% is too old. Qt requires CMake 3.25 or newer.
    exit /b 1
)
if not exist "%SOURCE_DIR%\CMakeLists.txt" (
    echo ERROR: CMakeLists.txt was not found in "%SOURCE_DIR%".
    echo Place this script in altoriaplay\studio.
    exit /b 1
)

if not defined CMAKE_PREFIX_PATH if defined ALTORIA_QT6_PREFIX set "CMAKE_PREFIX_PATH=%ALTORIA_QT6_PREFIX%"
if not defined CMAKE_PREFIX_PATH if defined QTDIR set "CMAKE_PREFIX_PATH=%QTDIR%"
if not defined QTDIR if defined CMAKE_PREFIX_PATH set "QTDIR=%CMAKE_PREFIX_PATH%"

if not defined CMAKE_PREFIX_PATH (
    echo NOTE: CMAKE_PREFIX_PATH is not set.
    echo Install the Qt 6 MSVC 2022 x64 kit and set CMAKE_PREFIX_PATH to its kit folder.
    echo Example: set CMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
    echo.
)

echo.
echo Configuring AltoriaPlay Studio GUI...
echo CMake:  "%CMAKE_EXE%" (version %CMAKE_VERSION%)
echo Source: "%SOURCE_DIR%"
echo Build:  "%BUILD_DIR%"
echo Qt:     "%CMAKE_PREFIX_PATH%"
echo.

"%CMAKE_EXE%" -S "%SOURCE_DIR%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DALTORIA_BUILD_GUI=ON -DALTORIA_REQUIRE_QT6=ON -DALTORIA_ENABLE_LUAU=ON
if errorlevel 1 (
    echo.
    echo ERROR: CMake configuration failed.
    echo Ensure Qt 6 MSVC 2022 x64 is installed and CMAKE_PREFIX_PATH points to that kit.
    echo An Internet connection is also needed on first configure to fetch pinned libcurl/Luau sources.
    exit /b 1
)

echo.
echo Building Release...
"%CMAKE_EXE%" --build "%BUILD_DIR%" --config Release --target altoria-studio --parallel
if errorlevel 1 (
    echo.
    echo ERROR: AltoriaPlay Studio build failed.
    exit /b 1
)

if defined QTDIR if exist "%QTDIR%\bin\windeployqt.exe" (
    echo.
    echo Deploying Qt runtime libraries...
    "%QTDIR%\bin\windeployqt.exe" --release "%BUILD_DIR%\Release\altoria-studio.exe"
)

echo.
echo SUCCESS: AltoriaPlay Studio desktop build completed.
echo Executable and BaseSettings.xml:
echo "%BUILD_DIR%\Release"
echo.
exit /b 0
