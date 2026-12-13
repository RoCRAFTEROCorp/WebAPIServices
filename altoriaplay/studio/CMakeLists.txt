cmake_minimum_required(VERSION 3.24)
project(AltoriaStudio CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ALTORIA_USE_VULKAN "Build Vulkan backend" ON)
option(ALTORIA_USE_OPENGL "Build OpenGL backend" ON)

find_package(Threads REQUIRED)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND AND NOT WIN32)
    pkg_check_modules(LIBCURL QUIET IMPORTED_TARGET libcurl)
endif()
if(NOT TARGET PkgConfig::LIBCURL)
    find_package(CURL REQUIRED)
endif()

add_executable(altoria-studio
    src/main.cpp
    src/config/settings.cpp
    src/tools/editor.cpp
    src/formats/atpf.cpp
    src/publish/publisher.cpp
    src/physics/physics.cpp
    src/network/network.cpp
    src/network/asset_client.cpp
    src/network/auth.cpp
)
target_include_directories(altoria-studio PRIVATE src)

# Avoid Windows SDK min/max macros breaking standard C++ calls such as
# (std::numeric_limits<size_t>::max)().
if(WIN32)
    target_compile_definitions(altoria-studio PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# ---- Rendering ----
if(ALTORIA_USE_VULKAN)
    find_package(Vulkan QUIET)
    if(Vulkan_FOUND)
        target_sources(altoria-studio PRIVATE src/render/vulkan_backend.cpp)
        target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_VULKAN=1)
        target_link_libraries(altoria-studio PRIVATE Vulkan::Vulkan)
    endif()
endif()

if(ALTORIA_USE_OPENGL)
    find_package(OpenGL QUIET)
    find_package(glfw3 QUIET)
    if(OpenGL_FOUND)
        target_sources(altoria-studio PRIVATE src/render/opengl_backend.cpp)
        target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_OPENGL=1)
        target_link_libraries(altoria-studio PRIVATE OpenGL::GL)
        if(TARGET glfw)
            target_link_libraries(altoria-studio PRIVATE glfw)
        endif()
    endif()
endif()

# ---- Physics: optional Jolt ----
find_package(Jolt CONFIG QUIET)
if(Jolt_FOUND)
    message(STATUS "Altoria: Jolt Physics found, enabling Jolt backend")
    target_sources(altoria-studio PRIVATE src/physics/jolt-backend.cpp)
    target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_JOLT=1)
    target_link_libraries(altoria-studio PRIVATE Jolt::Jolt)
else()
    message(STATUS "Altoria: Jolt Physics not found, using built-in physics")
endif()

# ---- Networking: optional ENet ----
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(ENET QUIET enet)
endif()
if(ENET_FOUND)
    message(STATUS "Altoria: ENet found, enabling ENet backend")
    target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_ENET=1)
    target_include_directories(altoria-studio PRIVATE ${ENET_INCLUDE_DIRS})
    target_link_libraries(altoria-studio PRIVATE ${ENET_LIBRARIES})
else()
    message(STATUS "Altoria: ENet not found, using built-in TCP networking")
endif()

if(TARGET PkgConfig::LIBCURL)
    target_link_libraries(altoria-studio PRIVATE PkgConfig::LIBCURL)
else()
    target_link_libraries(altoria-studio PRIVATE CURL::libcurl)
endif()
target_link_libraries(altoria-studio PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(altoria-studio PRIVATE ws2_32 Advapi32)
elseif(APPLE)
    target_link_libraries(altoria-studio PRIVATE "-framework Security")
endif()
# Keep a user-editable settings file beside the compiled executable.
# Copy it only on first build so later rebuilds do not overwrite local edits.
add_custom_command(TARGET altoria-studio POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/BaseSettings.xml"
            "-DDESTINATION_FILE=$<TARGET_FILE_DIR:altoria-studio>/BaseSettings.xml"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyBaseSettingsIfMissing.cmake"
    VERBATIM
    COMMENT "Ensuring BaseSettings.xml exists beside AltoriaPlay Studio")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/BaseSettings.xml" DESTINATION .)
