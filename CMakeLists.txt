cmake_minimum_required(VERSION 3.16)
project(sdr_hybrid VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SATDUMP_DIR "$ENV{HOME}/Downloads/SatDump" CACHE PATH "Path to SatDump source/build if not installed system-wide")
set(SATDUMP_BUILD_DIR "${SATDUMP_DIR}/build" CACHE PATH "Path to SatDump build directory")

find_path(SATDUMP_INCLUDE_DIR
    NAMES init.h
    HINTS /usr/include/satdump /usr/local/include/satdump "${SATDUMP_DIR}/src-core"
)

find_library(SATDUMP_CORE_LIB
    NAMES satdump_core
    HINTS /usr/lib /usr/lib/x86_64-linux-gnu /usr/local/lib "${SATDUMP_BUILD_DIR}"
)

if(NOT SATDUMP_INCLUDE_DIR OR NOT SATDUMP_CORE_LIB)
    message(FATAL_ERROR "SatDump not found. Install SatDump or pass -DSATDUMP_DIR=/path/to/SatDump")
endif()

find_package(PkgConfig REQUIRED)
find_package(OpenGL REQUIRED)
pkg_check_modules(RTLSDR REQUIRED librtlsdr)
pkg_check_modules(FFTW3 REQUIRED fftw3f)
pkg_check_modules(GLFW REQUIRED glfw3)
pkg_check_modules(PORTAUDIO REQUIRED portaudio-2.0)

file(GLOB IMGUI_SOURCES
    "${CMAKE_SOURCE_DIR}/thirdparty/imgui/*.cpp"
    "${CMAKE_SOURCE_DIR}/thirdparty/gl3w/*.c"
)

add_executable(sdr_hybrid
    src/main.cpp
    src/sdr_device.cpp
    src/ui_widgets.cpp
    ${IMGUI_SOURCES}
)

target_compile_definitions(sdr_hybrid PRIVATE SOURCE_PATH_SIZE=0)

target_include_directories(sdr_hybrid PRIVATE
    src
    thirdparty
    thirdparty/imgui
    ${SATDUMP_INCLUDE_DIR}
    ${SATDUMP_BUILD_DIR}/src-core
    ${SATDUMP_INCLUDE_DIR}/libs
    ${RTLSDR_INCLUDE_DIRS}
    ${FFTW3_INCLUDE_DIRS}
    ${GLFW_INCLUDE_DIRS}
    ${PORTAUDIO_INCLUDE_DIRS}
)

target_link_libraries(sdr_hybrid PRIVATE
    ${SATDUMP_CORE_LIB}
    volk
    OpenGL::GL
    ${RTLSDR_LIBRARIES}
    ${FFTW3_LIBRARIES}
    ${GLFW_LIBRARIES}
    ${PORTAUDIO_LIBRARIES}
)
if(UNIX)
    target_link_libraries(sdr_hybrid PRIVATE pthread dl)
endif()

if(EXISTS "${SATDUMP_BUILD_DIR}")
    set_target_properties(sdr_hybrid PROPERTIES BUILD_RPATH "${SATDUMP_BUILD_DIR}")
    execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "${SATDUMP_DIR}/resources" "${CMAKE_BINARY_DIR}/resources")
    execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "${SATDUMP_DIR}/satdump_cfg.json" "${CMAKE_BINARY_DIR}/satdump_cfg.json")
    execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "${SATDUMP_BUILD_DIR}/plugins" "${CMAKE_BINARY_DIR}/plugins")
elseif(EXISTS "/usr/share/satdump")
    execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "/usr/share/satdump/resources" "${CMAKE_BINARY_DIR}/resources")
    execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "/usr/share/satdump/satdump_cfg.json" "${CMAKE_BINARY_DIR}/satdump_cfg.json")
    if(EXISTS "/usr/lib/satdump/plugins")
        execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "/usr/lib/satdump/plugins" "${CMAKE_BINARY_DIR}/plugins")
    elseif(EXISTS "/usr/lib/x86_64-linux-gnu/satdump/plugins")
        execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink "/usr/lib/x86_64-linux-gnu/satdump/plugins" "${CMAKE_BINARY_DIR}/plugins")
    endif()
endif()

# Desktop entry for Linux app menus
file(WRITE "${CMAKE_BINARY_DIR}/sdr-hybrid.desktop"
"[Desktop Entry]
Name=SDR Hybrid
Comment=SDR++ style receiver with SatDump live pipelines and TLE pass predictor
Exec=sdr_hybrid
Icon=utilities-system-monitor
Terminal=false
Type=Application
Categories=AudioVideo;HamRadio;Science;
")

install(TARGETS sdr_hybrid RUNTIME DESTINATION bin)
install(FILES "${CMAKE_BINARY_DIR}/sdr-hybrid.desktop" DESTINATION share/applications)

# CPack Packaging (.deb & .tar.gz)
set(CPACK_PACKAGE_NAME "sdr-hybrid")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "SDR++ style SDR receiver with integrated SatDump live pipelines and SGP4 TLE pass tracking")
set(CPACK_PACKAGE_CONTACT "coolwio-og <coolwio-og@https://github.com>")
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "amd64")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libfftw3-single3, libglfw3, libportaudio2, libvolk3.1 | libvolk3.2 | libvolk2, satdump")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_GENERATOR "DEB;TGZ")
include(CPack)
