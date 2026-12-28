#pragma once
#include <fstream>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <ctime>
#include <cstdio>
#include <algorithm>
#include <cstdint>

class IQRecorder {
public:
    std::atomic<bool> is_recording{false};
    std::atomic<uint64_t> bytes_written{0};
    std::string current_filename;

    bool start(const std::string& dir, uint64_t center_freq_hz, uint32_t sample_rate, int format_idx) {
        std::lock_guard<std::mutex> lock(mtx);
        if (is_recording.load()) return false;

        fmt = format_idx; // 0 = 16-bit IQ WAV, 1 = 8-bit Raw (.raw)
        sr = sample_rate;
        bytes_written.store(0);

        std::time_t t = std::time(nullptr);
        char ts[32];
        std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", std::localtime(&t));

        const char* ext = (fmt == 0) ? "wav" : "raw";
        char fname[512];
        snprintf(fname, sizeof(fname), "%s/baseband_%lluHz_%uSPS_%s.%s",
                 dir.c_str(), static_cast<unsigned long long>(center_freq_hz), sample_rate, ts, ext);
        current_filename = fname;

        file.open(current_filename, std::ios::binary);
        if (!file.is_open()) return false;

        if (fmt == 0) write_wav_header(0); // Placeholder sizes, patched on stop()
        is_recording.store(true);
        return true;
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mtx);
        if (!is_recording.load()) return;
        is_recording.store(false);
        if (fmt == 0 && file.is_open()) {
            uint32_t data_bytes = static_cast<uint32_t>(std::min<uint64_t>(bytes_written.load(), 0xFFFFFF00ULL));
            file.seekp(0, std::ios::beg);
            write_wav_header(data_bytes);
        }
        if (file.is_open()) file.close();
    }

    void write_samples(const float* iq_f, int num_samples) {
        if (!is_recording.load() || num_samples <= 0) return;
        std::lock_guard<std::mutex> lock(mtx);
        if (!is_recording.load() || !file.is_open()) return;

        if (fmt == 0) {
            pcm16_buf.resize(num_samples * 2);
            for (int i = 0; i < num_samples * 2; ++i) {
                float s = std::clamp(iq_f[i], -1.0f, 1.0f);
                pcm16_buf[i] = static_cast<int16_t>(s * 32767.0f);
            }
            size_t nb = pcm16_buf.size() * sizeof(int16_t);
            file.write(reinterpret_cast<const char*>(pcm16_buf.data()), nb);
            bytes_written.fetch_add(nb);
        } else {
            u8_buf.resize(num_samples * 2);
            for (int i = 0; i < num_samples * 2; ++i) {
                float s = std::clamp(iq_f[i] * 127.5f + 127.5f, 0.0f, 255.0f);
                u8_buf[i] = static_cast<uint8_t>(s);
            }
            file.write(reinterpret_cast<const char*>(u8_buf.data()), u8_buf.size());
            bytes_written.fetch_add(u8_buf.size());
        }
    }

    ~IQRecorder() { stop(); }

private:
    std::mutex mtx;
    std::ofstream file;
    int fmt = 0;
    uint32_t sr = 2048000;
    std::vector<int16_t> pcm16_buf;
    std::vector<uint8_t> u8_buf;

    void write_wav_header(uint32_t data_bytes) {
        uint32_t riff_size = 36 + data_bytes;
        uint32_t fmt_chunk = 16;
        uint16_t audio_fmt = 1, num_ch = 2, bits = 16;
        uint32_t byte_rate = sr * num_ch * (bits / 8);
        uint16_t block_align = num_ch * (bits / 8);

        file.write("RIFF", 4);
        file.write(reinterpret_cast<const char*>(&riff_size), 4);
        file.write("WAVEfmt ", 8);
        file.write(reinterpret_cast<const char*>(&fmt_chunk), 4);
        file.write(reinterpret_cast<const char*>(&audio_fmt), 2);
        file.write(reinterpret_cast<const char*>(&num_ch), 2);
        file.write(reinterpret_cast<const char*>(&sr), 4);
        file.write(reinterpret_cast<const char*>(&byte_rate), 4);
        file.write(reinterpret_cast<const char*>(&block_align), 2);
        file.write(reinterpret_cast<const char*>(&bits), 2);
        file.write("data", 4);
        file.write(reinterpret_cast<const char*>(&data_bytes), 4);
    }
};
