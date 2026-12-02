cmake_minimum_required(VERSION 3.22.1)
project(fitness_native LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    libusb
    URL https://github.com/libusb/libusb/releases/download/v1.0.27/libusb-1.0.27.tar.bz2
)
FetchContent_GetProperties(libusb)
if(NOT libusb_POPULATED)
    FetchContent_Populate(libusb)
endif()

set(STB_DIR ${CMAKE_CURRENT_BINARY_DIR}/stb)
file(MAKE_DIRECTORY ${STB_DIR})
if(NOT EXISTS ${STB_DIR}/stb_truetype.h)
    file(DOWNLOAD
        https://raw.githubusercontent.com/nothings/stb/master/stb_truetype.h
        ${STB_DIR}/stb_truetype.h
        TLS_VERIFY ON
    )
endif()

add_library(usb1 STATIC
    ${libusb_SOURCE_DIR}/libusb/core.c
    ${libusb_SOURCE_DIR}/libusb/descriptor.c
    ${libusb_SOURCE_DIR}/libusb/hotplug.c
    ${libusb_SOURCE_DIR}/libusb/io.c
    ${libusb_SOURCE_DIR}/libusb/strerror.c
    ${libusb_SOURCE_DIR}/libusb/sync.c
    ${libusb_SOURCE_DIR}/libusb/os/events_posix.c
    ${libusb_SOURCE_DIR}/libusb/os/threads_posix.c
    ${libusb_SOURCE_DIR}/libusb/os/linux_usbfs.c
    ${libusb_SOURCE_DIR}/libusb/os/linux_netlink.c
)
target_include_directories(usb1 PUBLIC
    ${libusb_SOURCE_DIR}/libusb
    ${libusb_SOURCE_DIR}/libusb/os
    ${libusb_SOURCE_DIR}/android
)
target_compile_definitions(usb1 PRIVATE
    OS_LINUX=1
    THREADS_POSIX=1
    _GNU_SOURCE=1
    HAVE_SYS_TIME_H=1
    HAVE_EVENTFD=1
    HAVE_TIMERFD=1
    HAVE_CLOCK_GETTIME=1
    POLL_NFDS_TYPE=nfds_t
)

add_library(fitness_native SHARED
    app/app.cpp
    board_codec/board_codec.cpp
    usb_transport/usb_transport.cpp
    workout/workout_manager.cpp
    render/opengl_renderer.cpp
    jni/telemetry_jni.cpp
)

target_include_directories(fitness_native PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${STB_DIR}
)

find_library(log-lib log)
find_library(gles3-lib GLESv3)

target_link_libraries(fitness_native
    usb1
    ${gles3-lib}
    ${log-lib}
)
