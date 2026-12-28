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

class AudioRecorder {
public:
    std::atomic<bool> is_recording{false};
    std::atomic<uint64_t> samples_written{0};
    std::string current_filename;

    bool start(const std::string& dir, uint64_t freq_hz, int mode_idx, uint32_t sample_rate = 48000) {
        std::lock_guard<std::mutex> lock(mtx);
        if (is_recording.load()) return false;

        sr = sample_rate;
        samples_written.store(0);
        const char* mode_names[] = {"WFM", "NFM", "AM", "USB", "LSB"};
        const char* m_str = (mode_idx >= 0 && mode_idx < 5) ? mode_names[mode_idx] : "AUDIO";

        std::time_t t = std::time(nullptr);
        char ts[32];
        std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", std::localtime(&t));

        char fname[512];
        snprintf(fname, sizeof(fname), "%s/audio_%lluHz_%s_%s.wav",
                 dir.c_str(), static_cast<unsigned long long>(freq_hz), m_str, ts);
        current_filename = fname;

        file.open(current_filename, std::ios::binary);
        if (!file.is_open()) return false;

        write_wav_header(0);
        is_recording.store(true);
        return true;
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mtx);
        if (!is_recording.load()) return;
        is_recording.store(false);
        if (file.is_open()) {
            uint32_t data_bytes = static_cast<uint32_t>(std::min<uint64_t>(samples_written.load() * sizeof(int16_t), 0xFFFFFF00ULL));
            file.seekp(0, std::ios::beg);
            write_wav_header(data_bytes);
            file.close();
        }
    }

    void write_samples(const float* samples, int count) {
        if (!is_recording.load() || count <= 0) return;
        std::lock_guard<std::mutex> lock(mtx);
        if (!is_recording.load() || !file.is_open()) return;

        pcm_buf.resize(count);
        for (int i = 0; i < count; ++i) {
            float s = std::clamp(samples[i], -1.0f, 1.0f);
            pcm_buf[i] = static_cast<int16_t>(s * 32767.0f);
        }
        file.write(reinterpret_cast<const char*>(pcm_buf.data()), count * sizeof(int16_t));
        samples_written.fetch_add(count);
    }

    ~AudioRecorder() { stop(); }

private:
    std::mutex mtx;
    std::ofstream file;
    uint32_t sr = 48000;
    std::vector<int16_t> pcm_buf;

    void write_wav_header(uint32_t data_bytes) {
        uint32_t riff_size = 36 + data_bytes;
        uint32_t fmt_chunk = 16;
        uint16_t audio_fmt = 1, num_ch = 1, bits = 16;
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
