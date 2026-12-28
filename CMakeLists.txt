cmake_minimum_required(VERSION 3.12)
project(sdr_hybrid)
set(CMAKE_CXX_STANDARD 17)

find_package(PkgConfig REQUIRED)
pkg_check_modules(RTLSDR REQUIRED librtlsdr)
pkg_check_modules(FFTW3 REQUIRED fftw3f)
pkg_check_modules(GLFW REQUIRED glfw3)
pkg_check_modules(PORTAUDIO REQUIRED portaudio-2.0)
find_package(OpenGL REQUIRED)
find_library(SATDUMP_CORE_LIB satdump_core HINTS "/home/coolwio/Downloads/SatDump/build" REQUIRED)

set(SATDUMP_DIR "/home/coolwio/Downloads/SatDump")

file(GLOB IMGUI_SOURCES
    ${SATDUMP_DIR}/src-core
    ${SATDUMP_DIR}/build/src-core
    ${SATDUMP_DIR}/src-core/imgui/*.cpp
    ${SATDUMP_DIR}/src-ui/imgui/imgui_impl_glfw.cpp
    ${SATDUMP_DIR}/src-ui/imgui/imgui_impl_opengl3.cpp
    "/home/coolwio/Downloads/SatDump/src-ui/imgui/gl3w/gl3w.c"
)

add_executable(sdr_hybrid src/main.cpp src/sdr_device.cpp src/ui_widgets.cpp ${IMGUI_SOURCES})
target_compile_definitions(sdr_hybrid PRIVATE SOURCE_PATH_SIZE=0 "IMGUI_IMPL_OPENGL_LOADER_CUSTOM=<GL/gl3w.h>")
target_include_directories(sdr_hybrid PRIVATE
    ${SATDUMP_DIR}/src-core
    ${SATDUMP_DIR}/build/src-core
    ${SATDUMP_DIR}/src-core/libs
    ${SATDUMP_DIR}/src-core
    ${SATDUMP_DIR}/build/src-core
    ${SATDUMP_DIR}/src-core/imgui
    ${SATDUMP_DIR}/src-ui/imgui
    "/home/coolwio/Downloads/SatDump/src-ui/imgui/gl3w/.."
    ${RTLSDR_INCLUDE_DIRS}
    ${FFTW3_INCLUDE_DIRS}
    ${GLFW_INCLUDE_DIRS}
    ${PORTAUDIO_INCLUDE_DIRS}
)
target_link_libraries(sdr_hybrid PRIVATE
    ${RTLSDR_LIBRARIES}
    ${FFTW3_LIBRARIES}
    ${GLFW_LIBRARIES}
    ${PORTAUDIO_LIBRARIES}
    ""
    ${SATDUMP_CORE_LIB}
    volk
    OpenGL::GL
    pthread
    dl
)

