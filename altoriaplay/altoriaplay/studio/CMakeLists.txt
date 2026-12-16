cmake_minimum_required(VERSION 3.24)
project(AltoriaStudio VERSION 2.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ALTORIA_BUILD_GUI "Build the Qt 6 desktop Studio" ON)
option(ALTORIA_REQUIRE_QT6 "Fail configuration if Qt 6 is unavailable" OFF)
option(ALTORIA_BUILD_PLAYER "Build the standalone AltoriaPlay Player when Qt 6 is available" ON)
option(ALTORIA_ENABLE_LUAU "Fetch and embed the official Luau VM in Studio, Player and the dedicated server" ON)
option(ALTORIA_USE_VULKAN "Build optional Vulkan backend" ON)
option(ALTORIA_REQUIRE_VULKAN "Fail configuration if Vulkan development files are unavailable" OFF)
option(ALTORIA_USE_OPENGL "Build optional OpenGL backend" ON)
option(ALTORIA_FETCH_ENET "Fetch and build ENet when no system package is available" ON)
option(ALTORIA_REQUIRE_ENET "Fail configuration if ENet support is unavailable" OFF)
option(ALTORIA_REQUIRE_JOLT "Fail configuration if Jolt Physics is unavailable" OFF)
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
    src/render/renderer_factory.cpp
    src/physics/physics.cpp
    src/network/network.cpp
    src/network/protocol.cpp
    src/network/asset_client.cpp
    src/network/auth.cpp
    src/engine/editor_features.cpp
    src/engine/mesh.cpp
    src/engine/gltf.cpp
    src/engine/character.cpp
    src/platform/project_branches.cpp
    src/platform/asset_versions.cpp
    src/platform/project_recovery.cpp
    src/server/dedicated_server.cpp
    src/server/platform_control_client.cpp)
target_include_directories(altoria_studio_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(altoria_studio_core PUBLIC ${ALTORIA_CURL_TARGET} Threads::Threads)

if(WIN32)
    target_compile_definitions(altoria_studio_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(altoria_studio_core PUBLIC ws2_32 Advapi32)
elseif(APPLE)
    target_link_libraries(altoria_studio_core PUBLIC "-framework Security")
endif()

# Optional rendering backends. Prefer FindVulkan, then make an explicit
# VULKAN_SDK/VK_SDK_PATH lookup for SDK layouts where CMake's module did not
# populate Vulkan_LIBRARY/Vulkan_INCLUDE_DIR (common with custom installations).
if(ALTORIA_USE_VULKAN)
    find_package(Vulkan QUIET)

    if(NOT Vulkan_FOUND OR NOT TARGET Vulkan::Vulkan)
        set(_altoria_vulkan_roots "")
        if(DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
            list(APPEND _altoria_vulkan_roots "$ENV{VULKAN_SDK}")
        endif()
        if(DEFINED ENV{VK_SDK_PATH} AND NOT "$ENV{VK_SDK_PATH}" STREQUAL "")
            list(APPEND _altoria_vulkan_roots "$ENV{VK_SDK_PATH}")
        endif()
        if(DEFINED VULKAN_SDK AND NOT "${VULKAN_SDK}" STREQUAL "")
            list(APPEND _altoria_vulkan_roots "${VULKAN_SDK}")
        endif()

        find_path(ALTORIA_VULKAN_INCLUDE_DIR
            NAMES vulkan/vulkan.h
            HINTS ${_altoria_vulkan_roots}
            PATH_SUFFIXES Include include)
        find_library(ALTORIA_VULKAN_LIBRARY
            NAMES vulkan-1 vulkan
            HINTS ${_altoria_vulkan_roots}
            PATH_SUFFIXES Lib lib lib64 lib/x86_64-linux-gnu)

        if(ALTORIA_VULKAN_INCLUDE_DIR AND ALTORIA_VULKAN_LIBRARY)
            if(NOT TARGET Vulkan::Vulkan)
                add_library(Vulkan::Vulkan UNKNOWN IMPORTED)
                set_target_properties(Vulkan::Vulkan PROPERTIES
                    IMPORTED_LOCATION "${ALTORIA_VULKAN_LIBRARY}"
                    INTERFACE_INCLUDE_DIRECTORIES "${ALTORIA_VULKAN_INCLUDE_DIR}")
            endif()
            set(Vulkan_FOUND TRUE)
            message(STATUS "Altoria: Vulkan found by SDK fallback: ${ALTORIA_VULKAN_LIBRARY}")
        endif()
    endif()

    if(Vulkan_FOUND AND TARGET Vulkan::Vulkan)
        target_sources(altoria_studio_core PRIVATE src/render/vulkan_backend.cpp)
        target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_VULKAN=1)
        target_link_libraries(altoria_studio_core PUBLIC Vulkan::Vulkan)
        message(STATUS "Altoria: Vulkan backend enabled")
    elseif(ALTORIA_REQUIRE_VULKAN)
        message(FATAL_ERROR
            "Altoria: Vulkan was required but its development files were not found. "
            "Install the LunarG Vulkan SDK, restart the terminal, and set VULKAN_SDK "
            "to the SDK root; or pass -DVulkan_INCLUDE_DIR=<...>/Include "
            "-DVulkan_LIBRARY=<...>/Lib/vulkan-1.lib (Windows).")
    else()
        message(WARNING
            "Altoria: Vulkan SDK not found (headers + loader library). Vulkan backend is disabled. "
            "Install the LunarG Vulkan SDK and reconfigure, or set VULKAN_SDK. "
            "The editor can still build with its non-Vulkan renderer.")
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

# Jolt Physics integration. vcpkg exports the package as Jolt::Jolt and
# requires the vcpkg toolchain to be supplied on the first CMake configure.
find_package(Jolt CONFIG QUIET)
if(Jolt_FOUND AND TARGET Jolt::Jolt)
    target_sources(altoria_studio_core PRIVATE src/physics/jolt-backend.cpp)
    target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_JOLT=1)
    target_link_libraries(altoria_studio_core PUBLIC Jolt::Jolt)
    message(STATUS "Altoria: Jolt Physics found, enabling Jolt backend")
elseif(ALTORIA_REQUIRE_JOLT)
    message(FATAL_ERROR
        "Altoria: Jolt Physics was required but its CMake package/target was not found. "
        "For vcpkg, install joltphysics:x64-windows and configure with "
        "-DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake "
        "and -DVCPKG_TARGET_TRIPLET=x64-windows. Then use a fresh build directory. "
        "Expected imported target: Jolt::Jolt.")
else()
    message(STATUS "Altoria: Jolt Physics not found; built-in physics remains available")
endif()

# ENet transport discovery order:
# 1) package-manager CMake config (vcpkg/conan/system package),
# 2) pkg-config,
# 3) explicit include/library lookup,
# 4) optional pinned FetchContent build.
set(ALTORIA_ENET_TARGET "")
find_package(ENet CONFIG QUIET)
if(TARGET ENet::ENet)
    set(ALTORIA_ENET_TARGET ENet::ENet)
elseif(TARGET ENet::enet)
    set(ALTORIA_ENET_TARGET ENet::enet)
elseif(TARGET unofficial::enet::enet)
    set(ALTORIA_ENET_TARGET unofficial::enet::enet)
elseif(TARGET enet)
    set(ALTORIA_ENET_TARGET enet)
endif()

if(NOT ALTORIA_ENET_TARGET AND PkgConfig_FOUND)
    pkg_check_modules(ENET QUIET IMPORTED_TARGET enet)
    if(TARGET PkgConfig::ENET)
        set(ALTORIA_ENET_TARGET PkgConfig::ENET)
    endif()
endif()

if(NOT ALTORIA_ENET_TARGET)
    find_path(ALTORIA_ENET_DISCOVERED_INCLUDE_DIR NAMES enet/enet.h PATH_SUFFIXES include)
    find_library(ALTORIA_ENET_DISCOVERED_LIBRARY NAMES enet libenet PATH_SUFFIXES lib lib64)
    if(ALTORIA_ENET_DISCOVERED_INCLUDE_DIR AND ALTORIA_ENET_DISCOVERED_LIBRARY)
        add_library(AltoriaENet::ENet UNKNOWN IMPORTED)
        set_target_properties(AltoriaENet::ENet PROPERTIES
            IMPORTED_LOCATION "${ALTORIA_ENET_DISCOVERED_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${ALTORIA_ENET_DISCOVERED_INCLUDE_DIR}")
        if(WIN32)
            set_property(TARGET AltoriaENet::ENet APPEND PROPERTY
                INTERFACE_LINK_LIBRARIES "ws2_32;winmm")
        endif()
        set(ALTORIA_ENET_TARGET AltoriaENet::ENet)
    endif()
endif()

if(NOT ALTORIA_ENET_TARGET AND ALTORIA_FETCH_ENET)
    include(FetchContent)
    message(STATUS "Altoria: ENet package not found; fetching upstream ENet v1.3.18")
    FetchContent_Declare(altoria_enet
        GIT_REPOSITORY https://github.com/lsalzman/enet.git
        GIT_TAG v1.3.18
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(altoria_enet)
    if(TARGET enet)
        set(ALTORIA_ENET_TARGET enet)
        set(ALTORIA_ENET_INCLUDE_DIR "${altoria_enet_SOURCE_DIR}/include")
    endif()
endif()

if(ALTORIA_ENET_TARGET)
    target_compile_definitions(altoria_studio_core PUBLIC ALTORIA_HAS_ENET=1)
    target_link_libraries(altoria_studio_core PUBLIC ${ALTORIA_ENET_TARGET})
    if(ALTORIA_ENET_INCLUDE_DIR)
        target_include_directories(altoria_studio_core PRIVATE "${ALTORIA_ENET_INCLUDE_DIR}")
    endif()
    message(STATUS "Altoria: ENet transport enabled (${ALTORIA_ENET_TARGET})")
elseif(ALTORIA_REQUIRE_ENET)
    message(FATAL_ERROR
        "Altoria: ENet was required but not found. Install ENet (for example: vcpkg install enet), "
        "enable -DALTORIA_FETCH_ENET=ON with Internet access, or set ENET_INCLUDE_DIR and ENET_LIBRARY.")
else()
    message(WARNING
        "Altoria: ENet unavailable; this build will use TCP only. "
        "Install ENet, enable -DALTORIA_FETCH_ENET=ON with Internet access, "
        "or configure with -DALTORIA_REQUIRE_ENET=ON to make missing ENet an error.")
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

# Luau is shared by Studio, Player and the headless dedicated server. Fetch it
# independently of Qt so a production server can execute server Script instances
# without installing the desktop editor. Offline/minimal builds may disable it.
if(ALTORIA_ENABLE_LUAU)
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
    message(STATUS "Altoria: Luau VM disabled; server and client script execution will be unavailable.")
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
        src/network/auth_dialog.cpp
        src/network/auth_dialog.hpp
        src/network/platform_client.cpp)
    target_include_directories(altoria-studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(altoria-studio PRIVATE altoria_studio_core Qt6::Widgets Qt6::Network Qt6::OpenGL Qt6::OpenGLWidgets)
    if(TARGET Qt6::Multimedia)
        target_link_libraries(altoria-studio PRIVATE Qt6::Multimedia)
        target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_QT_MULTIMEDIA=1)
    endif()
    target_compile_definitions(altoria-studio PRIVATE ALTORIA_STUDIO_GUI=1)

    if(ALTORIA_BUILD_PLAYER)
        qt_add_executable(altoria-player
            src/player/main.cpp
            src/network/platform_client.cpp
            src/network/auth_dialog.cpp
            src/network/auth_dialog.hpp)
        target_include_directories(altoria-player PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(altoria-player PRIVATE altoria_studio_core Qt6::Widgets Qt6::Network Qt6::OpenGL Qt6::OpenGLWidgets)
        target_compile_definitions(altoria-player PRIVATE ALTORIA_PLAYER_APP=1)
    endif()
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
if(TARGET altoria-player)
    altoria_copy_settings_after_build(altoria-player)
endif()

install(TARGETS altoria-studio altoria-studio-cli altoria-game-server RUNTIME DESTINATION .)
if(TARGET altoria-player)
    install(TARGETS altoria-player RUNTIME DESTINATION .)
endif()
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/BaseSettings.xml" DESTINATION .)
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/STUDIO_ROADMAP.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/STUDIO_NEXT_IMPLEMENTATION_PLAN.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/AUTHENTICATION_DIAGNOSTICS.md"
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
        add_executable(altoria-studio-network-tests tests/network_protocol.cpp)
        target_link_libraries(altoria-studio-network-tests PRIVATE altoria_studio_core)
        add_test(NAME altoria-studio-network-protocol COMMAND altoria-studio-network-tests)
    endif()
endif()
