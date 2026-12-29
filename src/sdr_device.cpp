#include "sdr_device.hpp"
#include <rtl-sdr.h>
#include <fftw3.h>
#include <fstream>
#include <regex>
#include <cmath>
#include <chrono>
#include <thread>
#include <algorithm>

static int g_wav_fmt = 1; // 1=PCM, 3=Float
static int g_wav_bits = 16;
static std::streamoff g_data_offset = 44;

static bool open_iq_file(const std::string& path, std::ifstream& f, bool& is_wav, uint32_t& out_sr, uint64_t& out_cf) {
    f.close();
    f.open(path, std::ios::binary);
    if (!f.is_open()) return false;

    bool is_cf32 = (path.size() >= 5 && path.substr(path.size() - 5) == ".cf32") ||
                   (path.size() >= 4 && path.substr(path.size() - 4) == ".f32");
    is_wav = is_cf32; g_wav_fmt = is_cf32 ? 3 : 1; g_wav_bits = is_cf32 ? 32 : 8; g_data_offset = 0;
    std::smatch sm_sr;
    if (std::regex_search(path, sm_sr, std::regex("([0-9]{5,8})SPS"))) out_sr = std::stoul(sm_sr[1].str());
    char riff[12];
    if (f.read(riff, 12) && std::string(riff, 4) == "RIFF" && std::string(riff + 8, 4) == "WAVE") {
        is_wav = true;
        while (f.good()) {
            char cid[4]; uint32_t csz = 0;
            if (!f.read(cid, 4) || !f.read(reinterpret_cast<char*>(&csz), 4)) break;
            std::string id(cid, 4);
            if (id == "fmt ") {
                std::vector<char> fmt(csz); f.read(fmt.data(), csz);
                if (csz >= 16) {
                    g_wav_fmt = *reinterpret_cast<uint16_t*>(&fmt[0]);
                    uint32_t sr = *reinterpret_cast<uint32_t*>(&fmt[4]);
                    g_wav_bits = *reinterpret_cast<uint16_t*>(&fmt[14]);
                    if (sr >= 8000 && sr <= 20000000) out_sr = sr;
                }
            } else if (id == "data") {
                g_data_offset = f.tellg();
                break;
            } else {
                f.seekg(csz, std::ios::cur);
            }
        }
    } else {
        f.clear(); f.seekg(0);
    }
    std::smatch m;
    if (std::regex_search(path, m, std::regex("([0-9]{6,10})Hz"))) out_cf = std::stoull(m[1].str());
    else if (path.find("meteor-m2-4") != std::string::npos) out_cf = 137900000ULL;
    else if (path.find("meteor-m2-3") != std::string::npos) out_cf = 137900000ULL;
    return true;
}

void sdr_worker(AppState& state) {
    rtlsdr_dev_t* dev = nullptr;
    std::ifstream iq_file;
    bool file_is_wav = false;
    std::string opened_path;

    uint32_t applied_rate = 0;
    int applied_ppm = -9999, applied_gain = -9999, cur_fft = 0, active_src = -1;
    uint64_t applied_freq = 0;
    bool applied_auto = !state.auto_gain.load();
    bool applied_bias = !state.bias_tee.load();

    std::vector<float> window, iq_f;
    std::vector<uint8_t> raw_buf;
    std::vector<int16_t> wav_buf;
    fftwf_complex *in = nullptr, *out = nullptr;
    fftwf_plan plan = nullptr;

    auto last_fft_time = std::chrono::steady_clock::now();
    auto last_chunk_time = std::chrono::steady_clock::now();

    while (state.running.load()) {
        int req_src = state.source_type.load();
        if (req_src != active_src) {
            if (dev) { rtlsdr_set_bias_tee(dev, 0); rtlsdr_close(dev); dev = nullptr; }
            if (iq_file.is_open()) iq_file.close();
            active_src = req_src;
            applied_rate = 0; applied_freq = 0; applied_gain = -9999; applied_ppm = -9999;
            if (active_src == 0) {
                if (rtlsdr_open(&dev, 0) < 0) { std::this_thread::sleep_for(std::chrono::milliseconds(200)); continue; }
                rtlsdr_reset_buffer(dev);
            } else {
                state.reload_file.store(true);
            }
        }

        int req_fft = state.fft_size.load();
        if (req_fft != cur_fft) {
            if (plan) { fftwf_destroy_plan(plan); fftwf_free(in); fftwf_free(out); }
            cur_fft = req_fft;
            window.resize(cur_fft);
            for (int i = 0; i < cur_fft; ++i) window[i] = 0.5f * (1.0f - std::cos(2.0f * M_PI * i / (cur_fft - 1)));
            in = fftwf_alloc_complex(cur_fft); out = fftwf_alloc_complex(cur_fft);
            plan = fftwf_plan_dft_1d(cur_fft, in, out, FFTW_FORWARD, FFTW_ESTIMATE);
            raw_buf.resize(cur_fft * 2);
            wav_buf.resize(cur_fft * 2);
            std::lock_guard<std::mutex> lock(state.fft_mutex);
            state.spectrum_db.assign(cur_fft, -100.0f);
            state.new_wf_rows.clear();
        }

        uint32_t req_rate = state.sample_rate.load();
        uint64_t disp_freq = state.center_freq.load();
        int ns = cur_fft;
        iq_f.resize(ns * 2);

        if (active_src == 0) {
            if (!dev) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
            if (req_rate != applied_rate) { rtlsdr_set_sample_rate(dev, req_rate); rtlsdr_reset_buffer(dev); applied_rate = req_rate; }
            int req_ppm = state.ppm.load();
            if (req_ppm != applied_ppm) { rtlsdr_set_freq_correction(dev, req_ppm); applied_ppm = req_ppm; }
            uint64_t req_freq = static_cast<uint64_t>(std::max<int64_t>(500000LL, static_cast<int64_t>(disp_freq) + state.freq_offset.load()));
            if (req_freq != applied_freq) { rtlsdr_set_center_freq(dev, static_cast<uint32_t>(req_freq)); applied_freq = req_freq; }

            bool cur_auto = state.auto_gain.load();
            int cur_gain = state.gain_tenths.load();
            if (cur_auto != applied_auto) { rtlsdr_set_tuner_gain_mode(dev, cur_auto ? 0 : 1); applied_auto = cur_auto; applied_gain = -9999; }
            if (!cur_auto && cur_gain != applied_gain) { rtlsdr_set_tuner_gain(dev, cur_gain); applied_gain = cur_gain; }
            bool cur_bias = state.bias_tee.load();
            if (cur_bias != applied_bias) { rtlsdr_set_bias_tee(dev, cur_bias ? 1 : 0); applied_bias = cur_bias; }

            int n_read = 0;
            if (rtlsdr_read_sync(dev, raw_buf.data(), raw_buf.size(), &n_read) < 0) { active_src = -1; continue; }
            if (!state.sdr_active.load()) continue;
            ns = n_read / 2;
            for (int i = 0; i < ns * 2; ++i) iq_f[i] = (raw_buf[i] - 127.5f) / 127.5f;
        } else {
            if (state.reload_file.exchange(false)) {
                std::string p;
                { std::lock_guard<std::mutex> lock(state.file_mutex); p = state.iq_file_path; }
                uint32_t fsr = req_rate; uint64_t fcf = disp_freq;
                if (open_iq_file(p, iq_file, file_is_wav, fsr, fcf)) {
                    opened_path = p;
                    state.sample_rate.store(fsr); req_rate = fsr;
                    state.center_freq.store(fcf); state.vfo_freq.store(fcf); disp_freq = fcf;
                }
            }
            if (!state.sdr_active.load() || !iq_file.is_open()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                last_chunk_time = std::chrono::steady_clock::now();
                continue;
            }
            // Pace file reading to match real-time sample rate
            auto target_dt = std::chrono::microseconds(static_cast<int64_t>(1000000.0 * ns / std::max<uint32_t>(8000, req_rate)));
            auto now_p = std::chrono::steady_clock::now();
            if (now_p - last_chunk_time < target_dt) std::this_thread::sleep_for(target_dt - (now_p - last_chunk_time));
            last_chunk_time = std::chrono::steady_clock::now();

            if (file_is_wav && g_wav_fmt == 3 && g_wav_bits == 32) {
                iq_file.read(reinterpret_cast<char*>(iq_f.data()), ns * 2 * sizeof(float));
                if (iq_file.gcount() < static_cast<std::streamsize>(ns * 2 * sizeof(float))) {
                    iq_file.clear(); iq_file.seekg(g_data_offset); continue;
                }
            } else if (file_is_wav && g_wav_bits == 16) {
                wav_buf.resize(ns * 2);
                iq_file.read(reinterpret_cast<char*>(wav_buf.data()), ns * 2 * sizeof(int16_t));
                if (iq_file.gcount() < static_cast<std::streamsize>(ns * 2 * sizeof(int16_t))) {
                    iq_file.clear(); iq_file.seekg(g_data_offset); continue;
                }
                for (int i = 0; i < ns * 2; ++i) iq_f[i] = wav_buf[i] / 32768.0f;
            } else {
                raw_buf.resize(ns * 2);
                iq_file.read(reinterpret_cast<char*>(raw_buf.data()), ns * 2);
                if (iq_file.gcount() < static_cast<std::streamsize>(ns * 2)) {
                    iq_file.clear(); iq_file.seekg(0); continue;
                }
                for (int i = 0; i < ns * 2; ++i) iq_f[i] = (raw_buf[i] - 127.5f) / 127.5f;
            }
        }

        if (state.iq_correction.load() && ns > 0) {
            double si = 0.0, sq = 0.0;
            for (int i = 0; i < ns; ++i) { si += iq_f[2 * i]; sq += iq_f[2 * i + 1]; }
            float mi = static_cast<float>(si / ns), mq = static_cast<float>(sq / ns);
            for (int i = 0; i < ns; ++i) { iq_f[2 * i] -= mi; iq_f[2 * i + 1] -= mq; }
        }

        if (state.recorder.is_recording.load()) state.recorder.write_samples(iq_f.data(), ns);
        double vfo_off = static_cast<double>(state.vfo_freq.load()) - static_cast<double>(disp_freq);
        if (state.satdump_bridge.live_running.load()) state.satdump_bridge.push_iq(iq_f.data(), ns, vfo_off, static_cast<double>(req_rate));
        state.demod.process(iq_f.data(), ns, vfo_off, static_cast<double>(req_rate));

        auto now = std::chrono::steady_clock::now();
        int fps = std::max(1, state.fft_fps.load());
        if (now - last_fft_time < std::chrono::microseconds(1000000 / fps)) continue;
        last_fft_time = now;

        for (int i = 0; i < cur_fft; ++i) { in[i][0] = iq_f[2 * i] * window[i]; in[i][1] = iq_f[2 * i + 1] * window[i]; }
        fftwf_execute(plan);

        float alpha = state.fft_smoothing.load();
        std::vector<float> row(cur_fft);
        std::lock_guard<std::mutex> lock(state.fft_mutex);
        if ((int)state.spectrum_db.size() == cur_fft) {
            for (int i = 0; i < cur_fft; ++i) {
                int idx = (i + cur_fft / 2) % cur_fft;
                float db = 20.0f * std::log10(std::hypot(out[idx][0], out[idx][1]) / cur_fft + 1e-12f);
                state.spectrum_db[i] = alpha * state.spectrum_db[i] + (1.0f - alpha) * db;
                row[i] = db;
            }
            if (state.new_wf_rows.size() < 32) state.new_wf_rows.push_back(std::move(row));
        }
    }

    if (plan) { fftwf_destroy_plan(plan); fftwf_free(in); fftwf_free(out); }
    if (dev) { rtlsdr_set_bias_tee(dev, 0); rtlsdr_close(dev); }
}
