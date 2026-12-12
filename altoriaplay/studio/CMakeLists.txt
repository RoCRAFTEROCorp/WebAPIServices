cmake_minimum_required(VERSION 3.24)
project(AltoriaStudio CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ALTORIA_USE_VULKAN "Build Vulkan backend" ON)
option(ALTORIA_USE_OPENGL "Build OpenGL backend" ON)

find_package(Threads REQUIRED)
find_package(CURL REQUIRED)

add_executable(altoria-studio
    src/main.cpp
    src/tools/editor.cpp
    src/formats/atpf.cpp
    src/publish/publisher.cpp
)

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

target_link_libraries(altoria-studio PRIVATE CURL::libcurl Threads::Threads)
target_include_directories(altoria-studio PRIVATE src)
