@echo off
setlocal EnableExtensions

REM Build the Qt 6 desktop AltoriaPlay Studio with Visual Studio 2022 x64.
REM Discover CMake from PATH (CMake.org installer or Visual Studio) and keep
REM the build tree out of %TEMP% to avoid MSBuild incremental-build warnings.
for %%I in ("%~dp0.") do set "SOURCE_DIR=%%~fI"
if defined ALTORIA_STUDIO_BUILD_DIR (
    set "BUILD_DIR=%ALTORIA_STUDIO_BUILD_DIR%"
) else (
    set "BUILD_DIR=%LOCALAPPDATA%\AltoriaPlayStudioBuild"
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
echo CMake:  "%CMAKE_EXE%"
echo Source: "%SOURCE_DIR%"
echo Build:  "%BUILD_DIR%"
echo Qt:     "%CMAKE_PREFIX_PATH%"
echo.

"%CMAKE_EXE%" -S "%SOURCE_DIR%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DALTORIA_BUILD_GUI=ON -DALTORIA_REQUIRE_QT6=ON -DALTORIA_ENABLE_LUAU=ON -DLUAU_EXTERN_C=ON -DLUAU_BUILD_SHARED=OFF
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
    "%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime "%BUILD_DIR%\Release\altoria-studio.exe"
)

echo.
echo SUCCESS: AltoriaPlay Studio desktop build completed.
echo Executable and BaseSettings.xml:
echo "%BUILD_DIR%\Release"
echo.
exit /b 0
