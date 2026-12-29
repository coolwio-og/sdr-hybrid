#pragma once
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <algorithm>
#include <filesystem>

#include "init.h"
#include "satdump_vars.h"
#include "core/style.h"
#include "logger.h"
#include "pipeline/pipeline.h"
#include "pipeline/live_pipeline.h"
#include "common/dsp/buffer.h"

class SatDumpBridge {
public:
    bool initialized = false;
    std::atomic<bool> live_running{false};
    std::atomic<bool> post_running{false};
    std::thread post_thread;
    std::string status_msg = "Idle";
    std::string last_output_dir;

    std::vector<satdump::pipeline::Pipeline> all_pipelines;
    int selected_idx = -1;
    nlohmann::json current_params;
    int selected_freq_idx = 0;

    std::shared_ptr<dsp::stream<complex_t>> iq_stream;
    std::mutex pipe_mutex;
    std::unique_ptr<satdump::pipeline::LivePipeline> live_pipe;
    ctpl::thread_pool pool{4};

    void init() {
        if (initialized) return;
        initLogger();
        logger->set_level(slog::LOG_INFO);
        satdump::tle_do_update_on_init = false;
        if (std::filesystem::exists("/usr/share/sdr-hybrid/satdump_cfg.json"))
            satdump::RESPATH = "/usr/share/sdr-hybrid/";
        if (std::filesystem::exists("/usr/lib/sdr-hybrid/plugins"))
            satdump::LIBPATH = "/usr/lib/sdr-hybrid/";
        satdump::initSatDump(true);
        ui_scale = 1.0f;
        demod_constellation_size = 160;
        style::theme.constellation = ImColor(0, 235, 255, 255);
        style::theme.widget_bg     = ImColor(14, 18, 26, 255);
        style::theme.plot_bg       = ImColor(14, 18, 26, 255);
        style::theme.frame_bg      = ImColor(25, 30, 40, 255);
        style::theme.red           = ImColor(235, 65, 65, 255);
        style::theme.green         = ImColor(55, 210, 110, 255);
        style::theme.yellow        = ImColor(245, 215, 70, 255);
        style::theme.cyan          = ImColor(0, 230, 255, 255);

        for (const auto& p : satdump::pipeline::pipelines) {
            if (p.live) all_pipelines.push_back(p);
        }
        if (!all_pipelines.empty()) {
            select_pipeline(find_pipeline_index("meteor_m2-x_lrpt"));
        }
        initialized = true;
    }

    int find_pipeline_index(const std::string& id) const {
        for (size_t i = 0; i < all_pipelines.size(); ++i) {
            if (all_pipelines[i].id == id) return static_cast<int>(i);
        }
        return 0;
    }

    void select_pipeline(int idx) {
        if (idx < 0 || idx >= static_cast<int>(all_pipelines.size())) return;
        selected_idx = idx;
        selected_freq_idx = 0;
        current_params = nlohmann::json::object();

        // Collect editable parameters from live steps (e.g. DC Blocking, IQ Swap, Bandwidth, Modulation)
        const auto& pipe = all_pipelines[idx];
        for (int s : pipe.live_cfg.normal_live) {
            if (s >= 0 && s < static_cast<int>(pipe.steps.size())) {
                for (auto& [k, v] : pipe.steps[s].parameters.items()) {
                    if (v.is_object() && v.contains("type") && v.contains("value")) current_params[k] = v;
                }
            }
        }
        // Merge pipeline-level editable parameters (e.g. Fill Missing Data, RS Check, Satellite)
        for (auto& [k, v] : pipe.editable_parameters.items()) {
            current_params[k] = v;
        }
    }

    void start_live(uint32_t sample_rate, const std::string& base_out_dir = "") {
        if (!initialized || live_running.load() || selected_idx < 0) return;
        stop_live();

        std::time_t t = std::time(nullptr);
        char ts[32]; std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", std::localtime(&t));
        const auto& pipe = all_pipelines[selected_idx];

        std::string root = base_out_dir.empty() ? (std::string(std::getenv("HOME") ? std::getenv("HOME") : "/tmp") + "/Downloads") : base_out_dir;
        std::string out_dir = root + "/SatDump_" + pipe.id + "_" + ts;
        std::filesystem::create_directories(out_dir);
        last_output_dir = out_dir;

        // Build flat parameter map from editable_parameters
        nlohmann::json run_params;
        for (auto& [key, item] : current_params.items()) {
            if (item.is_object() && item.contains("value")) run_params[key] = item["value"];
            else run_params[key] = item;
        }
        run_params["samplerate"] = sample_rate;
        run_params["baseband_format"] = "cf32";
        run_params["buffer_size"] = 8192;

        iq_stream = std::make_shared<dsp::stream<complex_t>>();
        std::lock_guard<std::mutex> lock(pipe_mutex);
        live_pipe = std::make_unique<satdump::pipeline::LivePipeline>(pipe, run_params, out_dir);
        live_pipe->start(iq_stream, pool, false);
        ddc_phase = 0.0;
        live_running.store(true);
        status_msg = "Live: " + pipe.name;
    }

    double ddc_phase = 0.0;

    void push_iq(const float* iq_f, int num_samples, double vfo_offset_hz = 0.0, double sample_rate = 2048000.0) {
        if (!live_running.load() || !iq_stream || num_samples <= 0) return;
        int n = std::min(num_samples, static_cast<int>(dsp::STREAM_BUFFER_SIZE));
        if (std::abs(vfo_offset_hz) < 1.0) {
            for (int i = 0; i < n; ++i) {
                iq_stream->writeBuf[i] = complex_t(iq_f[2 * i], iq_f[2 * i + 1]);
            }
        } else {
            const double step = -2.0 * M_PI * vfo_offset_hz / std::max(1.0, sample_rate);
            for (int i = 0; i < n; ++i) {
                float I = iq_f[2 * i], Q = iq_f[2 * i + 1];
                float c = static_cast<float>(std::cos(ddc_phase));
                float s = static_cast<float>(std::sin(ddc_phase));
                ddc_phase += step;
                if (ddc_phase > M_PI) ddc_phase -= 2.0 * M_PI;
                else if (ddc_phase < -M_PI) ddc_phase += 2.0 * M_PI;
                iq_stream->writeBuf[i] = complex_t(I * c - Q * s, I * s + Q * c);
            }
        }
        iq_stream->swap(n);
    }

    void stop_live() {
        if (live_running.exchange(false)) {
            if (iq_stream) iq_stream->stopWriter();
            std::string cadu_file;
            satdump::pipeline::Pipeline pipe_copy;
            nlohmann::json params_copy;
            bool has_pipe = (selected_idx >= 0);
            if (has_pipe) {
                pipe_copy = all_pipelines[selected_idx];
                for (auto& [key, item] : current_params.items()) {
                    if (item.is_object() && item.contains("value")) params_copy[key] = item["value"];
                    else params_copy[key] = item;
                }
            }
            {
                std::lock_guard<std::mutex> lock(pipe_mutex);
                if (live_pipe) {
                    live_pipe->stop();
                    cadu_file = live_pipe->getOutputFile();
                    live_pipe.reset();
                }
            }
            iq_stream.reset();

            // Find the actual output file (.cadu / .soft / .frm) written in last_output_dir
            std::string out_dir = last_output_dir;
            std::string actual_file;
            if (std::filesystem::exists(out_dir)) {
                for (const auto& entry : std::filesystem::directory_iterator(out_dir)) {
                    if (entry.is_regular_file() && entry.file_size() > 0) {
                        actual_file = entry.path().string();
                        break;
                    }
                }
            }

            if (has_pipe && !actual_file.empty() && !pipe_copy.live_cfg.normal_live.empty()) {
                int last_step = pipe_copy.live_cfg.normal_live.back();
                if (last_step < static_cast<int>(pipe_copy.steps.size())) {
                    std::string next_level = pipe_copy.steps[last_step].level;
                    cadu_file = actual_file;
                    if (post_thread.joinable()) post_thread.join();
                    post_running.store(true);
                    status_msg = "Generating images from " + next_level + "...";
                    post_thread = std::thread([this, pipe_copy, params_copy, cadu_file, out_dir, next_level]() mutable {
                        try {
                            pipe_copy.run(cadu_file, out_dir, params_copy, next_level, false);
                            status_msg = "Images ready -> " + out_dir;
                        } catch (const std::exception& e) {
                            status_msg = std::string("Post-proc err: ") + e.what();
                        }
                        post_running.store(false);
                    });
                    return;
                }
            }
            status_msg = "Saved -> " + last_output_dir;
        }
    }

    void draw_live_uis() {
        if (!live_running.load()) return;
        std::lock_guard<std::mutex> lock(pipe_mutex);
        if (live_pipe) live_pipe->drawUIs();
    }

    void shutdown() {
        if (post_thread.joinable()) post_thread.join();
        stop_live();
        if (initialized) { satdump::exitSatDump(); initialized = false; }
    }

    ~SatDumpBridge() { shutdown(); }
};
