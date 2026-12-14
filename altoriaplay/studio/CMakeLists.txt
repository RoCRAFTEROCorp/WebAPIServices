cmake_minimum_required(VERSION 3.24)

# Keep every MSVC target (Studio, Qt-facing code, and FetchContent dependencies)
# on the dynamic Visual C++ runtime. Qt's MSVC kits and the rest of this build
# use /MD (/MDd for Debug); setting this before project() is required by CMP0091.
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY
    "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    CACHE STRING "MSVC runtime used by all Altoria Studio targets" FORCE)

project(AltoriaStudio VERSION 2.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ALTORIA_BUILD_GUI "Build the Qt 6 desktop Studio" ON)
option(ALTORIA_REQUIRE_QT6 "Fail configuration if Qt 6 is unavailable" OFF)
option(ALTORIA_ENABLE_LUAU "Fetch and embed the official Luau VM in the GUI Studio" ON)
option(ALTORIA_USE_VULKAN "Build optional Vulkan backend" ON)
option(ALTORIA_USE_OPENGL "Build optional OpenGL backend" ON)
option(ALTORIA_BUILD_TESTS "Build Studio format and DataModel tests" ON)

# Visual Studio/MSBuild creates extra nested projects under the binary tree.
# Keep Windows build trees short to avoid the classic MAX_PATH failure.
if(WIN32 AND CMAKE_GENERATOR MATCHES "^Visual Studio")
    string(LENGTH "${CMAKE_BINARY_DIR}" ALTORIA_STUDIO_BINARY_DIR_LENGTH)
    if(ALTORIA_STUDIO_BINARY_DIR_LENGTH GREATER 80)
        message(FATAL_ERROR
            "Altoria Studio: the Windows build directory is too long "
            "(${ALTORIA_STUDIO_BINARY_DIR_LENGTH} characters):\n  ${CMAKE_BINARY_DIR}\n\n"
            "Use BUILD-WINDOWS.bat or a short build directory such as C:/b/AltoriaStudio.")
    endif()
endif()

find_package(Threads REQUIRED)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND AND NOT WIN32)
    pkg_check_modules(LIBCURL QUIET IMPORTED_TARGET libcurl)
endif()

# Prefer a system curl development package. Windows systems often have curl.exe
# but no headers/import library, so fetch a pinned static libcurl using Schannel.
set(ALTORIA_CURL_TARGET "")
if(TARGET PkgConfig::LIBCURL)
    set(ALTORIA_CURL_TARGET PkgConfig::LIBCURL)
else()
    find_package(CURL QUIET)
    if(CURL_FOUND AND TARGET CURL::libcurl)
        set(ALTORIA_CURL_TARGET CURL::libcurl)
    elseif(WIN32)
        include(FetchContent)
        message(STATUS "Altoria: system libcurl development files not found; fetching libcurl 8.24.0")
        set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
        set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
        set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
        set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
        set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
        set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
        set(CURL_USE_GNUTLS OFF CACHE BOOL "" FORCE)
        set(CURL_USE_MBEDTLS OFF CACHE BOOL "" FORCE)
        set(CURL_USE_WOLFSSL OFF CACHE BOOL "" FORCE)
        set(CURL_USE_RUSTLS OFF CACHE BOOL "" FORCE)
        set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
        set(CURL_USE_LIBSSH OFF CACHE BOOL "" FORCE)
        set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
        set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
        set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
        set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
        set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
        set(USE_NGHTTP3 OFF CACHE BOOL "" FORCE)
        set(USE_NGTCP2 OFF CACHE BOOL "" FORCE)
        set(ENABLE_ARES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(altoria_curl
            URL https://curl.se/download/curl-8.24.0.tar.xz
            URL_HASH SHA256=fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(altoria_curl)
        if(TARGET CURL::libcurl)
            set(ALTORIA_CURL_TARGET CURL::libcurl)
        elseif(TARGET libcurl)
            set(ALTORIA_CURL_TARGET libcurl)
        else()
            message(FATAL_ERROR "Altoria: libcurl was downloaded, but no CMake library target was created.")
        endif()
    else()
        find_package(CURL REQUIRED)
        set(ALTORIA_CURL_TARGET CURL::libcurl)
    endif()
endif()

# Platform-independent Studio engine. The GUI and command-line utilities share
# the same formats, DataModel, auth, publisher and network implementations.
add_library(altoria_studio_core STATIC
    src/config/settings.cpp
    src/core/datamodel/datamodel.cpp
    src/tools/editor.cpp
    src/formats/atpf.cpp
    src/publish/publisher.cpp
    src/physics/physics.cpp
    src/network/network.cpp
    src/network/asset_client.cpp
    src/network/auth.cpp
    src/engine/editor_features.cpp
    src/engine/mesh.cpp
    src/engine/gltf.cpp
    src/engine/character.cpp
    src/platform/project_branches.cpp
    src/platform/asset_versions.cpp
    src/platform/project_recovery.cpp
    src/server/dedicated_server.cpp)
target_include_directories(altoria_studio_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(altoria_studio_core PUBLIC ${ALTORIA_CURL_TARGET} Threads::Threads)

if(WIN32)
    target_compile_definitions(altoria_studio_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(altoria_studio_core PUBLIC ws2_32 Advapi32)
elseif(APPLE)
    target_link_libraries(altoria_studio_core PUBLIC "-framework Security")
endif()

# Optional rendering backends. The Qt 6 editor viewport is available without
# Vulkan/OpenGL SDKs, so these remain optional acceleration paths.
if(ALTORIA_USE_VULKAN)
    find_package(Vulkan QUIET)
    if(Vulkan_FOUND)
        target_sources(altoria_studio_core PRIVATE src/render/vulkan_backend.cpp)
        target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_VULKAN=1)
        target_link_libraries(altoria_studio_core PUBLIC Vulkan::Vulkan)
    endif()
endif()

if(ALTORIA_USE_OPENGL)
    find_package(OpenGL QUIET)
    find_package(glfw3 QUIET)
    if(OpenGL_FOUND)
        target_sources(altoria_studio_core PRIVATE src/render/opengl_backend.cpp)
        target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_OPENGL=1)
        target_link_libraries(altoria_studio_core PUBLIC OpenGL::GL)
        if(TARGET glfw)
            target_link_libraries(altoria_studio_core PUBLIC glfw)
        elseif(TARGET glfw3::glfw)
            target_link_libraries(altoria_studio_core PUBLIC glfw3::glfw)
        endif()
    endif()
endif()

# Jolt Physics integration.
# Prefer a system/package-manager install, but fetch a pinned official release
# when requested. This keeps local builds reproducible and avoids silently
# selecting the simple built-in backend on the standard Windows build path.
option(ALTORIA_ENABLE_JOLT "Enable the Jolt Physics backend when available" ON)
option(ALTORIA_FETCH_JOLT "Fetch Jolt Physics automatically when no package is installed" ON)
set(ALTORIA_JOLT_VERSION "v5.7.0" CACHE STRING "Pinned Jolt Physics release used by FetchContent")

if(ALTORIA_ENABLE_JOLT)
    find_package(Jolt CONFIG QUIET)

    if(NOT TARGET Jolt::Jolt AND NOT TARGET Jolt AND ALTORIA_FETCH_JOLT)
        include(FetchContent)

        # Altoria uses the static Jolt library. It does not need Jolt's optional
        # object-stream serialization or GPU compute backends.
        set(JPH_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
        # Jolt defaults to /MT on MSVC. Altoria/Qt are built with /MD, so
        # force Jolt to inherit the same dynamic runtime to avoid LNK2038.
        set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL
            "Use the static MSVC runtime library for Jolt" FORCE)
        set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
        set(USE_DX12 OFF CACHE BOOL "" FORCE)
        set(USE_VK OFF CACHE BOOL "" FORCE)
        set(USE_MTL OFF CACHE BOOL "" FORCE)
        set(USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)

        message(STATUS "Altoria: fetching Jolt Physics ${ALTORIA_JOLT_VERSION}")
        FetchContent_Declare(altoria_jolt
            GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
            GIT_TAG ${ALTORIA_JOLT_VERSION}
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR Build)
        FetchContent_MakeAvailable(altoria_jolt)
    endif()

    if(TARGET Jolt::Jolt)
        set(ALTORIA_JOLT_TARGET Jolt::Jolt)
    elseif(TARGET Jolt)
        set(ALTORIA_JOLT_TARGET Jolt)
    endif()

    if(ALTORIA_JOLT_TARGET)
        # Make the runtime contract explicit on the fetched Jolt target as well.
        # This is harmless for non-MSVC generators and prevents accidental
        # /MT vs /MD mismatches in Visual Studio builds.
        if(MSVC)
            if(TARGET Jolt)
                set_property(TARGET Jolt PROPERTY MSVC_RUNTIME_LIBRARY
                    "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
            endif()
            message(STATUS "Altoria: MSVC runtime unified on /MD (/MDd for Debug), including fetched Jolt")
        endif()
        target_sources(altoria_studio_core PRIVATE src/physics/jolt-backend.cpp)
        target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_JOLT=1)
        target_link_libraries(altoria_studio_core PUBLIC ${ALTORIA_JOLT_TARGET})
        message(STATUS "Altoria: Jolt Physics backend enabled (${ALTORIA_JOLT_TARGET})")
    else()
        message(WARNING
            "Altoria: Jolt Physics is enabled but no Jolt package/target was found. "
            "Set ALTORIA_FETCH_JOLT=ON or provide Jolt_DIR; using built-in physics.")
    endif()
else()
    message(STATUS "Altoria: Jolt Physics disabled; using built-in physics")
endif()

if(PkgConfig_FOUND)
    pkg_check_modules(ENET QUIET enet)
endif()
if(ENET_FOUND)
    target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_ENET=1)
    target_include_directories(altoria_studio_core PRIVATE ${ENET_INCLUDE_DIRS})
    target_link_libraries(altoria_studio_core PUBLIC ${ENET_LIBRARIES})
else()
    message(STATUS "Altoria: ENet not found; built-in TCP networking remains available")
endif()

# GUI target. Qt 6 is deliberately detected before enabling the desktop app;
# the Windows build script sets ALTORIA_REQUIRE_QT6=ON to avoid silently
# producing a console-only executable when the Qt kit is missing.
set(ALTORIA_QT6_FOUND FALSE)
if(ALTORIA_BUILD_GUI)
    find_package(Qt6 6.4 QUIET COMPONENTS Widgets Network OpenGL OpenGLWidgets)
    if(Qt6_FOUND)
        set(ALTORIA_QT6_FOUND TRUE)
        # Audio preview is optional so a minimal Qt kit can still build Studio.
        find_package(Qt6 COMPONENTS Multimedia QUIET)
        if(TARGET Qt6::Multimedia)
            message(STATUS "Altoria: Qt Multimedia found; WAV audio preview enabled")
        else()
            message(STATUS "Altoria: Qt Multimedia not found; audio preview is disabled")
        endif()
        message(STATUS "Altoria: Qt ${Qt6_VERSION} found; building desktop Studio")
    elseif(ALTORIA_REQUIRE_QT6)
        message(FATAL_ERROR
            "Qt 6 (Widgets and Network) was not found. Install the Qt 6 MSVC 2022 x64 kit, "
            "then set CMAKE_PREFIX_PATH to its kit directory or Qt6_DIR to .../lib/cmake/Qt6. "
            "Example: -DCMAKE_PREFIX_PATH=C:/Qt/6.x.x/msvc2022_64")
    else()
        message(WARNING "Qt 6 Widgets/Network not found: GUI target is disabled; only the CLI fallback will be built.")
    endif()
endif()

# Luau is the official open-source Luau compiler/VM, pinned to a release tag.
# Fetch it only for the GUI app, so headless CI and Linux CLI builds do not need
# to download the scripting dependency.
if(ALTORIA_QT6_FOUND AND ALTORIA_ENABLE_LUAU)
    include(FetchContent)
    set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
    set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
    set(LUAU_WERROR OFF CACHE BOOL "" FORCE)
    # Studio calls Luau through its C API (the headers are included in an
    # extern "C" block). Build the static VM/compiler with matching C linkage;
    # without this, MSVC reports unresolved lua_* and luau_* symbols at link.
    set(LUAU_EXTERN_C ON CACHE BOOL "" FORCE)
    set(LUAU_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(luau
        GIT_REPOSITORY https://github.com/luau-lang/luau.git
        GIT_TAG 0.750
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(luau)
    if(NOT TARGET Luau.Compiler OR NOT TARGET Luau.VM)
        message(FATAL_ERROR "Altoria: Luau was fetched but Luau.Compiler/Luau.VM targets are missing.")
    endif()
    message(STATUS "Altoria: Luau static libraries configured with extern C API linkage")
    target_sources(altoria_studio_core PRIVATE src/scripting/luau_runtime.cpp)
    target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_LUAU=1)
    target_link_libraries(altoria_studio_core PUBLIC Luau.Compiler Luau.VM)
else()
    target_sources(altoria_studio_core PRIVATE src/scripting/luau_runtime.cpp)
    message(STATUS "Altoria: Luau VM is not embedded in this build (requires Qt GUI + ALTORIA_ENABLE_LUAU=ON).")
endif()

# Keep the CLI commands for automation/developers, separate from the desktop UI.
add_executable(altoria-studio-cli src/main.cpp)
target_link_libraries(altoria-studio-cli PRIVATE altoria_studio_core)

# Headless self-hosted game server; it loads ATPF places and simulates their
# physics independently of the Qt editor. Platform provisioning is separate.
add_executable(altoria-game-server src/server/main.cpp)
target_link_libraries(altoria-game-server PRIVATE altoria_studio_core)

if(ALTORIA_QT6_FOUND)
    qt_add_executable(altoria-studio
        src/gui/main.cpp
        src/gui/studio_window.cpp
        src/gui/studio_window.hpp
        src/network/platform_client.cpp)
    target_include_directories(altoria-studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(altoria-studio PRIVATE altoria_studio_core Qt6::Widgets Qt6::Network Qt6::OpenGL Qt6::OpenGLWidgets)
    if(TARGET Qt6::Multimedia)
        target_link_libraries(altoria-studio PRIVATE Qt6::Multimedia)
        target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_QT_MULTIMEDIA=1)
    endif()
    target_compile_definitions(altoria-studio PRIVATE ALTORIA_STUDIO_GUI=1)
else()
    # Preserve the historical target name for builds without Qt, but be clear
    # that it is the CLI utility and not the interactive Studio application.
    add_executable(altoria-studio src/main.cpp)
    target_link_libraries(altoria-studio PRIVATE altoria_studio_core)
endif()

function(altoria_copy_settings_after_build target_name)
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/BaseSettings.xml"
            "-DDESTINATION_FILE=$<TARGET_FILE_DIR:${target_name}>/BaseSettings.xml"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyBaseSettingsIfMissing.cmake"
        VERBATIM
        COMMENT "Ensuring BaseSettings.xml exists beside ${target_name}")
endfunction()
altoria_copy_settings_after_build(altoria-studio)
altoria_copy_settings_after_build(altoria-studio-cli)

install(TARGETS altoria-studio altoria-studio-cli altoria-game-server RUNTIME DESTINATION .)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/BaseSettings.xml" DESTINATION .)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/STUDIO_ROADMAP.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/STUDIO_NEXT_IMPLEMENTATION_PLAN.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/AUTHENTICATION_DIAGNOSTICS.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/JOLT_SETUP.md"
    DESTINATION docs)

if(ALTORIA_BUILD_TESTS)
    include(CTest)
    if(BUILD_TESTING)
        add_executable(altoria-studio-format-tests tests/format_roundtrip.cpp)
        target_link_libraries(altoria-studio-format-tests PRIVATE altoria_studio_core)
        add_test(NAME altoria-studio-format-roundtrip COMMAND altoria-studio-format-tests)
        add_executable(altoria-studio-engine-tests tests/engine_smoke.cpp)
        target_link_libraries(altoria-studio-engine-tests PRIVATE altoria_studio_core)
        add_test(NAME altoria-studio-engine-smoke COMMAND altoria-studio-engine-tests)
        add_executable(altoria-studio-roadmap-tests tests/roadmap_features.cpp)
        target_link_libraries(altoria-studio-roadmap-tests PRIVATE altoria_studio_core)
        add_test(NAME altoria-studio-roadmap-features COMMAND altoria-studio-roadmap-tests)
    endif()
endif()
