#include "sdr_device.hpp"
#include <rtl-sdr.h>
#include <fftw3.h>
#include <fstream>
#include <regex>
#include <cmath>
#include <chrono>
#include <thread>
#include <algorithm>
#include <cstring>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
#define INVALID_SOCK INVALID_SOCKET
#define CLOSESOCK closesocket
#else
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
using sock_t = int;
#define INVALID_SOCK -1
#define CLOSESOCK close
#endif

static sock_t rtltcp_connect(const std::string& host, int port) {
#ifdef _WIN32
    WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return INVALID_SOCK;
    sock_t fd = INVALID_SOCK;
    for (auto* p = res; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd == INVALID_SOCK) continue;
        if (connect(fd, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
        CLOSESOCK(fd); fd = INVALID_SOCK;
    }
    freeaddrinfo(res);
    if (fd == INVALID_SOCK) return INVALID_SOCK;
    char hdr[12];
    int got = 0;
    while (got < 12) {
        int r = recv(fd, hdr + got, 12 - got, 0);
        if (r <= 0) { CLOSESOCK(fd); return INVALID_SOCK; }
        got += r;
    }
    return fd;
}

static bool rtltcp_cmd(sock_t fd, uint8_t cmd, uint32_t param) {
    if (fd == INVALID_SOCK) return false;
    uint8_t pkt[5] = { cmd, static_cast<uint8_t>((param >> 24) & 0xFF), static_cast<uint8_t>((param >> 16) & 0xFF),
                       static_cast<uint8_t>((param >> 8) & 0xFF), static_cast<uint8_t>(param & 0xFF) };
    return send(fd, reinterpret_cast<const char*>(pkt), 5, 0) == 5;
}
#ifdef HAS_HACKRF
#include <libhackrf/hackrf.h>
struct HackRFRing {
    std::vector<int8_t> buf;
    std::atomic<size_t> w{0}, r{0};
    HackRFRing() : buf(1 << 21, 0) {}
    void clear() { w.store(0); r.store(0); }
    void push(const int8_t* data, size_t n) {
        size_t mask = buf.size() - 1, wi = w.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) buf[(wi + i) & mask] = data[i];
        w.store(wi + n, std::memory_order_release);
    }
    size_t pop(int8_t* dst, size_t n) {
        size_t wi = w.load(std::memory_order_acquire), ri = r.load(std::memory_order_relaxed);
        if (wi - ri < n) return 0;
        size_t mask = buf.size() - 1;
        for (size_t i = 0; i < n; ++i) dst[i] = buf[(ri + i) & mask];
        r.store(ri + n, std::memory_order_release);
        return n;
    }
};
static int hackrf_rx_cb(hackrf_transfer* t) {
    auto* ring = static_cast<HackRFRing*>(t->rx_ctx);
    if (ring && t->valid_length > 0) ring->push(reinterpret_cast<const int8_t*>(t->buffer), t->valid_length);
    return 0;
}
#endif
#ifdef HAS_SOAPYSDR
#include <SoapySDR/Device.hpp>
#include <SoapySDR/Formats.hpp>
#endif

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
    sock_t tcp_fd = INVALID_SOCK;
    std::string active_tcp_ep;
#ifdef HAS_HACKRF
    hackrf_device* hrf_dev = nullptr; HackRFRing hrf_ring; std::vector<int8_t> hrf_raw; bool hrf_inited = false;
#endif
#ifdef HAS_SOAPYSDR
    SoapySDR::Device* soapy_dev = nullptr; SoapySDR::Stream* soapy_stream = nullptr; std::string active_soapy_args;
#endif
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
#ifdef HAS_HACKRF
            if (hrf_dev) { hackrf_stop_rx(hrf_dev); hackrf_set_antenna_enable(hrf_dev, 0); hackrf_close(hrf_dev); hrf_dev = nullptr; }
#endif
#ifdef HAS_SOAPYSDR
            if (soapy_dev) {
                if (soapy_stream) { soapy_dev->deactivateStream(soapy_stream); soapy_dev->closeStream(soapy_stream); soapy_stream = nullptr; }
                SoapySDR::Device::unmake(soapy_dev); soapy_dev = nullptr;
            }
#endif
            if (tcp_fd != INVALID_SOCK) { CLOSESOCK(tcp_fd); tcp_fd = INVALID_SOCK; }
        if (iq_file.is_open()) iq_file.close();
            active_src = req_src;
            applied_rate = 0; applied_freq = 0; applied_gain = -9999; applied_ppm = -9999;
            applied_auto = !state.auto_gain.load(); applied_bias = !state.bias_tee.load();
            if (active_src == 0 || active_src == 1) {
                if (rtlsdr_open(&dev, 0) < 0) { active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(250)); continue; }
                rtlsdr_reset_buffer(dev);
            } else if (active_src == 2) {
#ifdef HAS_HACKRF
                if (!hrf_inited) { hackrf_init(); hrf_inited = true; }
                if (hackrf_open(&hrf_dev) != HACKRF_SUCCESS || !hrf_dev) { hrf_dev = nullptr; active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(250)); continue; }
                hrf_ring.clear(); hackrf_start_rx(hrf_dev, hackrf_rx_cb, &hrf_ring);
#else
                std::this_thread::sleep_for(std::chrono::milliseconds(200)); continue;
#endif
            } else if (active_src == 3) {
#ifdef HAS_SOAPYSDR
                try {
                    std::string args; { std::lock_guard<std::mutex> lock(state.file_mutex); args = state.soapy_args; }
                    if (args.empty()) {
                        auto devs = SoapySDR::Device::enumerate();
                        for (const auto& kw : devs) {
                            auto it = kw.find("driver");
                            if (it != kw.end() && it->second != "audio") { soapy_dev = SoapySDR::Device::make(kw); break; }
                        }
                    } else {
                        soapy_dev = SoapySDR::Device::make(args);
                    }
                    active_soapy_args = args;
                    if (!soapy_dev) { active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(250)); continue; }
                    soapy_stream = soapy_dev->setupStream(SOAPY_SDR_RX, SOAPY_SDR_CF32);
                    soapy_dev->activateStream(soapy_stream);
                } catch (...) { soapy_dev = nullptr; soapy_stream = nullptr; active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(250)); continue; }
#else
                std::this_thread::sleep_for(std::chrono::milliseconds(200)); continue;
#endif
            } else if (active_src == 4) {
                std::string h; int p;
                { std::lock_guard<std::mutex> lock(state.file_mutex); h = state.tcp_host; p = state.tcp_port; }
                tcp_fd = rtltcp_connect(h, p);
                active_tcp_ep = h + ":" + std::to_string(p);
                if (tcp_fd == INVALID_SOCK) { active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(300)); continue; }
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

        if (active_src == 0 || active_src == 1) {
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
        } else if (active_src == 2) {
#ifdef HAS_HACKRF
            if (!hrf_dev) { active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
            if (req_rate != applied_rate) { hackrf_set_sample_rate(hrf_dev, req_rate); hackrf_set_baseband_filter_bandwidth(hrf_dev, hackrf_compute_baseband_filter_bw(req_rate)); applied_rate = req_rate; }
            uint64_t req_freq = static_cast<uint64_t>(std::max<int64_t>(1000000LL, static_cast<int64_t>(disp_freq) + state.freq_offset.load()));
            if (req_freq != applied_freq) { hackrf_set_freq(hrf_dev, req_freq); applied_freq = req_freq; }
            int cur_gain = state.gain_tenths.load();
            if (cur_gain != applied_gain) {
                float td = std::clamp(cur_gain / 10.0f, 0.0f, 62.0f);
                uint32_t lna = static_cast<uint32_t>(std::min(40.0f, std::floor(td / 8.0f) * 8.0f));
                uint32_t vga = static_cast<uint32_t>(std::min(62.0f, std::floor((td - lna) / 2.0f) * 2.0f));
                hackrf_set_lna_gain(hrf_dev, lna); hackrf_set_vga_gain(hrf_dev, vga); hackrf_set_amp_enable(hrf_dev, td > 48.0f ? 1 : 0);
                applied_gain = cur_gain;
            }
            bool cur_bias = state.bias_tee.load();
            if (cur_bias != applied_bias) { hackrf_set_antenna_enable(hrf_dev, cur_bias ? 1 : 0); applied_bias = cur_bias; }
            hrf_raw.resize(ns * 2);
            if (hrf_ring.pop(hrf_raw.data(), ns * 2) == 0) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); continue; }
            if (!state.sdr_active.load()) continue;
            for (int i = 0; i < ns * 2; ++i) iq_f[i] = hrf_raw[i] / 128.0f;
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue;
#endif
        } else if (active_src == 3) {
#ifdef HAS_SOAPYSDR
            if (!soapy_dev || !soapy_stream) { active_src = -1; std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
            std::string req_args; { std::lock_guard<std::mutex> lock(state.file_mutex); req_args = state.soapy_args; }
            if (req_args != active_soapy_args) { active_src = -1; continue; }
            if (req_rate != applied_rate) { soapy_dev->setSampleRate(SOAPY_SDR_RX, 0, req_rate); applied_rate = req_rate; }
            uint64_t req_freq = static_cast<uint64_t>(std::max<int64_t>(100000LL, static_cast<int64_t>(disp_freq) + state.freq_offset.load()));
            if (req_freq != applied_freq) { soapy_dev->setFrequency(SOAPY_SDR_RX, 0, req_freq); applied_freq = req_freq; }
            bool cur_auto = state.auto_gain.load(); int cur_gain = state.gain_tenths.load();
            if (cur_auto != applied_auto) { soapy_dev->setGainMode(SOAPY_SDR_RX, 0, cur_auto); applied_auto = cur_auto; applied_gain = -9999; }
            if (!cur_auto && cur_gain != applied_gain) { soapy_dev->setGain(SOAPY_SDR_RX, 0, cur_gain / 10.0); applied_gain = cur_gain; }
            bool cur_bias = state.bias_tee.load();
            if (cur_bias != applied_bias) { try { soapy_dev->writeSetting("biastee", cur_bias ? "true" : "false"); } catch (...) {} applied_bias = cur_bias; }
            void* buffs[] = { iq_f.data() }; int flags = 0; long long timeNs = 0;
            int ret = soapy_dev->readStream(soapy_stream, buffs, ns, flags, timeNs, 100000);
            if (ret <= 0 || !state.sdr_active.load()) continue;
            ns = ret;
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue;
#endif
        } else if (active_src == 4) {
            if (tcp_fd == INVALID_SOCK) { active_src = -1; continue; }
            std::string ep;
            { std::lock_guard<std::mutex> lock(state.file_mutex); ep = state.tcp_host + ":" + std::to_string(state.tcp_port); }
            if (ep != active_tcp_ep) { active_src = -1; continue; }

            if (req_rate != applied_rate) { rtltcp_cmd(tcp_fd, 0x02, req_rate); applied_rate = req_rate; }
            int req_ppm = state.ppm.load();
            if (req_ppm != applied_ppm) { rtltcp_cmd(tcp_fd, 0x05, static_cast<uint32_t>(req_ppm)); applied_ppm = req_ppm; }
            uint64_t req_freq = static_cast<uint64_t>(std::max<int64_t>(100000LL, static_cast<int64_t>(disp_freq) + state.freq_offset.load()));
            if (req_freq != applied_freq) { rtltcp_cmd(tcp_fd, 0x01, static_cast<uint32_t>(req_freq)); applied_freq = req_freq; }
            bool cur_auto = state.auto_gain.load(); int cur_gain = state.gain_tenths.load();
            if (cur_auto != applied_auto) { rtltcp_cmd(tcp_fd, 0x03, cur_auto ? 0 : 1); applied_auto = cur_auto; applied_gain = -9999; }
            if (!cur_auto && cur_gain != applied_gain) { rtltcp_cmd(tcp_fd, 0x04, static_cast<uint32_t>(cur_gain)); applied_gain = cur_gain; }
            bool cur_bias = state.bias_tee.load();
            if (cur_bias != applied_bias) { rtltcp_cmd(tcp_fd, 0x0E, cur_bias ? 1 : 0); applied_bias = cur_bias; }

            size_t need = static_cast<size_t>(ns * 2), got = 0;
            raw_buf.resize(need);
            bool ok = true;
            while (got < need) {
                int r = recv(tcp_fd, reinterpret_cast<char*>(raw_buf.data() + got), static_cast<int>(need - got), 0);
                if (r <= 0) { ok = false; break; }
                got += static_cast<size_t>(r);
            }
            if (!ok) { active_src = -1; continue; }
            if (!state.sdr_active.load()) continue;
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
#ifdef HAS_HACKRF
    if (hrf_dev) { hackrf_stop_rx(hrf_dev); hackrf_set_antenna_enable(hrf_dev, 0); hackrf_close(hrf_dev); }
    if (hrf_inited) hackrf_exit();
#endif
#ifdef HAS_SOAPYSDR
    if (soapy_dev) {
        if (soapy_stream) { soapy_dev->deactivateStream(soapy_stream); soapy_dev->closeStream(soapy_stream); }
        SoapySDR::Device::unmake(soapy_dev);
    }
#endif
}
