cmake_minimum_required(VERSION 3.22)
project(BriansSoftwareTVOS VERSION 1.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(BTVOS_TARGET_DRM "Draw directly through Linux DRM/KMS/GBM, without X11 or Wayland" OFF)
else()
    set(BTVOS_TARGET_DRM OFF)
endif()
option(BTVOS_BUILD_TESTS "Build the test suite" ON)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/deps/BriansSoftwareNet/src/bs_net.c")
    message(FATAL_ERROR "deps/BriansSoftwareNet is empty. Run: git submodule update --init")
endif()

find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
find_package(PkgConfig REQUIRED)
if(APPLE) # Homebrew keeps OpenSSL out of the way
    execute_process(COMMAND brew --prefix openssl@3 OUTPUT_VARIABLE BREW_OPENSSL OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(BREW_OPENSSL)
        set(ENV{PKG_CONFIG_PATH} "${BREW_OPENSSL}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
    endif()
endif()
# Playback needs FFmpeg 5.1 or newer. Without it the shell runs, but plays nothing.
pkg_check_modules(FFMPEG IMPORTED_TARGET libavformat>=59.27 libavcodec>=59.37 libavutil>=57.28 libswscale libswresample>=4.7)
pkg_check_modules(CRYPTO IMPORTED_TARGET libcrypto) # checks signatures in the FreeSpeechPlace feed

add_library(bs_net STATIC deps/BriansSoftwareNet/src/bs_net.c)
target_include_directories(bs_net PUBLIC deps/BriansSoftwareNet/include)

add_library(btvos_core STATIC
    src/core/Compositor.cpp
    src/core/ConfigDir.cpp
    src/core/ConfigStore.cpp
    src/core/EvdevTranslator.cpp
    src/core/FocusGrid.cpp
    src/core/Json.cpp
    src/core/Library.cpp
    src/media/AudioBus.cpp
    src/media/AudioSink.cpp
    src/media/ImageLoader.cpp
    src/media/MediaEngine.cpp
    src/media/SpatialAudio.cpp
    src/net/Catalog.cpp
    src/net/HttpClient.cpp
    src/net/TvosNetBridge.cpp
    src/net/WatchRemote.cpp
    src/ui/FontRenderer.cpp
    src/ui/HomeShelf.cpp
    src/ui/HomeShelfRender.cpp
)
target_include_directories(btvos_core PUBLIC include)
target_compile_definitions(btvos_core PUBLIC BTVOS_VERSION="${PROJECT_VERSION}")
target_compile_options(btvos_core PRIVATE -Wall -Wextra)
target_link_libraries(btvos_core PUBLIC bs_net OpenGL::GL Threads::Threads)

if(FFMPEG_FOUND)
    target_compile_definitions(btvos_core PUBLIC BTVOS_HAS_FFMPEG=1)
    target_link_libraries(btvos_core PUBLIC PkgConfig::FFMPEG)
else()
    message(WARNING "FFmpeg 5.1 or newer was not found: this build cannot play anything")
endif()
if(CRYPTO_FOUND)
    target_compile_definitions(btvos_core PUBLIC BTVOS_HAS_OPENSSL=1)
    target_link_libraries(btvos_core PUBLIC PkgConfig::CRYPTO)
endif()

if(BTVOS_TARGET_DRM)
    pkg_check_modules(DRM REQUIRED IMPORTED_TARGET libdrm gbm egl alsa)
    target_sources(btvos_core PRIVATE src/core/DrmBackend.cpp)
    target_compile_definitions(btvos_core PUBLIC BTVOS_DRM_BACKEND=1)
    target_link_libraries(btvos_core PUBLIC PkgConfig::DRM)
else()
    pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
    target_sources(btvos_core PRIVATE src/core/InputRouter.cpp)
    target_link_libraries(btvos_core PUBLIC PkgConfig::SDL2)
endif()

add_executable(btvos_shell src/main.cpp)
target_link_libraries(btvos_shell PRIVATE btvos_core)
target_compile_options(btvos_shell PRIVATE -Wall -Wextra)

# Runs on small machines beside the speakers, so it needs sound and nothing else.
add_executable(btvos-surround-receiver tools/surround_receiver.cpp src/core/ConfigDir.cpp src/media/AudioSink.cpp)
target_include_directories(btvos-surround-receiver PRIVATE include)
target_compile_definitions(btvos-surround-receiver PRIVATE BTVOS_VERSION="${PROJECT_VERSION}")
if(BTVOS_TARGET_DRM)
    pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
    target_compile_definitions(btvos-surround-receiver PRIVATE BTVOS_DRM_BACKEND=1)
    target_link_libraries(btvos-surround-receiver PRIVATE PkgConfig::ALSA Threads::Threads)
else()
    target_link_libraries(btvos-surround-receiver PRIVATE PkgConfig::SDL2 Threads::Threads)
endif()
target_compile_options(btvos-surround-receiver PRIVATE -Wall -Wextra)

include(GNUInstallDirs)
install(TARGETS btvos_shell btvos-surround-receiver RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BTVOS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
