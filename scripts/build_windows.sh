#!/usr/bin/env bash
set -e
VER="${1:-v1.0.0}"
docker run --rm -v "$(pwd):/src" sdr-hybrid-winbuilder bash -c "
  set -e
  printf '#define __attribute__(x)\n' > /tmp/msvc_compat.h
  wine reg add 'HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment' /v TMP /t REG_SZ /d 'Z:\\tmp' /f >/dev/null
  wine reg add 'HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment' /v TEMP /t REG_SZ /d 'Z:\\tmp' /f >/dev/null
  wineboot -u >/dev/null 2>&1 && wineserver -w
  mkdir -p /src/build_win && cd /src/build_win
  cl.exe /nologo /O2 /EHsc /std:c++17 /MD /FI/tmp/msvc_compat.h \
    /DSOURCE_PATH_SIZE=0 /D_USE_MATH_DEFINES /DWIN32 /D_WINDOWS /DNOMINMAX /DIMGUI_IMPL_OPENGL_LOADER_GL3W \
    /I/src/src /I/src/thirdparty /I/src/thirdparty/imgui \
    /I/opt/satdump_src/src-core /I/opt/satdump_src/src-core/libs \
    /I/opt/rtlsdr_src/include /I/opt/win_include \
    /src/src/main.cpp /src/src/sdr_device.cpp /src/src/ui_widgets.cpp \
    /src/thirdparty/imgui/*.cpp /src/thirdparty/gl3w/*.c \
    /Fe:sdr_hybrid.exe \
    /link /LIBPATH:/opt/satdump_win \
    satdump_core.lib rtlsdr.lib fftw3f.lib glfw3.lib portaudio_x64.lib volk.lib nng.lib sqlite3.lib \
    opengl32.lib user32.lib gdi32.lib shell32.lib winmm.lib imm32.lib ole32.lib ws2_32.lib advapi32.lib
  mkdir -p dist
  cp sdr_hybrid.exe /opt/satdump_win/*.dll /opt/satdump_win/satdump_cfg.json dist/
  cp -r /opt/satdump_win/resources /opt/satdump_win/plugins dist/
  cd dist && zip -r /src/SDR-Hybrid-${VER}-win64.zip .
  chown -R $(id -u):$(id -g) /src/build_win /src/SDR-Hybrid-${VER}-win64.zip
"
echo "Built SDR-Hybrid-${VER}-win64.zip"
