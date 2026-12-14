cmake_minimum_required(VERSION 3.21)
project(KamKontroller VERSION 2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(KAM_WITH_X264 "Enable H.264 recording through libx264 (falls back to MJPEG when off)" ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.2 REQUIRED COMPONENTS Multimedia)
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(TURBOJPEG REQUIRED IMPORTED_TARGET libturbojpeg>=3.0)
if(KAM_WITH_X264)
    pkg_check_modules(X264 IMPORTED_TARGET x264)
    if(NOT X264_FOUND)
        message(WARNING "libx264 not found: H.264 recording disabled, MJPEG only")
    endif()
endif()

# Core: capture, pixel conversion, encoding and Matroska muxing. No GUI.
set(KAM_CORE_SOURCES
    src/core/captureengine.cpp src/core/captureengine.h
    src/core/frame.h
    src/core/log.cpp src/core/log.h
    src/media/pixconv.c src/media/pixconv.h
    src/media/mkv_writer.c src/media/mkv_writer.h
    src/media/encoder.cpp src/media/encoder.h
    src/media/recorder.cpp src/media/recorder.h
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND KAM_CORE_SOURCES src/core/v4l2device.cpp src/core/v4l2device.h)
else()
    list(APPEND KAM_CORE_SOURCES src/core/qtmultimedia_device.cpp src/core/v4l2device.h)
endif()

add_library(kamcore STATIC ${KAM_CORE_SOURCES})
target_include_directories(kamcore PUBLIC src)
target_compile_definitions(kamcore PRIVATE _FILE_OFFSET_BITS=64)
target_link_libraries(kamcore PUBLIC Qt6::Gui PRIVATE PkgConfig::TURBOJPEG)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(kamcore PRIVATE m)
else()
    target_link_libraries(kamcore PUBLIC Qt6::Multimedia)
endif()
target_compile_options(kamcore PRIVATE -Wall -Wextra)

add_executable(kamkontroller
    src/main.cpp
    src/ui/mainwindow.cpp src/ui/mainwindow.h
    src/ui/previewwidget.cpp src/ui/previewwidget.h
    src/ui/controlspanel.cpp src/ui/controlspanel.h
    src/ui/debugwindow.cpp src/ui/debugwindow.h
)
target_link_libraries(kamkontroller PRIVATE kamcore Qt6::Widgets PkgConfig::TURBOJPEG)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(kamkontroller PRIVATE Qt6::Multimedia)
endif()
target_compile_options(kamkontroller PRIVATE -Wall -Wextra)
target_compile_definitions(kamkontroller PRIVATE KAM_VERSION="${PROJECT_VERSION}")

# Headless end-to-end test against a real camera: available only on Linux/V4L2.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(kamkontroller-selftest tools/selftest.cpp)
    target_link_libraries(kamkontroller-selftest PRIVATE kamcore)
endif()
