# SDR Hybrid (SDR++ UI + SatDump Core)

A C++17 / OpenGL SDR receiver and live weather satellite decoder combining SDR++ style frequency/waterfall controls with SatDump's `libsatdump_core` decoding pipelines.

## Debian / Ubuntu Dependencies
```bash
sudo apt update && sudo apt install -y build-essential cmake git pkg-config \
    librtlsdr-dev libfftw3-dev libglfw3-dev libgl1-mesa-dev \
    portaudio19-dev libvolk-dev libpng-dev libjpeg-dev \
    libtiff-dev libzstd-dev libsqlite3-dev libcurl4-openssl-dev \
    libnng-dev libomp-dev
```

## Build & Run
```bash
mkdir -p build && cd build
cmake -DSATDUMP_DIR=~/Downloads/SatDump ..
make -j\$(nproc)
./sdr_hybrid
```
