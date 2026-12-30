#include "ui_widgets.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

static bool DrawFreqWidget(const char* id, const char* title, uint64_t& freq_hz, ImU32 active_col) {
    bool changed = false;
    ImGui::PushID(id);
    ImGui::BeginGroup();
    ImGui::TextColored(ImVec4(0.65f, 0.72f, 0.82f, 1.0f), "%s", title);
    const uint64_t powers[12] = {100000000000ULL,10000000000ULL,1000000000ULL,100000000ULL,10000000ULL,1000000ULL,100000ULL,10000ULL,1000ULL,100ULL,10ULL,1ULL};
    ImGui::SetWindowFontScale(1.65f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    bool leading_zero = true;
    for (int i = 0; i < 12; ++i) {
        int digit = (freq_hz / powers[i]) % 10;
        if (digit != 0 || i >= 5) leading_zero = false;
        char buf[4]; snprintf(buf, sizeof(buf), "%d", digit);
        ImVec2 sz = ImGui::CalcTextSize(buf), pos = ImGui::GetCursorScreenPos();
        float w = sz.x + 2.0f, h = sz.y;
        ImGui::PushID(i);
        ImGui::InvisibleButton("d", ImVec2(w, h));
        if (ImGui::IsItemHovered()) {
            bool top = ImGui::GetMousePos().y < (pos.y + h * 0.5f);
            draw->AddRectFilled(top ? pos : ImVec2(pos.x, pos.y + h * 0.5f), top ? ImVec2(pos.x + w, pos.y + h * 0.5f) : ImVec2(pos.x + w, pos.y + h), IM_COL32(0, 200, 255, 85), 2.0f);
            float wh = ImGui::GetIO().MouseWheel;
            bool inc = (wh > 0.0f) || (ImGui::IsItemClicked(0) && top);
            bool dec = (wh < 0.0f) || (ImGui::IsItemClicked(0) && !top);
            if (inc && freq_hz + powers[i] <= 1766000000ULL) { freq_hz += powers[i]; changed = true; }
            if (dec && freq_hz >= powers[i]) { freq_hz -= powers[i]; changed = true; }
        }
        ImGui::PopID();
        draw->AddText(ImVec2(pos.x + 1.0f, pos.y), leading_zero ? IM_COL32(90, 100, 115, 160) : active_col, buf);
        ImGui::SameLine(0.0f, 0.0f);
        if (i == 2 || i == 5 || i == 8) {
            ImVec2 dsz = ImGui::CalcTextSize(".");
            draw->AddText(ImGui::GetCursorScreenPos(), leading_zero ? IM_COL32(90, 100, 115, 160) : IM_COL32(150, 165, 185, 220), ".");
            ImGui::Dummy(dsz); ImGui::SameLine(0.0f, 0.0f);
        }
    }
    ImGui::SetWindowFontScale(1.0f); ImGui::NewLine(); ImGui::EndGroup(); ImGui::PopID();
    return changed;
}

void RenderTopBar(AppState& state) {
    ImGui::BeginChild("TopBar", ImVec2(0, 62), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    bool active = state.sdr_active.load();
    ImGui::PushStyleColor(ImGuiCol_Button, active ? IM_COL32(190, 45, 45, 255) : IM_COL32(35, 155, 75, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? IM_COL32(220, 60, 60, 255) : IM_COL32(45, 185, 90, 255));
    ImVec2 b_pos = ImGui::GetCursorScreenPos(), b_sz(52, 44);
    if (ImGui::Button("##playpause", b_sz)) state.sdr_active.store(!active);
    ImGui::PopStyleColor(2);

    ImDrawList* bd = ImGui::GetWindowDrawList();
    ImVec2 c(b_pos.x + 26.0f, b_pos.y + 22.0f);
    if (active) bd->AddRectFilled(ImVec2(c.x - 8, c.y - 8), ImVec2(c.x + 8, c.y + 8), IM_COL32(245, 245, 245, 255), 1.5f);
    else bd->AddTriangleFilled(ImVec2(c.x - 7, c.y - 9), ImVec2(c.x - 7, c.y + 9), ImVec2(c.x + 10, c.y), IM_COL32(245, 245, 245, 255));
    ImGui::SameLine(72);

    uint64_t vfo = state.vfo_freq.load(), cf = state.center_freq.load();
    uint32_t sr = state.sample_rate.load();
    if (DrawFreqWidget("vfo", "VFO Frequency", vfo, IM_COL32(0, 235, 255, 255))) {
        state.vfo_freq.store(vfo);
        if (std::abs(static_cast<int64_t>(vfo) - static_cast<int64_t>(cf)) > static_cast<int64_t>(sr / 2) - 50000)
            state.center_freq.store(vfo);
    }
    ImGui::SameLine(385);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(1, 14));
    if (ImGui::Button("<->", ImVec2(36, 26))) {
        state.center_freq.store(vfo);
        cf = vfo;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Center SDR on VFO");
    ImGui::EndGroup();

    ImGui::SameLine(430);
    if (DrawFreqWidget("center", "Center Frequency", cf, IM_COL32(255, 220, 120, 255))) {
        state.center_freq.store(cf);
        if (std::abs(static_cast<int64_t>(vfo) - static_cast<int64_t>(cf)) > static_cast<int64_t>(sr / 2))
            state.vfo_freq.store(cf);
    }
    ImGui::SameLine(755);
    ImGui::BeginGroup();
    ImGui::TextColored(ImVec4(0.65f, 0.72f, 0.82f, 1.0f), "VFO Bandwidth");
    ImGui::SetNextItemWidth(175);
    ImGui::SliderFloat("##VFOBW", &state.vfo_bw, 2500.0f, 250000.0f, "%.0f Hz");
    state.demod.vfo_bw.store(state.vfo_bw);
    ImGui::EndGroup();

    ImGui::SameLine(945);
    ImGui::BeginGroup();
    ImGui::TextColored(ImVec4(0.65f, 0.72f, 0.82f, 1.0f), "Snap Interval");
    static int snap_idx = 0;
    const uint64_t snap_vals[] = {0, 1000, 2500, 5000, 6250, 12500, 25000, 100000};
    const char* snap_names[] = {"Off", "1 kHz", "2.5 kHz", "5 kHz", "6.25 kHz", "12.5 kHz", "25 kHz", "100 kHz"};
    ImGui::SetNextItemWidth(105);
    if (ImGui::Combo("##Snap", &snap_idx, snap_names, 8)) state.snap_hz = snap_vals[snap_idx];
    ImGui::EndGroup();
    ImGui::SameLine(ImGui::GetWindowWidth() - 95.0f);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(1, 12));
    if (ImGui::Button("Settings", ImVec2(80, 28))) state.show_settings_modal = true;

    if (state.show_settings_modal) { ImGui::OpenPopup("Application Settings"); state.show_settings_modal = false; }
    if (ImGui::BeginPopupModal("Application Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(ImVec4(0.3f, 0.85f, 1.0f, 1.0f), "Ground Station Coordinates");
        ImGui::InputDouble("Latitude (deg)", &state.settings.observer_lat, 0.01, 1.0, "%.4f");
        ImGui::InputDouble("Longitude (deg)", &state.settings.observer_lon, 0.01, 1.0, "%.4f");
        ImGui::InputDouble("Altitude (m)", &state.settings.observer_alt, 1.0, 10.0, "%.1f");
        ImGui::SliderFloat("Min Pass Elevation", &state.settings.min_pass_el, 0.0f, 60.0f, "%.0f deg");
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.3f, 0.85f, 1.0f, 1.0f), "General & SDR Defaults");
        ImGui::InputText("Output Directory", state.settings.output_dir, sizeof(state.settings.output_dir));
        ImGui::SliderFloat("Startup RF Gain", &state.settings.default_gain, 0.0f, 49.6f, "%.1f dB");
        ImGui::Checkbox("Auto-Update TLEs on Startup", &state.settings.auto_update_tles);
        ImGui::Separator();
        if (ImGui::Button("Save & Recalculate Passes", ImVec2(200, 28))) {
            state.settings.save();
            state.tracker.compute_passes(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(90, 28))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::EndGroup();
    ImGui::EndChild();

}

void RenderSidebar(AppState& state) {
    ImGui::BeginChild("Sidebar", ImVec2(285, 0), true);
    if (ImGui::CollapsingHeader("Source & Gain")) {
        static int src_idx = 0;
        const char* src_names[] = {"RTL-SDR Blog V4", "RTL-SDR (V3 / Generic)", "HackRF One", "SoapySDR (Airspy / Lime / Pluto)", "RTL-TCP (Network)", "IQ File (.wav / .raw)"};
        ImGui::Text("Input Source"); ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##InputSrc", &src_idx, src_names, 6)) state.source_type.store(src_idx);

        if (src_idx == 5) {
            static char tcp_h[128] = "127.0.0.1";
            static int tcp_p = 1234;
            ImGui::Text("Host / IP"); ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##TCPHost", tcp_h, sizeof(tcp_h), ImGuiInputTextFlags_EnterReturnsTrue)) {
                std::lock_guard<std::mutex> lock(state.file_mutex);
                state.tcp_host = tcp_h;
            }
            ImGui::Text("Port"); ImGui::SetNextItemWidth(-1);
            if (ImGui::InputInt("##TCPPort", &tcp_p, 1, 10)) {
                tcp_p = std::clamp(tcp_p, 1, 65535);
                std::lock_guard<std::mutex> lock(state.file_mutex);
                state.tcp_port = tcp_p;
            }
        }

        if (src_idx == 3) {
            static char soapy_buf[128] = "";
            ImGui::Text("Soapy Args (blank = auto)"); ImGui::SetNextItemWidth(-1);
            if (ImGui::InputTextWithHint("##SoapyArgs", "e.g. driver=airspy", soapy_buf, sizeof(soapy_buf), ImGuiInputTextFlags_EnterReturnsTrue)) {
                std::lock_guard<std::mutex> lock(state.file_mutex);
                state.soapy_args = soapy_buf;
            }
        }

        if (src_idx == 5) {
            static char file_buf[256] = ""; if (file_buf[0] == '\0') snprintf(file_buf, sizeof(file_buf), "%s/baseband.wav", state.settings.output_dir);
            ImGui::Text("IQ File Path"); ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##IQPath", file_buf, sizeof(file_buf));
            if (ImGui::Button("Load IQ File", ImVec2(-1, 24))) {
                std::lock_guard<std::mutex> lock(state.file_mutex);
                state.iq_file_path = file_buf;
                state.reload_file.store(true);
            }
            if (!state.recorder.current_filename.empty() && ImGui::SmallButton("Use Last Recording")) {
                snprintf(file_buf, sizeof(file_buf), "%s", state.recorder.current_filename.c_str());
                std::lock_guard<std::mutex> lock(state.file_mutex);
                state.iq_file_path = file_buf;
                state.reload_file.store(true);
            }
        }
        ImGui::Separator();
        static int sr_idx = 4, ppm_val = 0, off_preset = 0;
        static double offset_mhz = 0.0;
        static float gain_db = 28.0f;
        static bool agc = false, iqc = true, bt = false;

        const uint32_t rtl_sr_vals[] = {250000, 1024000, 1400000, 1800000, 2048000, 2400000};
        const char* rtl_sr_names[] = {"0.25 MSPS", "1.024 MSPS", "1.4 MSPS", "1.8 MSPS", "2.048 MSPS", "2.4 MSPS"};
        const uint32_t wide_sr_vals[] = {2048000, 3000000, 6000000, 8000000, 10000000, 20000000};
        const char* wide_sr_names[] = {"2.048 MSPS", "3.0 MSPS", "6.0 MSPS", "8.0 MSPS", "10.0 MSPS", "20.0 MSPS"};
        bool is_wide = (src_idx == 2 || src_idx == 3);
        ImGui::Text("Sample Rate"); ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##SR", &sr_idx, is_wide ? wide_sr_names : rtl_sr_names, 6)) {
            state.sample_rate.store(is_wide ? wide_sr_vals[sr_idx] : rtl_sr_vals[sr_idx]);
        }

        ImGui::Text("Frequency Correction (PPM)"); ImGui::SetNextItemWidth(-1);
        if (ImGui::InputInt("##PPM", &ppm_val, 1, 5)) { ppm_val = std::clamp(ppm_val, -200, 200); state.ppm.store(ppm_val); }

        const char* off_names[] = {"None (0 MHz)", "SpyVerter (+120 MHz)", "Ham It Up (+125 MHz)", "L-Band (-1000 MHz)", "Custom"};
        const double off_vals[] = {0.0, 120.0, 125.0, -1000.0};
        ImGui::Text("Converter Offset"); ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##OffPreset", &off_preset, off_names, 5) && off_preset < 4) {
            offset_mhz = off_vals[off_preset];
            state.freq_offset.store(static_cast<int64_t>(std::llround(offset_mhz * 1e6)));
        }
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputDouble("##OffMHz", &offset_mhz, 1.0, 10.0, "%.6f MHz")) {
            off_preset = 4; state.freq_offset.store(static_cast<int64_t>(std::llround(offset_mhz * 1e6)));
        }
        ImGui::Separator();
        if (ImGui::Checkbox("IQ Correction", &iqc)) state.iq_correction.store(iqc);
        if (ImGui::Checkbox("Bias-Tee (4.5V)", &bt)) state.bias_tee.store(bt);
        if (ImGui::Checkbox("Tuner AGC", &agc)) state.auto_gain.store(agc);
        ImGui::BeginDisabled(agc); ImGui::SetNextItemWidth(-1);
        float max_gain = (src_idx == 2) ? 62.0f : 49.6f;
        if (gain_db > max_gain) gain_db = max_gain;
        if (ImGui::SliderFloat("##Gain", &gain_db, 0.0f, max_gain, "RF Gain: %.1f dB")) state.gain_tenths.store(static_cast<int>(gain_db * 10.0f));
        ImGui::EndDisabled();
    }
    if (ImGui::CollapsingHeader("Radio")) {
        static int r_mode = 0; static float vol = 0.5f, sql_db = -100.0f; static bool mute = false;
        const char* modes[] = {"WFM", "NFM", "AM", "USB", "LSB"};
        for (int m = 0; m < 5; ++m) {
            if (m > 0) ImGui::SameLine();
            if (ImGui::RadioButton(modes[m], &r_mode, m)) {
                state.demod.mode.store(r_mode);
                state.vfo_bw = (r_mode == 0) ? 180000.0f : (r_mode == 1 ? 12500.0f : (r_mode == 2 ? 10000.0f : 2800.0f));
            }
        }
        if (ImGui::Checkbox("Mute", &mute)) state.demod.muted.store(mute);
        ImGui::SameLine(); ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##Vol", &vol, 0.0f, 1.0f, "Vol: %.2f")) state.demod.volume.store(vol);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##SQL", &sql_db, -100.0f, 0.0f, "Squelch: %.0f dB")) state.demod.squelch_db.store(sql_db);

        float sig_db = state.demod.signal_db.load(), mw = ImGui::GetContentRegionAvail().x;
        bool open = (sig_db >= sql_db) && !mute;
        ImVec2 m0 = ImGui::GetCursorScreenPos(); ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(m0, ImVec2(m0.x + mw, m0.y + 14.0f), IM_COL32(20, 24, 32, 255), 2.0f);
        dl->AddRectFilled(m0, ImVec2(m0.x + mw * std::clamp((sig_db + 100.0f) / 100.0f, 0.0f, 1.0f), m0.y + 14.0f), open ? IM_COL32(45, 200, 110, 220) : IM_COL32(210, 80, 60, 200), 2.0f);
        float sx = m0.x + mw * std::clamp((sql_db + 100.0f) / 100.0f, 0.0f, 1.0f);
        dl->AddLine(ImVec2(sx, m0.y), ImVec2(sx, m0.y + 14.0f), IM_COL32(255, 230, 80, 255), 2.0f);
        char st[32]; snprintf(st, sizeof(st), "Sig: %.1f dBFS", sig_db);
        dl->AddText(ImVec2(m0.x + 5, m0.y), IM_COL32(240, 245, 255, 230), st);
        ImGui::Dummy(ImVec2(mw, 16.0f));
        ImVec2 a0 = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(a0, ImVec2(a0.x + mw, a0.y + 10.0f), IM_COL32(20, 24, 32, 255), 2.0f);
        dl->AddRectFilled(a0, ImVec2(a0.x + mw * std::clamp(state.demod.audio_level.load(), 0.0f, 1.0f), a0.y + 10.0f), IM_COL32(0, 195, 255, 220), 2.0f);
        ImGui::Dummy(ImVec2(mw, 14.0f));

        // RDS Decoder Display (only for WFM mode)
        if (state.demod.mode.load() == 0 && state.rds_decoder) {  // WFM
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.3f, 0.85f, 1.0f, 1.0f), "RDS Decoder");
            auto rds = state.rds_decoder->get_data();
            ImGui::BeginChild("RDSInfo", ImVec2(0, 110), true);
            if (rds.valid) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::Text("Station: %s", rds.ps_name.empty() ? "---" : rds.ps_name.c_str());
                ImGui::Text("Radio Text: %s", rds.radiotext.empty() ? "---" : rds.radiotext.c_str());
                ImGui::PopTextWrapPos();
                ImGui::SameLine();
                ImGui::TextColored(rds.rds_lock ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : ImVec4(1.0f, 0.3f, 0.3f, 1.0f),
                    rds.rds_lock ? " RDS LOCK" : " SEARCHING");
                ImGui::Text("PTY: %s (%d) | PI: %04X | TP:%d TA:%d",
                    (rds.pty < 32) ? RDSDecoder::PTY_NAMES[rds.pty] : "Unknown",
                    rds.pty, rds.pi_code, rds.tp, rds.ta);
            } else {
                ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "No RDS data (tune to FM station)");
            }
            // Diagnostic status line
            ImGui::Separator();
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(rds.carrier_locked ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : ImVec4(1.0f, 0.5f, 0.3f, 1.0f),
                "Rate: %.0f kHz | In: %.4f | 57kHz: %.4f | Sync: %s | Blocks: %d | CRCerr: %d",
                256.0,  // fs_mid = 2048000/8 = 256 kHz
                rds.input_rms,
                rds.carrier_level,
                rds.rds_lock ? "LOCKED" : (rds.carrier_locked ? "SYNCING" : "SEARCH"),
                rds.blocks_decoded,
                rds.crc_errors);
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
        }

        bool arec_on = state.audio_recorder.is_recording.load();
        ImGui::PushStyleColor(ImGuiCol_Button, arec_on ? IM_COL32(200, 45, 45, 255) : IM_COL32(45, 130, 210, 255));
        if (ImGui::Button(arec_on ? "Stop Audio Rec" : "Record Audio (.wav)", ImVec2(-1, 26))) {
            if (arec_on) state.audio_recorder.stop();
            else state.audio_recorder.start(state.settings.output_dir, state.vfo_freq.load(), state.demod.mode.load());
        }
        ImGui::PopStyleColor();
        if (arec_on) {
            uint64_t nsamp = state.audio_recorder.samples_written.load();
            int secs = static_cast<int>(nsamp / 48000);
            double mb = (nsamp * sizeof(int16_t)) / (1024.0 * 1024.0);
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "REC %02d:%02d (%.2f MB)", secs / 60, secs % 60, mb);
            auto sl = state.audio_recorder.current_filename.find_last_of('/');
            ImGui::TextWrapped("%s", (sl != std::string::npos) ? state.audio_recorder.current_filename.c_str() + sl + 1 : state.audio_recorder.current_filename.c_str());
        }
    }
    if (ImGui::CollapsingHeader("FFT & Spectrum")) {
        static int fft_idx = 1, fft_fps = 60; static float smooth = 0.65f;
        const int fft_choices[] = {512, 1024, 2048, 4096, 8192};
        const char* fft_labels[] = {"512", "1024", "2048", "4096", "8192"};
        ImGui::Text("FFT Size"); ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##FFT", &fft_idx, fft_labels, 5)) state.fft_size.store(fft_choices[fft_idx]);
        ImGui::Text("FFT Framerate"); ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##FFTFPS", &fft_fps, 5, 120, "%d FPS")) state.fft_fps.store(fft_fps);
        ImGui::Text("Smoothing"); ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##Smooth", &smooth, 0.0f, 0.95f, "%.2f")) state.fft_smoothing.store(smooth);
        const char* cmap_names[] = {"Classic SDR", "Viridis", "Inferno", "Plasma", "Grayscale"};
        ImGui::Text("Colormap"); ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##Cmap", &state.colormap_idx, cmap_names, 5);
        ImGui::Text("Split Ratio"); ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##Split", &state.spec_ratio, 0.2f, 0.8f, "%.2f");

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.3f, 0.85f, 1.0f, 1.0f), "Band Plan Overlay");
        ImGui::Checkbox("Show Band Plan", &state.show_bandplan);
        if (state.show_bandplan) {
            auto plan_names = state.bandplan_mgr.get_plan_names();
            if (!plan_names.empty()) {
                ImGui::SetNextItemWidth(-1);
                if (ImGui::Combo("##BandPlan", &state.bandplan_idx, [](void* data, int idx, const char** out) {
                    auto* names = static_cast<std::vector<std::string>*>(data);
                    *out = (*names)[idx].c_str();
                    return true;
                }, &plan_names, plan_names.size())) {
                    state.bandplan_mgr.select_plan(plan_names[state.bandplan_idx]);
                }
            } else {
                ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "No band plans found in ./bandplans/");
            }
        }
    }
    if (ImGui::CollapsingHeader("Baseband Recorder")) {
        static int rec_fmt = 0;
        const char* fmt_names[] = {"IQ WAV (16-bit PCM)", "Raw IQ (8-bit u8)"};
        bool rec_on = state.recorder.is_recording.load();
        ImGui::BeginDisabled(rec_on);
        ImGui::Text("Format"); ImGui::SetNextItemWidth(-1); ImGui::Combo("##RecFmt", &rec_fmt, fmt_names, 2);
        ImGui::EndDisabled();
        ImGui::PushStyleColor(ImGuiCol_Button, rec_on ? IM_COL32(200, 45, 45, 255) : IM_COL32(45, 130, 210, 255));
        if (ImGui::Button(rec_on ? "STOP RECORDING" : "RECORD BASEBAND", ImVec2(-1, 30))) {
            if (rec_on) state.recorder.stop();
            else state.recorder.start(state.settings.output_dir, state.center_freq.load(), state.sample_rate.load(), rec_fmt);
        }
        ImGui::PopStyleColor();
        if (rec_on) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "REC: %.2f MB", state.recorder.bytes_written.load() / (1024.0 * 1024.0));
    }
        if (ImGui::CollapsingHeader("TLE Pass Predictor")) {
        state.tracker.tick_live(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt);
        if (state.tracker.auto_doppler && state.tracker.tracked_base_freq > 0) {
            uint64_t dop_f = static_cast<uint64_t>(static_cast<int64_t>(state.tracker.tracked_base_freq) + std::llround(state.tracker.live_doppler_hz));
            state.vfo_freq.store(dop_f);
        }
        bool upd = state.tracker.updating_tles.load();
        ImGui::BeginDisabled(upd);
        if (ImGui::SmallButton(upd ? "Updating..." : "Update TLEs"))
            state.tracker.update_tles_async(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Checkbox("Auto-Doppler", &state.tracker.auto_doppler);
        ImGui::Checkbox("Auto-Capture Pass (AOS -> LOS)", &state.tracker.auto_capture);

        // Auto-Capture Scheduler State Machine
        if (state.tracker.auto_capture && state.tracker.tracked_norad != 0) {
            time_t now_s = std::time(nullptr);
            if (!state.tracker.capture_active && now_s >= state.tracker.tracked_aos && now_s < state.tracker.tracked_los && state.tracker.captured_norad != state.tracker.tracked_norad) {
                state.sdr_active.store(true);
                state.tracker.auto_doppler = true;
                state.center_freq.store(state.tracker.tracked_base_freq);
                state.vfo_freq.store(state.tracker.tracked_base_freq);
                if (state.tracker.tracked_name.find("METEOR") != std::string::npos) {
                    state.satdump_bridge.select_pipeline(state.satdump_bridge.find_pipeline_index("meteor_m2-x_lrpt"));
                    state.vfo_bw = 130000.0f;
                } else if (state.tracker.tracked_name.find("NOAA") != std::string::npos) {
                    state.satdump_bridge.select_pipeline(state.satdump_bridge.find_pipeline_index("noaa_apt"));
                    state.vfo_bw = 40000.0f;
                }
                state.satdump_bridge.start_live(state.sample_rate.load(), state.settings.output_dir);
                state.tracker.capture_active = true;
                state.tracker.captured_norad = state.tracker.tracked_norad;
            } else if (state.tracker.capture_active && now_s >= state.tracker.tracked_los) {
                state.satdump_bridge.stop_live();
                state.tracker.capture_active = false;
                state.tracker.compute_passes(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);
            }
            if (state.tracker.capture_active) {
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "[AUTO-CAPTURE ACTIVE]");
            } else {
                ImGui::TextColored(ImVec4(0.35f, 0.9f, 1.0f, 1.0f), "[ARMED FOR NEXT AOS]");
            }
        } else if (state.tracker.capture_active) {
            state.satdump_bridge.stop_live();
            state.tracker.capture_active = false;
        }
        if (state.tracker.tracked_norad != 0) {
            ImGui::TextColored(ImVec4(0.2f, 0.95f, 0.35f, 1.0f), "%s", state.tracker.tracked_name.c_str());
            ImGui::Text("Az: %.1f  El: %.1f  Dop: %+.0f Hz", state.tracker.live_az_deg, state.tracker.live_el_deg, state.tracker.live_doppler_hz);

            // SatDump-style Polar Radar Sky Plot
            float rw = ImGui::GetContentRegionAvail().x, rh = 195.0f;
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(r0, ImVec2(r0.x + rw, r0.y + rh), IM_COL32(10, 14, 18, 255), 4.0f);

            ImVec2 ctr(r0.x + rw * 0.5f, r0.y + (rh - 18.0f) * 0.5f);
            float rad = std::min(rw, rh - 22.0f) * 0.44f;
            ImU32 grid_col = IM_COL32(35, 195, 55, 190);

            dl->AddCircle(ctr, rad, grid_col, 64, 1.5f);
            dl->AddCircle(ctr, rad * (2.0f / 3.0f), grid_col, 64, 1.0f);
            dl->AddCircle(ctr, rad * (1.0f / 3.0f), grid_col, 64, 1.0f);
            dl->AddLine(ImVec2(ctr.x - rad, ctr.y), ImVec2(ctr.x + rad, ctr.y), grid_col, 1.0f);
            dl->AddLine(ImVec2(ctr.x, ctr.y - rad), ImVec2(ctr.x, ctr.y + rad), grid_col, 1.0f);

            auto az_el_to_xy = [&](float az_deg, float el_deg) {
                float r_norm = std::clamp((90.0f - el_deg) / 90.0f, 0.0f, 1.0f);
                float a_rad = (az_deg - 90.0f) * (static_cast<float>(M_PI) / 180.0f);
                return ImVec2(ctr.x + std::cos(a_rad) * rad * r_norm, ctr.y + std::sin(a_rad) * rad * r_norm);
            };

            // Draw pass trajectory arc
            if (state.tracker.tracked_arc.size() > 1) {
                std::vector<ImVec2> arc_pts;
                arc_pts.reserve(state.tracker.tracked_arc.size());
                for (const auto& pt : state.tracker.tracked_arc) arc_pts.push_back(az_el_to_xy(pt.az_deg, pt.el_deg));
                dl->AddPolyline(arc_pts.data(), static_cast<int>(arc_pts.size()), IM_COL32(45, 220, 75, 230), 0, 2.0f);
                dl->AddCircleFilled(arc_pts.front(), 3.5f, IM_COL32(80, 220, 255, 255)); // AOS marker
            }

            // Draw live satellite position dot (clamped to horizon ring when below 0 deg)
            ImVec2 sat_xy = az_el_to_xy(state.tracker.live_az_deg, std::max(0.0f, state.tracker.live_el_deg));
            dl->AddCircleFilled(sat_xy, 5.0f, IM_COL32(245, 55, 55, 255));

            // AOS / LOS countdown footer
            time_t now_t = std::time(nullptr);
            char cd_buf[48];
            if (now_t < state.tracker.tracked_aos) {
                int rem = static_cast<int>(state.tracker.tracked_aos - now_t);
                snprintf(cd_buf, sizeof(cd_buf), "AOS in %02d:%02d:%02d", rem / 3600, (rem % 3600) / 60, rem % 60);
            } else if (now_t <= state.tracker.tracked_los) {
                int rem = static_cast<int>(state.tracker.tracked_los - now_t);
                snprintf(cd_buf, sizeof(cd_buf), "LOS in %02d:%02d", rem / 60, rem % 60);
            } else {
                snprintf(cd_buf, sizeof(cd_buf), "Pass Complete");
            }
            dl->AddText(ImVec2(r0.x + 6, r0.y + rh - 17.0f), IM_COL32(45, 220, 75, 255), cd_buf);
            ImGui::Dummy(ImVec2(rw, rh + 2.0f));
        }
        ImGui::BeginChild("PassList", ImVec2(0, 115), true);
        std::lock_guard<std::mutex> lock(state.tracker.mtx);
        time_t now = std::time(nullptr);
        for (size_t i = 0; i < state.tracker.upcoming_passes.size(); ++i) {
            const auto& p = state.tracker.upcoming_passes[i];
            int mins = static_cast<int>((p.aos_time - now) / 60);
            char lbl[128];
            if (mins <= 0) snprintf(lbl, sizeof(lbl), "[LIVE] %s (Max %.0f deg)", p.name.c_str(), p.max_el_deg);
            else snprintf(lbl, sizeof(lbl), "in %dh %02dm | %s (%.0f deg)", mins / 60, mins % 60, p.name.c_str(), p.max_el_deg);
            if (ImGui::Selectable(lbl, p.norad == state.tracker.tracked_norad)) {
                state.tracker.select_target(p, state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt);
                state.center_freq.store(p.downlink_hz);
                state.vfo_freq.store(p.downlink_hz);
                if (p.name.find("METEOR") != std::string::npos) {
                    state.satdump_bridge.select_pipeline(state.satdump_bridge.find_pipeline_index("meteor_m2-x_lrpt"));
                    state.vfo_bw = 130000.0f;
                } else if (p.name.find("NOAA") != std::string::npos) {
                    state.satdump_bridge.select_pipeline(state.satdump_bridge.find_pipeline_index("noaa_apt"));
                    state.vfo_bw = 40000.0f;
                } else if (p.name.find("ISS") != std::string::npos) {
                    state.satdump_bridge.select_pipeline(state.satdump_bridge.find_pipeline_index("iss_sstv"));
                    state.vfo_bw = 15000.0f;
                }
            }
        }
        ImGui::EndChild();
    }

    if (ImGui::CollapsingHeader("Processing (SatDump)")) {
        static char filter[64] = "";
        bool running = state.satdump_bridge.live_running.load();
        ImGui::BeginDisabled(running);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##PipeFilter", "Search pipeline (meteor, noaa)...", filter, sizeof(filter));

        std::string f_low = filter;
        std::transform(f_low.begin(), f_low.end(), f_low.begin(), ::tolower);

        ImGui::BeginChild("PipeList", ImVec2(0, 125), true);
        for (int i = 0; i < (int)state.satdump_bridge.all_pipelines.size(); ++i) {
            const auto& p = state.satdump_bridge.all_pipelines[i];
            std::string n_low = p.name + " " + p.id;
            std::transform(n_low.begin(), n_low.end(), n_low.begin(), ::tolower);
            if (!f_low.empty() && n_low.find(f_low) == std::string::npos) continue;
            if (ImGui::Selectable(p.name.c_str(), i == state.satdump_bridge.selected_idx))
                state.satdump_bridge.select_pipeline(i);
        }
        ImGui::EndChild();
        if (state.satdump_bridge.selected_idx >= 0) {
            for (auto& [key, item] : state.satdump_bridge.current_params.items()) {
                if (!item.is_object() || !item.contains("type") || !item.contains("value")) continue;
                std::string ptype = item["type"].get<std::string>();
                std::string pname = item.value("name", key);
                ImGui::PushID(key.c_str());
                if (ptype == "bool") {
                    bool v = item["value"].get<bool>();
                    if (ImGui::Checkbox(pname.c_str(), &v)) item["value"] = v;
                } else if (ptype == "int") {
                    int v = item["value"].get<int>(); ImGui::SetNextItemWidth(115);
                    if (ImGui::InputInt(pname.c_str(), &v)) item["value"] = v;
                } else if (ptype == "float" || ptype == "double") {
                    double v = item["value"].get<double>(); ImGui::SetNextItemWidth(115);
                    if (ImGui::InputDouble(pname.c_str(), &v, 0.0, 0.0, "%.1f")) item["value"] = v;
                } else if (ptype == "options" && item.contains("options")) {
                    std::string cur = item["value"].get<std::string>(); ImGui::SetNextItemWidth(115);
                    if (ImGui::BeginCombo(pname.c_str(), cur.c_str())) {
                        for (auto& opt : item["options"]) {
                            std::string os = opt.get<std::string>();
                            if (ImGui::Selectable(os.c_str(), os == cur)) item["value"] = os;
                        }
                        ImGui::EndCombo();
                    }
                }
                ImGui::PopID();
            }

            const auto& preset = state.satdump_bridge.all_pipelines[state.satdump_bridge.selected_idx].preset;
            if (preset.exists && !preset.frequencies.empty()) {
                int f_idx = std::clamp(state.satdump_bridge.selected_freq_idx, 0, (int)preset.frequencies.size() - 1);
                ImGui::SetNextItemWidth(155);
                if (ImGui::BeginCombo("Freq", preset.frequencies[f_idx].first.c_str())) {
                    for (int k = 0; k < (int)preset.frequencies.size(); ++k) {
                        if (ImGui::Selectable(preset.frequencies[k].first.c_str(), k == f_idx)) {
                            state.satdump_bridge.selected_freq_idx = k;
                            state.center_freq.store(preset.frequencies[k].second);
                            state.vfo_freq.store(preset.frequencies[k].second);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Tune")) {
                    state.center_freq.store(preset.frequencies[f_idx].second);
                    state.vfo_freq.store(preset.frequencies[f_idx].second);
                }
            }
        }
        ImGui::EndDisabled();

        ImGui::PushStyleColor(ImGuiCol_Button, running ? IM_COL32(200, 45, 45, 255) : IM_COL32(45, 130, 210, 255));
        if (ImGui::Button(running ? "Stop" : "Start", ImVec2(-1, 28))) {
            if (running) state.satdump_bridge.stop_live();
            else state.satdump_bridge.start_live(state.sample_rate.load(), state.settings.output_dir);
        }
        ImGui::PopStyleColor();
        ImGui::TextWrapped("%s", state.satdump_bridge.status_msg.c_str());
    }

    if (ImGui::CollapsingHeader("Frequency Manager")) {
        static char bm_name[64] = "New Station";
        ImGui::SetNextItemWidth(175);
        ImGui::InputText("##BMName", bm_name, sizeof(bm_name));
        ImGui::SameLine();
        if (ImGui::Button("Save", ImVec2(-1, 0))) {
            state.bookmarks.add(bm_name, state.vfo_freq.load(), state.demod.mode.load(), state.vfo_bw);
        }

        ImGui::BeginChild("BMList", ImVec2(0, 155), true);
        int del_idx = -1;
        for (size_t i = 0; i < state.bookmarks.items.size(); ++i) {
            const auto& b = state.bookmarks.items[i];
            ImGui::PushID(static_cast<int>(i));
            char label[96];
            snprintf(label, sizeof(label), "%s (%.3f MHz)", b.name.c_str(), b.freq_hz / 1e6);
            if (ImGui::Selectable(label, false, 0, ImVec2(ImGui::GetContentRegionAvail().x - 24, 0))) {
                state.vfo_freq.store(b.freq_hz); state.center_freq.store(b.freq_hz); state.demod.mode.store(b.mode); state.vfo_bw = b.bw_hz; state.demod.vfo_bw.store(b.bw_hz);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) del_idx = static_cast<int>(i);
            ImGui::PopID();
        }
        if (del_idx >= 0) state.bookmarks.remove(static_cast<size_t>(del_idx));
        ImGui::EndChild();
    }


    ImGui::EndChild();
}

void RenderMainView(AppState& state, GLuint wf_tex, const std::vector<float>& local_spec) {
    float right_bar_w = 52.0f;
    ImGui::BeginChild("MainView", ImVec2(ImGui::GetContentRegionAvail().x - right_bar_w - 4.0f, 0), false);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    bool show_live = state.satdump_bridge.live_running.load();
    float live_panel_h = show_live ? 215.0f : 0.0f;
    float usable_h = std::max(120.0f, avail.y - live_panel_h - (show_live ? 6.0f : 0.0f));
    float spec_h = usable_h * state.spec_ratio, axis_h = 22.0f, wf_h = usable_h - spec_h - axis_h - 6.0f;
    ImVec2 p0 = ImGui::GetCursorScreenPos(), p1 = ImVec2(p0.x + avail.x, p0.y + spec_h);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p0, p1, IM_COL32(14, 18, 26, 255));

    uint64_t cf = state.center_freq.load(), vfo = state.vfo_freq.load();
    uint32_t sr = state.sample_rate.load();
    double full_start = static_cast<double>(cf) - sr / 2.0;

    // Compute visible normalized span [u0, u1] centered on VFO when zoomed
    float zoom = std::clamp(state.zoom_factor, 1.0f, 16.0f);
    float span_u = 1.0f / zoom;
    float vfo_u = std::clamp(static_cast<float>((static_cast<double>(vfo) - full_start) / sr), 0.0f, 1.0f);
    float u0 = std::clamp(vfo_u - span_u * 0.5f, 0.0f, 1.0f - span_u);
    float u1 = u0 + span_u;
    double vis_start = full_start + u0 * sr;
    double vis_span = span_u * sr;

    int n_bins = static_cast<int>(local_spec.size());
    if (n_bins > 1) {
        int b0 = std::clamp(static_cast<int>(u0 * (n_bins - 1)), 0, n_bins - 1);
        int b1 = std::clamp(static_cast<int>(std::ceil(u1 * (n_bins - 1))), b0 + 1, n_bins - 1);
        int count = b1 - b0 + 1;
        std::vector<ImVec2> pts(count);
        for (int k = 0; k < count; ++k) {
            int i = b0 + k;
            float bin_u = static_cast<float>(i) / (n_bins - 1);
            float x = p0.x + ((bin_u - u0) / span_u) * avail.x;
            float norm = std::clamp((local_spec[i] - state.min_db) / (state.max_db - state.min_db), 0.0f, 1.0f);
            pts[k] = ImVec2(x, p1.y - norm * spec_h);
            draw->AddLine(pts[k], ImVec2(x, p1.y), IM_COL32(0, 180, 255, 45));
        }
        draw->AddPolyline(pts.data(), count, IM_COL32(0, 230, 255, 255), 0, 1.5f);
    }
    draw->AddRect(p0, p1, IM_COL32(60, 75, 95, 255));

    ImGui::Dummy(ImVec2(avail.x, spec_h));

    // Band Plan Strip: thin horizontal bar at bottom of spectrum, above frequency axis
    // Height: 18px, drawn in the gap between spectrum and axis
    ImVec2 bp0 = ImGui::GetCursorScreenPos();
    float bp_h = 18.0f;
    ImVec2 bp1 = ImVec2(bp0.x + avail.x, bp0.y + bp_h);
    ImGui::Dummy(ImVec2(avail.x, bp_h));

    // Draw band plan in the bottom strip
    if (state.show_bandplan) {
        auto entries = state.bandplan_mgr.get_entries_in_range(static_cast<uint64_t>(vis_start), static_cast<uint64_t>(vis_start + vis_span));
        for (const auto& entry : entries) {
            double entry_start = std::max(static_cast<double>(entry.start_hz), vis_start);
            double entry_end = std::min(static_cast<double>(entry.end_hz), vis_start + vis_span);
            if (entry_end <= entry_start) continue;

            float x0 = bp0.x + static_cast<float>((entry_start - vis_start) / vis_span) * avail.x;
            float x1 = bp0.x + static_cast<float>((entry_end - vis_start) / vis_span) * avail.x;
            if (x1 <= x0) continue;

            // Ensure minimum visible width for narrow bands
            if (x1 - x0 < 12.0f) {
                float center = (x0 + x1) * 0.5f;
                x0 = center - 6.0f;
                x1 = center + 6.0f;
            }

            uint32_t color = entry.color;
            uint32_t trans_color = (color & 0x00FFFFFF) | 0xA0000000;  // ~63% alpha - more visible
            uint32_t label_color = 0xFFFFFFFF;  // Pure white for best contrast
            uint32_t border_color = (color & 0x00FFFFFF) | 0xFF000000;  // Opaque border

            // Draw band bar (full strip height)
            draw->AddRectFilled(ImVec2(x0, bp0.y), ImVec2(x1, bp1.y), trans_color);
            draw->AddRect(ImVec2(x0, bp0.y), ImVec2(x1, bp1.y), border_color, 0.0f, 0, 1.0f);

            // Draw label centered horizontally in the visible portion of the bar
            char label[64];
            snprintf(label, sizeof(label), "%s", entry.name.c_str());
            float tw = ImGui::CalcTextSize(label).x;
            float label_x = std::clamp((x0 + x1 - tw) * 0.5f, bp0.x + 2.0f, bp1.x - tw - 2.0f);
            // Vertical center in 18px strip
            float label_y = bp0.y + (bp_h - ImGui::GetTextLineHeight()) * 0.5f;
            draw->AddText(ImVec2(label_x, label_y), label_color, label);
        }
    }

    ImVec2 ax0 = ImGui::GetCursorScreenPos(), ax1 = ImVec2(ax0.x + avail.x, ax0.y + axis_h);
    draw->AddRectFilled(ax0, ax1, IM_COL32(22, 26, 36, 255));
    draw->PushClipRect(ax0, ax1, true);

    // Pick a clean round major tick step (~8-10 ticks across visible span)
    double raw_step = vis_span / 8.0;
    double mag = std::pow(10.0, std::floor(std::log10(std::max(1.0, raw_step))));
    double norm_s = raw_step / mag;
    double step_hz = (norm_s < 1.5 ? 1.0 : (norm_s < 3.5 ? 2.5 : (norm_s < 7.5 ? 5.0 : 10.0))) * mag;
    double minor_hz = step_hz / 5.0;

    double first_minor = std::floor(vis_start / minor_hz) * minor_hz;
    for (double f = first_minor; f <= vis_start + vis_span + step_hz; f += minor_hz) {
        float x = ax0.x + static_cast<float>((f - vis_start) / vis_span) * avail.x;
        bool is_major = std::abs(std::remainder(f, step_hz)) < (minor_hz * 0.1);
        draw->AddLine(ImVec2(x, ax0.y), ImVec2(x, ax0.y + (is_major ? 7.0f : 4.0f)), IM_COL32(190, 205, 225, is_major ? 230 : 110));
        if (is_major) {
            char f_str[24];
            if (step_hz >= 100000.0) snprintf(f_str, sizeof(f_str), "%.2f MHz", f / 1e6);
            else snprintf(f_str, sizeof(f_str), "%.3f MHz", f / 1e6);
            float tw = ImGui::CalcTextSize(f_str).x;
            if (x - tw * 0.5f >= ax0.x + 2.0f && x + tw * 0.5f <= ax0.x + avail.x - 2.0f)
                draw->AddText(ImVec2(x - tw * 0.5f, ax0.y + 6.0f), IM_COL32(215, 225, 240, 255), f_str);
        }
    }
    draw->PopClipRect();
    ImGui::Dummy(ImVec2(avail.x, axis_h));

    // Band plan strip position (drawn between spectrum and axis)
    // bp0, bp_h, bp1 already defined above at line ~628
    ImVec2 wf0 = ImGui::GetCursorScreenPos();
    if (wf_h > 10.0f) ImGui::Image((ImTextureID)(intptr_t)wf_tex, ImVec2(avail.x, wf_h), ImVec2(u0, 0.0f), ImVec2(u1, 1.0f));
    ImVec2 wf1 = ImVec2(wf0.x + avail.x, wf0.y + std::max(0.0f, wf_h));

    static int drag_mode = 0; // 1=move VFO, 2=resize BW, 3=pan Center Freq on axis bar
    static float last_drag_x = 0.0f;
    float vfo_frac = static_cast<float>((static_cast<double>(vfo) - vis_start) / vis_span);
    float vfo_x = p0.x + vfo_frac * avail.x, half_w = ((state.vfo_bw / vis_span) * avail.x) * 0.5f;
    ImVec2 mouse = ImGui::GetMousePos();

    bool in_axis = (mouse.x >= ax0.x && mouse.x <= ax1.x && mouse.y >= ax0.y && mouse.y <= ax1.y);
    bool in_spectrum = (mouse.x >= p0.x && mouse.x <= p1.x && mouse.y >= p0.y && mouse.y <= p1.y);
    bool in_bandplan_strip = (mouse.x >= bp0.x && mouse.x <= bp1.x && mouse.y >= bp0.y && mouse.y <= bp1.y);
    bool in_waterfall = (mouse.x >= wf0.x && mouse.x <= wf1.x && mouse.y >= wf0.y && mouse.y <= wf1.y);
    bool near_edge = (in_spectrum || in_waterfall) && (std::abs(mouse.x - (vfo_x - half_w)) < 6.0f || std::abs(mouse.x - (vfo_x + half_w)) < 6.0f);

    // Check for band plan bar click (only in bottom strip, not during drag)
    bool bandplan_clicked = false;
    BandPlanEntry clicked_entry{};
    if (state.show_bandplan && in_bandplan_strip && !near_edge && drag_mode == 0) {
        auto entries = state.bandplan_mgr.get_entries_in_range(static_cast<uint64_t>(vis_start), static_cast<uint64_t>(vis_start + vis_span));
        for (const auto& entry : entries) {
            double entry_start = std::max(static_cast<double>(entry.start_hz), vis_start);
            double entry_end = std::min(static_cast<double>(entry.end_hz), vis_start + vis_span);
            if (entry_end <= entry_start) continue;
            float x0 = bp0.x + static_cast<float>((entry_start - vis_start) / vis_span) * avail.x;
            float x1 = bp0.x + static_cast<float>((entry_end - vis_start) / vis_span) * avail.x;
            if (mouse.x >= x0 && mouse.x <= x1) {
                bandplan_clicked = true;
                clicked_entry = entry;
                break;
            }
        }
    }

    // Mouse cursor: resize on axis, VFO edges, or active drag
    if (in_axis || near_edge || drag_mode == 2 || drag_mode == 3) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    // Band plan strip gets pointing hand when hovered
    else if (in_bandplan_strip && state.show_bandplan) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    if (ImGui::IsMouseClicked(0)) {
        // VFO interactions ALWAYS take priority
        // 1. Axis bar -> pan center freq
        if (in_axis) { drag_mode = 3; last_drag_x = mouse.x; }
        // 2. VFO edges -> resize bandwidth
        else if (near_edge) { drag_mode = 2; }
        // 3. Spectrum area -> move VFO (click anywhere on spectrum)
        else if (in_spectrum) { drag_mode = 1; }
        // 4. Waterfall -> move VFO
        else if (in_waterfall) { drag_mode = 1; }
        // 5. Band plan strip (only if not in VFO zone)
        else if (bandplan_clicked) {
            uint64_t center_freq = (clicked_entry.start_hz + clicked_entry.end_hz) / 2;
            state.center_freq.store(center_freq);
            state.vfo_freq.store(center_freq);
            if (clicked_entry.mode == "WFM") state.demod.mode.store(0);
            else if (clicked_entry.mode == "NFM") state.demod.mode.store(1);
            else if (clicked_entry.mode == "AM") state.demod.mode.store(2);
            else if (clicked_entry.mode == "USB") state.demod.mode.store(3);
            else if (clicked_entry.mode == "LSB") state.demod.mode.store(4);
            if (state.rds_decoder) state.rds_decoder->reset();
        }
    }
    if (!ImGui::IsMouseDown(0)) drag_mode = 0;

    if (drag_mode == 1) {
        uint64_t raw_f = static_cast<uint64_t>(vis_start + std::clamp((mouse.x - p0.x) / avail.x, 0.0f, 1.0f) * vis_span);
        if (state.snap_hz > 0) raw_f = ((raw_f + state.snap_hz / 2) / state.snap_hz) * state.snap_hz;
        vfo = raw_f; state.vfo_freq.store(vfo);
    } else if (drag_mode == 2) {
        state.vfo_bw = std::clamp((std::abs(mouse.x - vfo_x) / avail.x * static_cast<float>(vis_span)) * 2.0f, 2500.0f, 250000.0f);
    } else if (drag_mode == 3) {
        float dx = mouse.x - last_drag_x;
        last_drag_x = mouse.x;
        int64_t delta_hz = static_cast<int64_t>(std::llround(-(dx / avail.x) * vis_span));
        if (delta_hz != 0) {
            int64_t new_cf = std::clamp<int64_t>(static_cast<int64_t>(cf) + delta_hz, 0LL, 1766000000LL);
            int64_t actual_delta = new_cf - static_cast<int64_t>(cf);
            cf = static_cast<uint64_t>(new_cf);
            state.center_freq.store(cf);

            static double bin_accum = 0.0;
            int fft_w = static_cast<int>(local_spec.size());
            bin_accum += (-static_cast<double>(actual_delta) / sr) * fft_w;
            int whole_bins = static_cast<int>(std::trunc(bin_accum));
            if (whole_bins != 0) {
                bin_accum -= whole_bins;
                std::lock_guard<std::mutex> lock(state.fft_mutex);
                state.wf_shift_bins += whole_bins;
                int sw = static_cast<int>(state.spectrum_db.size());
                int sh = std::clamp(whole_bins, -sw, sw);
                if (sh > 0) {
                    std::move_backward(state.spectrum_db.begin(), state.spectrum_db.end() - sh, state.spectrum_db.end());
                    std::fill(state.spectrum_db.begin(), state.spectrum_db.begin() + sh, state.min_db);
                } else if (sh < 0) {
                    int ash = -sh;
                    std::move(state.spectrum_db.begin() + ash, state.spectrum_db.end(), state.spectrum_db.begin());
                    std::fill(state.spectrum_db.end() - ash, state.spectrum_db.end(), state.min_db);
                }
            }
            // Keep VFO inside the active sample rate span while panning
            int64_t min_vfo = std::max<int64_t>(0LL, new_cf - static_cast<int64_t>(sr / 2));
            int64_t max_vfo = new_cf + static_cast<int64_t>(sr / 2);
            if (static_cast<int64_t>(vfo) < min_vfo || static_cast<int64_t>(vfo) > max_vfo) {
                vfo = static_cast<uint64_t>(std::clamp<int64_t>(static_cast<int64_t>(vfo), min_vfo, max_vfo));
                state.vfo_freq.store(vfo);
            }
            full_start = static_cast<double>(cf) - sr / 2.0;
            vis_start = full_start + u0 * sr;
        }
    }

    vfo_frac = static_cast<float>((static_cast<double>(vfo) - vis_start) / vis_span);
    vfo_x = p0.x + vfo_frac * avail.x; half_w = ((state.vfo_bw / vis_span) * avail.x) * 0.5f;
    if (vfo_frac >= -0.1f && vfo_frac <= 1.1f) {
        draw->AddRectFilled(ImVec2(vfo_x - half_w, p0.y), ImVec2(vfo_x + half_w, wf1.y), IM_COL32(255, 60, 60, 45));
        draw->AddLine(ImVec2(vfo_x - half_w, p0.y), ImVec2(vfo_x - half_w, wf1.y), IM_COL32(255, 90, 90, 120), 1.0f);
        draw->AddLine(ImVec2(vfo_x + half_w, p0.y), ImVec2(vfo_x + half_w, wf1.y), IM_COL32(255, 90, 90, 120), 1.0f);
        draw->AddLine(ImVec2(vfo_x, p0.y), ImVec2(vfo_x, wf1.y), IM_COL32(255, 70, 70, 230), 1.5f);
    }

    if (show_live) {
        ImVec2 dock_p0 = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(avail.x, live_panel_h));
        state.satdump_bridge.draw_live_uis();

        // Collect all floating SatDump module windows and tile them side-by-side at the bottom
        std::vector<ImGuiWindow*> mod_wins;
        for (ImGuiWindow* win : ImGui::GetCurrentContext()->Windows) {
            if (!win || !win->WasActive || win->ParentWindow != nullptr) continue;
            std::string nm = win->Name;
            if (nm == "Root" || nm.rfind("Debug", 0) == 0) continue;
            mod_wins.push_back(win);
        }
        if (!mod_wins.empty()) {
            float card_w = (avail.x - (mod_wins.size() - 1) * 6.0f) / mod_wins.size();
            for (size_t m = 0; m < mod_wins.size(); ++m) {
                ImGui::SetWindowPos(mod_wins[m], ImVec2(dock_p0.x + m * (card_w + 6.0f), dock_p0.y), ImGuiCond_Always);
                ImGui::SetWindowSize(mod_wins[m], ImVec2(card_w, live_panel_h), ImGuiCond_Always);
            }
        }
    }
    ImGui::EndChild();    ImGui::SameLine();

    // --- RIGHT EDGE VERTICAL TOOLBAR (ZOOM / MAX / MIN) ---
    ImGui::BeginChild("RightSliders", ImVec2(right_bar_w, 0), true, ImGuiWindowFlags_NoScrollbar);
    float total_h = ImGui::GetContentRegionAvail().y;
    float slider_h = std::max(40.0f, (total_h - 84.0f) / 3.0f);
    float sw = ImGui::GetContentRegionAvail().x;

    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (sw - ImGui::CalcTextSize("ZOOM").x) * 0.5f);
    ImGui::Text("ZOOM");
    ImGui::VSliderFloat("##VZoom", ImVec2(sw, slider_h), &state.zoom_factor, 1.0f, 16.0f, "%.1fx");

    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (sw - ImGui::CalcTextSize("MAX").x) * 0.5f);
    ImGui::Text("MAX");
    ImGui::VSliderFloat("##VMax", ImVec2(sw, slider_h), &state.max_db, -60.0f, 10.0f, "%.0f");

    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (sw - ImGui::CalcTextSize("MIN").x) * 0.5f);
    ImGui::Text("MIN");
    ImGui::VSliderFloat("##VMin", ImVec2(sw, slider_h), &state.min_db, -120.0f, -20.0f, "%.0f");

    if (state.min_db >= state.max_db - 5.0f) state.min_db = state.max_db - 5.0f;
    ImGui::EndChild();
}
