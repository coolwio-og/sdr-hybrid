# SDR Hybrid — Agent Quick Reference

## Project Overview
C++17 / OpenGL SDR receiver with live SatDump v2.0.0 integration. Multi-SDR support (RTL-SDR, HackRF, SoapySDR, RTL-TCP, IQ file playback). ImGui UI.

## Build Requirements
- **SatDump v2.0.0 (master)** must be built separately first — `sdr_hybrid` links against `libsatdump_core`
- Dependencies: `librtlsdr`, `libhackrf`, `libsoapysdr`, `fftw3f`, `glfw3`, `portaudio`, `volk`, `nlohmann_json`, `nng`, `sqlite3`, `libcurl`, `libzstd`, `libpng`, `libjpeg`, `libtiff`
- CMake ≥ 3.16, C++17

## Build Commands
```bash
# 1. Build SatDump (once)
git clone --depth 1 https://github.com/SatDump/SatDump.git ~/Downloads/SatDump-master
cmake -B ~/Downloads/SatDump-master/build -S ~/Downloads/SatDump-master -DBUILD_GUI=OFF
cmake --build ~/Downloads/SatDump-master/build -j$(nproc)

# 2. Build sdr-hybrid
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DSATDUMP_DIR=~/Downloads/SatDump-master
cmake --build build -j$(nproc)

# Run from build dir (resources symlinked automatically)
./build/sdr_hybrid

# Package
cd build && cpack -G "DEB;TGZ"
```

## Key CMake Variables
| Variable | Purpose |
|----------|---------|
| `SATDUMP_DIR` | Path to SatDump source (default: `~/Downloads/SatDump-master`) |
| `SATDUMP_BUILD_DIR` | SatDump build dir (default: `${SATDUMP_DIR}/build`) |
| `CMAKE_INSTALL_PREFIX` | Install prefix (default: `/usr`) |

## Runtime Resource Loading
The app expects SatDump resources/plugins at runtime via symlinks created at configure time:
- **Build dir:** `build/resources`, `build/plugins`, `build/satdump_cfg.json` → symlinked from SatDump build/install
- **Installed:** `/usr/share/sdr-hybrid/resources`, `/usr/lib/sdr-hybrid/plugins`

## Architecture Notes
- **Single executable** (`sdr_hybrid`) — all code in `src/`
- **Main thread:** ImGui + OpenGL rendering, FFT/waterfall texture updates
- **SDR worker thread** (`sdr_worker` in `sdr_device.cpp`): handles all SDR backends, FFT computation, pushes IQ to demodulator & SatDump bridge
- **SatDumpBridge** (`satdump_bridge.hpp`): wraps `libsatdump_core` LivePipeline; runs live decoding in thread pool; post-processing on separate thread
- **AppState** (`app_state.hpp`): central mutable state (atomics + mutexes for thread safety)

## Source Type Constants (AppState::source_type)
```
0 = RTL-SDR (local)
1 = IQ File playback
2 = HackRF One
3 = SoapySDR
4 = RTL-TCP
```

## Development Gotchas
- **No test suite** — manual verification only
- **SatDump API is unstable** — `sdr-hybrid` targets SatDump master v2.0.0 specifically; distro packages (1.2.x) will not work
- **Font loading** tries multiple paths: `res/fonts/ui.ttf`, `build/res/fonts/ui.ttf`, `/usr/share/sdr-hybrid/res/fonts/ui.ttf`, fallback to NotoSans or ImGui default
- **Windows cross-build** uses Docker + Wine + MSVC (`docker/Dockerfile.win`, `scripts/build_windows.sh`)
- **Settings** persisted to `~/sdr-hybrid/settings.txt` (simple key=value format)

## Common Tasks
| Task | Command |
|------|---------|
| Clean build | `rm -rf build && cmake -B build ...` |
| Rebuild SatDump | `cmake --build ~/Downloads/SatDump-master/build -j$(nproc)` |
| Debug build | `-DCMAKE_BUILD_TYPE=Debug` |
| Run with gdb | `gdb --args ./build/sdr_hybrid` |
| Install system-wide | `sudo cmake --install build` |

## File Structure
```
src/
  main.cpp           # Entry point, ImGui/OpenGL loop
  app_state.hpp      # Central state (AppState struct)
  sdr_device.hpp/cpp # SDR worker thread, all backends
  satdump_bridge.hpp # SatDump LivePipeline wrapper
  demodulator.hpp    # WFM/NFM/AM/USB/LSB demod
  recorder.hpp       # IQ baseband recorder
  audio_recorder.hpp # Audio WAV recorder
  tracking.hpp       # SGP4 TLE pass predictor
  bookmarks.hpp      # Frequency bookmarks
  settings.hpp       # Persistent settings
  ui_widgets.hpp/cpp # ImGui rendering
  colormaps.hpp      # Waterfall colormaps
thirdparty/
  imgui/             # Dear ImGui + ImPlot + ImNodes (vendored)
  gl3w/              # OpenGL loader
docker/
  Dockerfile.win     # Windows cross-compile env
scripts/
  build_windows.sh   # Windows build script
```

## Post-Build Workflow (Auto-Commit/Push)
After a successful build and launch verification:
```bash
git add -A && git commit -m "chore: verified build $(date +%F)" && git push origin main
```
This auto-commits all tracked changes with a timestamped message and pushes to origin main. Build dirs and temp files are ignored via `.gitignore`.