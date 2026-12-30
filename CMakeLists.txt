cmake_minimum_required(VERSION 3.22)
project(BriansSoftwareTVOS VERSION 0.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BTVOS_TARGET_DRM "Build directly against Linux DRM/KMS/GBM without X11/Wayland" OFF)

find_package(OpenGL REQUIRED)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(FFMPEG QUIET libavformat libavcodec libavutil libswscale)
endif()

set(BTVOS_SOURCES
    src/main.cpp
    src/core/Compositor.cpp
    src/core/ConfigStore.cpp
    src/core/FocusGrid.cpp
    src/media/MediaEngine.cpp
    src/media/SpatialAudio.cpp
    src/ui/FontRenderer.cpp
    src/net/BfspFeedClient.cpp
    src/ui/HomeShelf.cpp
)

if(BTVOS_TARGET_DRM)
    list(APPEND BTVOS_SOURCES src/core/DrmBackend.cpp)
else()
    find_package(SDL2 REQUIRED)
    list(APPEND BTVOS_SOURCES src/core/InputRouter.cpp)
endif()

add_library(btvos_net STATIC
    deps/BriansSoftwareNet/src/bs_net.c
    src/net/TvosNetBridge.cpp
)
target_include_directories(btvos_net PUBLIC
    include
    deps/BriansSoftwareNet/include
)

add_executable(btvos_shell ${BTVOS_SOURCES})
target_include_directories(btvos_shell PRIVATE include)

if(FFMPEG_FOUND)
    target_compile_definitions(btvos_shell PRIVATE BTVOS_HAS_FFMPEG=1)
    target_include_directories(btvos_shell PRIVATE ${FFMPEG_INCLUDE_DIRS})
    target_link_directories(btvos_shell PRIVATE ${FFMPEG_LIBRARY_DIRS})
    target_link_libraries(btvos_shell PRIVATE ${FFMPEG_LIBRARIES})
endif()

if(BTVOS_TARGET_DRM)
    pkg_check_modules(DRM REQUIRED libdrm gbm egl)
    target_compile_definitions(btvos_shell PRIVATE BTVOS_DRM_BACKEND=1)
    target_include_directories(btvos_shell PRIVATE ${DRM_INCLUDE_DIRS})
    target_link_directories(btvos_shell PRIVATE ${DRM_LIBRARY_DIRS})
    target_link_libraries(btvos_shell PRIVATE btvos_net ${DRM_LIBRARIES} OpenGL::GL pthread)
else()
    target_include_directories(btvos_shell PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(btvos_shell PRIVATE btvos_net ${SDL2_LIBRARIES} OpenGL::GL pthread)
endif()

add_executable(btvos-surround-receiver tools/surround_receiver.cpp)
if(BTVOS_TARGET_DRM)
    pkg_check_modules(ALSA REQUIRED alsa)
    target_compile_definitions(btvos-surround-receiver PRIVATE BTVOS_DRM_BACKEND=1)
    target_include_directories(btvos-surround-receiver PRIVATE ${ALSA_INCLUDE_DIRS})
    target_link_libraries(btvos-surround-receiver PRIVATE ${ALSA_LIBRARIES} pthread)
else()
    target_include_directories(btvos-surround-receiver PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(btvos-surround-receiver PRIVATE ${SDL2_LIBRARIES} pthread)
endif()
