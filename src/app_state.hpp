#include "satdump_bridge.hpp"
#include "settings.hpp"
#include "tracking.hpp"
#include "rds_decoder.hpp"
#include "bandplan.hpp"
#pragma once
#include <vector>
#include <atomic>
#include <mutex>
#include <cstdint>
#include <algorithm>
#include <memory>
#include "demodulator.hpp"
#include "recorder.hpp"
#include "audio_recorder.hpp"
#include "bookmarks.hpp"
#include "colormaps.hpp"

constexpr int WF_HEIGHT = 400;

struct AppState {
    std::atomic<bool> running{true};
    std::atomic<bool> sdr_active{true};
    std::atomic<int> source_type{0}; // 0 = RTL-SDR, 1 = IQ File
    std::mutex file_mutex;
    std::string soapy_args;
    std::string tcp_host = "127.0.0.1";
    int tcp_port = 1234;
    std::string iq_file_path = get_home_dir() + "/Downloads/test.wav";
    std::atomic<bool> reload_file{false};

    // Hardware & Tuning
    std::atomic<uint64_t> center_freq{104500000ULL};
    std::atomic<uint64_t> vfo_freq{104500000ULL};
    std::atomic<int64_t> freq_offset{0LL};
    std::atomic<uint32_t> sample_rate{2048000};
    std::atomic<int> ppm{0};
    std::atomic<int> gain_tenths{280};
    std::atomic<bool> auto_gain{false};
    std::atomic<bool> bias_tee{false};
    std::atomic<bool> iq_correction{true};

    // FFT & Display
    std::atomic<int> fft_size{1024};
    std::atomic<int> fft_fps{60};
    std::atomic<float> fft_smoothing{0.65f};
    float vfo_bw = 180000.0f;
    uint64_t snap_hz = 0ULL;
    float min_db = -85.0f;
    float max_db = -15.0f;
    float spec_ratio = 0.42f;
    float zoom_factor = 1.0f;
    int colormap_idx = 0;

    // Thread-safe FFT Spectrum & Waterfall Queue
    std::mutex fft_mutex;
    std::vector<float> spectrum_db = std::vector<float>(1024, -100.0f);
    std::vector<std::vector<float>> new_wf_rows;
    int wf_shift_bins = 0;

    // Subsystems
    AudioDemodulator demod;
    IQRecorder recorder;
    AudioRecorder audio_recorder;
    AppState() { demod.audio_rec_tap = [this](const float* s, int n) { audio_recorder.write_samples(s, n); }; }
    BookmarkManager bookmarks;
    AppSettings settings;
    PassPredictor tracker;
    SatDumpBridge satdump_bridge;
    std::unique_ptr<RDSDecoder> rds_decoder;
    BandPlanManager bandplan_mgr;
    bool show_settings_modal = false;
    bool show_bandplan = true;
    int bandplan_idx = 0;
    uint64_t last_vfo_freq = 0;
};

