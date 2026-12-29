# SDR Hybrid (Custom ImGui UI + SatDump Core)

A C++17 / OpenGL SDR receiver and live weather satellite decoder. Combines SDR++ and SAT dump kinda and some other features I want for an SDR application.
Looks similar to SDR++ too.
## Prebuilt Releases (`v1.0.1`)

Prebuilt packages are available on the [Releases](https://github.com) page:

- **Debian / Ubuntu (`.deb`):** Self-contained package bundling SatDump `v2.0.0` core, plugins, and resources under `/usr/lib/sdr-hybrid` and `/usr/share/sdr-hybrid` (coexists cleanly alongside a standalone `satdump` installation).
  ```bash
  sudo apt install ./sdr-hybrid-1.0.1-Linux.deb
  sdr_hybrid
  ```
- **Linux Portable (`.AppImage`):**
  ```bash
  chmod +x SDR_Hybrid-x86_64.AppImage
  ./SDR_Hybrid-x86_64.AppImage
  ```
- **Windows (`win64.zip`):** Extract `SDR-Hybrid-v1.0.1-win64.zip` and run `sdr_hybrid.exe`.

## Building from Source (Debian / Ubuntu)

### 1. Install Build Dependencies
```bash
sudo apt update && sudo apt install -y build-essential cmake git pkg-config \
    librtlsdr-dev libfftw3-dev libglfw3-dev libgl1-mesa-dev \
    portaudio19-dev libvolk-dev libpng-dev libjpeg-dev \
    libtiff-dev libzstd-dev libsqlite3-dev libcurl4-openssl-dev \
    libnng-dev libomp-dev
```

### 2. Build SatDump `v2.0.0` (Nightly / Master)
`sdr-hybrid` targets SatDump `v2.0.0` APIs (`libsatdump_core`), rather than older `1.2.x` distro packages:
```bash
git clone --depth 1 https://github.com ~/Downloads/SatDump-master
cmake -B ~/Downloads/SatDump-master/build -S ~/Downloads/SatDump-master -DBUILD_GUI=OFF
cmake --build ~/Downloads/SatDump-master/build -j\$(nproc)
```

### 3. Build & Package SDR Hybrid
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DSATDUMP_DIR=~/Downloads/SatDump-master
cmake --build build -j\$(nproc)
./build/sdr_hybrid

# Optional: generate .deb and .tar.gz packages
(cd build && cpack -G "DEB;TGZ")
```
