# SDR Hybrid

A C++17 / OpenGL software-defined radio receiver and live weather satellite decoder. Basically SDR++ mashed with satdump and a sprinkle of my own features.
![SDR Hybrid Screenshot](docs/screenshot.png)

## Features

* **Multi-SDR & File Input Support:**
  * **RTL-SDR Blog V4** (including native 4.5 V Bias-Tee control)
  * **RTL-SDR (V3 / Generic)**
  * **HackRF One**
  * **SoapySDR** (Airspy, LimeSDR, PlutoSDR, UHD, etc.)
  * **RTL-TCP** (Network streaming)
  * **IQ File Playback** (`.wav` / `.raw`)
* **Direct SatDump `v2.0.0` Integration:** Live satellite demodulation/decoding and offline post-processing with zero IPC or virtual audio cable overhead.
* **Built-In Receiver Tools:** Real-time FFT spectrum & waterfall display, WFM/NFM/AM/USB/LSB demodulation, **TLE Pass Predictor**, **Baseband Recorder**, and **Frequency Manager**.
* **Self-Contained Packaging:** Bundles SatDump core, plugins, and resources into isolated directories so it coexists cleanly alongside an existing standalone `satdump` installation.

---

## Prebuilt Releases (`v1.1.0`)

Prebuilt packages and checksums (`SHA256SUMS.txt`) are available on the [GitHub Releases](https://github.com) page:

* **Debian / Ubuntu (`.deb`):** Installs into `/usr/lib/sdr-hybrid` and `/usr/share/sdr-hybrid`:
  ```bash
  sudo apt install ./sdr-hybrid-1.1.0-Linux.deb
  sdr_hybrid
  ```
* **Linux Portable (`.AppImage`):**
  ```bash
  chmod +x SDR_Hybrid-x86_64.AppImage
  ./SDR_Hybrid-x86_64.AppImage
  ```
* **Linux Archive (`.tar.gz`):**
  ```bash
  tar -xzf sdr-hybrid-1.1.0-Linux.tar.gz
  ./sdr-hybrid-1.1.0-Linux/bin/sdr_hybrid
  ```
* **Windows (`win64.zip`):** Extract `SDR-Hybrid-v1.1.0-win64.zip` and run `sdr_hybrid.exe`.

---

## Building from Source (Debian / Ubuntu)

For full packaging instructions (`.deb`, `.tar.gz`, `.AppImage`, and Docker-based Windows cross-compilation), see [BUILD.md](BUILD.md).

### 1. Install Build Dependencies
```bash
sudo apt update && sudo apt install -y build-essential cmake git pkg-config \
    librtlsdr-dev libhackrf-dev libsoapysdr-dev libfftw3-dev \
    libglfw3-dev libgl1-mesa-dev portaudio19-dev libvolk-dev \
    libpng-dev libjpeg-dev libtiff-dev libzstd-dev \
    libsqlite3-dev libcurl4-openssl-dev libnng-dev libomp-dev
```

### 2. Build SatDump `v2.0.0` (Master)
`sdr-hybrid` targets SatDump `v2.0.0` APIs (`libsatdump_core`) rather than older `1.2.x` distro packages:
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
