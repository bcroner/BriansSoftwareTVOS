cmake_minimum_required(VERSION 3.22)
project(BriansSoftwareTVOS VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BTVOS_TARGET_DRM "Build directly against Linux DRM/KMS/GBM" OFF)

find_package(OpenGL REQUIRED)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(FFMPEG QUIET libavformat libavcodec libavutil libswscale)
endif()

if(NOT BTVOS_TARGET_DRM)
    find_package(SDL2 REQUIRED)
endif()

add_executable(btvos_shell
    src/main.cpp
    src/core/Compositor.cpp
    src/core/FocusGrid.cpp
    src/core/InputRouter.cpp
    src/media/MediaEngine.cpp
    src/media/SpatialAudio.cpp
    src/ui/FontRenderer.cpp
    src/ui/HomeShelf.cpp
)

target_include_directories(btvos_shell PRIVATE include)

if(FFMPEG_FOUND)
    target_compile_definitions(btvos_shell PRIVATE BTVOS_HAS_FFMPEG=1)
    target_include_directories(btvos_shell PRIVATE ${FFMPEG_INCLUDE_DIRS})
    target_link_directories(btvos_shell PRIVATE ${FFMPEG_LIBRARY_DIRS})
    target_link_libraries(btvos_shell PRIVATE ${FFMPEG_LIBRARIES})
endif()

if(BTVOS_TARGET_DRM)
    target_compile_definitions(btvos_shell PRIVATE BTVOS_DRM_BACKEND=1)
    target_link_libraries(btvos_shell PRIVATE drm gbm EGL GLESv2 pthread)
else()
    target_include_directories(btvos_shell PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(btvos_shell PRIVATE ${SDL2_LIBRARIES} OpenGL::GL pthread)
endif()
