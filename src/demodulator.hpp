#pragma once
#include <vector>
#include <complex>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <portaudio.h>
#include <functional>

enum class DemodMode { WFM = 0, NFM = 1, AM = 2, USB = 3, LSB = 4 };

class AudioDemodulator {
public:
    std::atomic<int> mode{0};
    std::atomic<float> volume{0.5f};
    std::atomic<bool> muted{false};
    std::atomic<float> vfo_bw{180000.0f};
    std::atomic<float> squelch_db{-100.0f};
    std::atomic<float> signal_db{-100.0f};
    std::atomic<float> audio_level{0.0f};
    std::function<void(const float*, int)> audio_rec_tap;

    AudioDemodulator(double in_rate = 2048000.0, double out_rate = 48000.0)
        : fs_in(in_rate), fs_out(out_rate) {
        Pa_Initialize();
        Pa_OpenDefaultStream(&stream, 0, 1, paFloat32, fs_out, 512, nullptr, nullptr);
        if (stream) Pa_StartStream(stream);
    }

    ~AudioDemodulator() {
        if (stream) { Pa_StopStream(stream); Pa_CloseStream(stream); }
        Pa_Terminate();
    }

    void process(const float* iq_f, int num_samples, double freq_offset_hz, double cur_fs_in = 2048000.0) {
        fs_in = cur_fs_in;
        if (!stream || num_samples <= 0) return;

        // 1. DDC Frequency Shift + Stage-1 Decimation (2.048 MSPS -> 256 kSPS, factor = 8)
        constexpr int DECIM1 = 8;
        const double fs_mid = fs_in / DECIM1; // 256,000 Hz
        const double phase_step = -2.0 * M_PI * freq_offset_hz / fs_in;

        // Dynamic single-pole IIR low-pass cutoff matching half VFO bandwidth
        float bw = std::clamp(vfo_bw.load(), 3000.0f, 240000.0f);
        float rc = 1.0f / (2.0f * static_cast<float>(M_PI) * (bw * 0.5f));
        float dt = 1.0f / static_cast<float>(fs_in);
        float alpha_lp = dt / (rc + dt);

        mid_buf.clear();
        mid_buf.reserve(num_samples / DECIM1 + 1);

        for (int i = 0; i < num_samples; ++i) {
            float I = iq_f[2 * i], Q = iq_f[2 * i + 1];
            float c = std::cos(osc_phase), s = std::sin(osc_phase);
            osc_phase += phase_step;
            if (osc_phase > M_PI) osc_phase -= 2.0 * M_PI;
            if (osc_phase < -M_PI) osc_phase += 2.0 * M_PI;

            std::complex<float> shifted(I * c - Q * s, I * s + Q * c);
            lp_state += alpha_lp * (shifted - lp_state);
            if (++decim1_cnt >= DECIM1) {
                decim1_cnt = 0;
                mid_buf.push_back(lp_state);
            }
        }

        // 2. Demodulate at 256 kSPS + Resample to 48 kHz audio
        DemodMode m = static_cast<DemodMode>(mode.load());
        // Measure filtered VFO channel power (dBFS)
        double pwr_sum = 0.0;
        for (const auto& z : mid_buf) pwr_sum += std::norm(z);
        float cur_db = 10.0f * std::log10(static_cast<float>(pwr_sum / std::max<size_t>(1, mid_buf.size())) + 1e-12f);
        float prev_db = signal_db.load();
        float smooth_db = 0.7f * prev_db + 0.3f * cur_db;
        signal_db.store(smooth_db);

        bool squelched = (smooth_db < squelch_db.load());
        float vol = (muted.load() || squelched) ? 0.0f : volume.load();
        float peak_audio = 0.0f;
        const double audio_step = fs_mid / fs_out; // ~5.3333 samples per audio frame

        // 50us de-emphasis filter coefficient for WFM (NZ/EU standard)
        float deemph_alpha = (1.0f / static_cast<float>(fs_out)) / (50e-6f + (1.0f / static_cast<float>(fs_out)));

        for (const auto& z : mid_buf) {
            float demod = 0.0f;
            if (m == DemodMode::WFM || m == DemodMode::NFM) {
                std::complex<float> diff = z * std::conj(prev_z);
                prev_z = z;
                float gain = (m == DemodMode::WFM) ? 0.35f : 2.5f;
                demod = std::atan2(diff.imag(), diff.real()) * gain;
            } else if (m == DemodMode::AM) {
                float mag = std::abs(z);
                am_dc = 0.9995f * am_dc + 0.0005f * mag;
                demod = (mag - am_dc) * 2.5f;
            } else if (m == DemodMode::USB) {
                demod = (z.real() + z.imag()) * 3.0f;
            } else if (m == DemodMode::LSB) {
                demod = (z.real() - z.imag()) * 3.0f;
            }

            audio_accum += demod;
            audio_cnt++;
            resample_phase += 1.0;

            if (resample_phase >= audio_step) {
                resample_phase -= audio_step;
                float sample = audio_accum / std::max(1, audio_cnt);
                audio_accum = 0.0f;
                audio_cnt = 0;

                if (m == DemodMode::WFM) {
                    deemph_state += deemph_alpha * (sample - deemph_state);
                    sample = deemph_state;
                }
                float rec_s = squelched ? 0.0f : std::clamp(sample, -0.95f, 0.95f);
                if (audio_rec_tap) audio_rec_tap(&rec_s, 1);
                float out_s = std::clamp(sample * vol, -0.95f, 0.95f);
                peak_audio = std::max(peak_audio, std::abs(out_s));
                audio_out.push_back(out_s);
            }
        }

        if (!mid_buf.empty()) audio_level.store(0.6f * audio_level.load() + 0.4f * peak_audio);
        if (audio_out.size() >= 512) {
            Pa_WriteStream(stream, audio_out.data(), static_cast<unsigned long>(audio_out.size()));
            audio_out.clear();
        }
    }

private:
    PaStream* stream = nullptr;
    double fs_in, fs_out;
    double osc_phase = 0.0;
    std::complex<float> lp_state{0.0f, 0.0f};
    std::complex<float> prev_z{1.0f, 0.0f};
    int decim1_cnt = 0;
    float am_dc = 0.0f, deemph_state = 0.0f;
    float audio_accum = 0.0f;
    int audio_cnt = 0;
    double resample_phase = 0.0;
    std::vector<std::complex<float>> mid_buf;
    std::vector<float> audio_out;
};
