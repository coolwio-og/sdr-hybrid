#include <filesystem>
#include <thread>
#include <algorithm>
#include <sstream>
#include <random>
#include <gl3w/gl3w.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include "app_state.hpp"
#include "sdr_device.hpp"
#include "ui_widgets.hpp"
#include "ctl_server.hpp"
#include "rds_decoder.hpp"

// RDS CRC computation (same as in rds_decoder)
static uint16_t compute_rds_crc(uint32_t data16) {
    // RDS uses shortened (26,16) cyclic code
    // Generator polynomial: g(x) = x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1 = 0x5B9
    uint32_t remainder = data16 << 10;
    const uint32_t gen = 0x5B9;
    for (int i = 25; i >= 10; --i) {
        if (remainder & (1u << i)) {
            remainder ^= (gen << (i - 10));
        }
    }
    return static_cast<uint16_t>(remainder & 0x3FF);
}

// Offset words per EN 50067
static constexpr uint16_t OFFSET_A = 0x0FC;
static constexpr uint16_t OFFSET_B = 0x198;
static constexpr uint16_t OFFSET_C = 0x168;
static constexpr uint16_t OFFSET_D = 0x1B4;
static constexpr uint16_t OFFSET_E = 0x000;

// Build 26-bit RDS block: 16 data bits + 10 check bits (CRC ^ offset)
static uint32_t make_block(uint16_t data, uint16_t offset) {
    uint16_t crc = compute_rds_crc(data);
    uint16_t check = crc ^ offset;
    return (static_cast<uint32_t>(data) << 10) | check;
}

// Generate test RDS signal: FM multiplex baseband at 256 kHz with 57 kHz biphase RDS
// Returns number of samples generated
static int generate_test_rds_signal(float* out, int max_samples, double fs = 256000.0) {
    const double f_subcarrier = 57000.0;  // 57 kHz RDS subcarrier
    const double baud_rate = 1187.5;       // RDS baud rate
    const double half_baud = 2375.0;       // Manchester half-bit rate
    
    // Build proper RDS blocks with correct CRC+offset
    // PI code for ZM Wellington: 0x5A4D ("ZM")
    // Group 0A: PS "ZM      " = 'Z'(0x5A), 'M'(0x4D), ' '(0x20), ' '(0x20), ' '(0x20), ' '(0x20), ' '(0x20), ' '(0x20)
    // Address 0: 'Z','M'; Address 1: ' ',' '; Address 2: ' ',' '; Address 3: ' ',' '
    
    // Block 1: PI code = 0x5A4D, Offset A
    // Block 2: Group 0A (0x0A00), ver=0, addr=0, TP=0, PTY=0x11 (Pop Music), Offset B
    // Block 3: Address 0: 'Z'=0x5A, 'M'=0x4D, Offset C
    // Block 4: Address 0: ' '=0x20, ' '=0x20, Offset D
    
    uint32_t test_blocks[13];
    test_blocks[0] = make_block(0x5A4D, OFFSET_A);                              // Block 1: PI
    test_blocks[1] = make_block(0x0A00, OFFSET_B);                              // Block 2: Group 0A, addr=0
    test_blocks[2] = make_block(0x5A4D, OFFSET_C);                              // Block 3: PS addr 0
    test_blocks[3] = make_block(0x2020, OFFSET_D);                              // Block 4: PS addr 0
    test_blocks[4] = make_block(0x0A01, OFFSET_B);                              // Block 2: Group 0A, addr=1
    test_blocks[5] = make_block(0x2020, OFFSET_C);                              // Block 3: PS addr 1
    test_blocks[6] = make_block(0x2020, OFFSET_D);                              // Block 4: PS addr 1
    test_blocks[7] = make_block(0x0A02, OFFSET_B);                              // Block 2: Group 0A, addr=2
    test_blocks[8] = make_block(0x2020, OFFSET_C);                              // Block 3: PS addr 2
    test_blocks[9] = make_block(0x2020, OFFSET_D);                              // Block 4: PS addr 2
    test_blocks[10] = make_block(0x0A03, OFFSET_B);                             // Block 2: Group 0A, addr=3
    test_blocks[11] = make_block(0x2020, OFFSET_C);                             // Block 3: PS addr 3
    test_blocks[12] = make_block(0x2020, OFFSET_D);                             // Block 4: PS addr 3
    
    const int num_blocks = 13;
    
    // Manchester encode each block (26 bits -> 52 half-bits)
    // Biphase mark (differential Manchester): 0 = transition at start, 1 = no transition
    std::vector<int> half_bits;
    half_bits.reserve(num_blocks * 26 * 2);
    
    int prev_half_bit = 0;
    for (int b = 0; b < num_blocks; ++b) {
        uint32_t block = test_blocks[b];
        // Send 26 bits MSB first
        for (int i = 25; i >= 0; --i) {
            int bit = (block >> i) & 1;
            // Biphase mark: 0 = transition at start of bit, 1 = no transition
            int hb0 = prev_half_bit ^ (bit == 0 ? 1 : 0);
            int hb1 = hb0 ^ 1;  // Always transition in middle
            half_bits.push_back(hb0);
            half_bits.push_back(hb1);
            prev_half_bit = hb1;
        }
    }
    
    // Generate baseband signal at fs
    double samples_per_halfbit = fs / half_baud;
    double carrier_phase = 0.0;
    double carrier_inc = 2.0 * M_PI * f_subcarrier / fs;
    
    int half_bit_idx = 0;
    double next_halfbit_sample = samples_per_halfbit;
    
    int generated = 0;
    std::normal_distribution<float> noise_dist(0.0f, 0.01f);
    std::mt19937 rng(42);
    
    for (int i = 0; i < max_samples && half_bit_idx < (int)half_bits.size(); ++i) {
        if (i >= next_halfbit_sample) {
            half_bit_idx++;
            next_halfbit_sample += samples_per_halfbit;
        }
        
        if (half_bit_idx < (int)half_bits.size()) {
            // BPSK modulation: half-bit=0 -> 0 phase, half-bit=1 -> pi phase
            double phase = half_bits[half_bit_idx] ? M_PI : 0.0;
            out[i] = std::cos(carrier_phase + phase) + noise_dist(rng);
        } else {
            out[i] = noise_dist(rng);
        }
        
        carrier_phase += carrier_inc;
        if (carrier_phase > 2.0 * M_PI) carrier_phase -= 2.0 * M_PI;
        generated++;
    }
    
    return generated;
}

// Test RDS decoder offline with synthesized signal
static bool run_offline_rds_test() {
    printf("[TEST] Generating test RDS signal...\n");
    const int fs = 256000;
    const int test_duration_sec = 5;
    const int num_samples = fs * test_duration_sec;
    
    std::vector<float> signal(num_samples);
    int generated = generate_test_rds_signal(signal.data(), num_samples, fs);
    printf("[TEST] Generated %d samples\n", generated);
    
    // Debug: test the RDS decoder directly with known blocks
    RDSDecoder decoder(fs);
    
    // Manually feed the test blocks to debug
    uint32_t test_blocks[13];
    test_blocks[0] = make_block(0x5A4D, OFFSET_A);
    test_blocks[1] = make_block(0x0A00, OFFSET_B);
    test_blocks[2] = make_block(0x5A4D, OFFSET_C);
    test_blocks[3] = make_block(0x2020, OFFSET_D);
    test_blocks[4] = make_block(0x0A01, OFFSET_B);
    test_blocks[5] = make_block(0x2020, OFFSET_C);
    test_blocks[6] = make_block(0x2020, OFFSET_D);
    test_blocks[7] = make_block(0x0A02, OFFSET_B);
    test_blocks[8] = make_block(0x2020, OFFSET_C);
    test_blocks[9] = make_block(0x2020, OFFSET_D);
    test_blocks[10] = make_block(0x0A03, OFFSET_B);
    test_blocks[11] = make_block(0x2020, OFFSET_C);
    test_blocks[12] = make_block(0x2020, OFFSET_D);
    
    // Test CRC on first block
    uint16_t crc0 = compute_rds_crc(0x5A4D);
    uint16_t check0 = crc0 ^ OFFSET_A;
    printf("[DEBUG] Block 0: data=0x5A4D, CRC=0x%03X, check=0x%03X, full=0x%06X\n", crc0, check0, test_blocks[0]);
    
    // Now process the signal
    decoder.process(signal.data(), generated);
    
    auto data = decoder.get_data();
    printf("[TEST] RDS Results:\n");
    printf("  carrier_locked: %s\n", data.carrier_locked ? "YES" : "NO");
    printf("  sync_locked: %s\n", data.sync_locked ? "YES" : "NO");
    printf("  carrier_level: %.6f\n", data.carrier_level);
    printf("  valid_blocks: %d\n", data.valid_blocks);
    printf("  crc_errors: %d\n", data.crc_errors);
    printf("  PS: '%s'\n", data.ps_name.c_str());
    printf("  RT: '%s'\n", data.radiotext.c_str());
    printf("  PTY: %d (%s)\n", data.pty, (data.pty < 32) ? RDSDecoder::PTY_NAMES[data.pty] : "Unknown");
    
    bool success = data.sync_locked && data.valid_blocks > 0 && data.ps_name == "ZM      ";
    printf("[TEST] %s\n", success ? "PASS" : "FAIL");
    return success;
}

int main(int argc, char* argv[]) {
    // Check for --test-rds flag
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--test-rds") {
            bool ok = run_offline_rds_test();
            return ok ? 0 : 1;
        }
    }
    if (!glfwInit()) return 1;
    GLFWwindow* window = glfwCreateWindow(1280, 780, "SDR Hybrid", nullptr, nullptr);
    glfwMakeContextCurrent(window);
    gl3wInit();
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    {
        ImGuiIO& io = ImGui::GetIO();
        ImFontConfig cfg;
        cfg.OversampleH = 3;
        cfg.OversampleV = 2;
        cfg.PixelSnapH = true;
        const char* font_paths[] = {
            "res/fonts/ui.ttf",
            "build/res/fonts/ui.ttf",
            "/usr/share/sdr-hybrid/res/fonts/ui.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"
        };
        ImFont* ui_font = nullptr;
        for (const char* p : font_paths) {
            if (std::filesystem::exists(p)) {
                ui_font = io.Fonts->AddFontFromFileTTF(p, 15.5f, &cfg);
                if (ui_font) break;
            }
        }
        if (!ui_font) io.Fonts->AddFontDefault();

        ImGui::StyleColorsDark();
        ImGuiStyle& style = ImGui::GetStyle();
        style.WindowPadding = ImVec2(8.0f, 8.0f);
        style.FramePadding = ImVec2(8.0f, 4.0f);
        style.ItemSpacing = ImVec2(8.0f, 5.0f);
        style.WindowRounding = 0.0f;
        style.ChildRounding = 3.0f;
        style.FrameRounding = 3.0f;
        style.PopupRounding = 4.0f;
        style.ScrollbarRounding = 4.0f;
        style.GrabRounding = 3.0f;
        style.ScrollbarSize = 11.0f;
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.10f, 0.12f, 0.15f, 1.00f);
        style.Colors[ImGuiCol_Border] = ImVec4(0.18f, 0.22f, 0.28f, 1.00f);
        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.17f, 0.22f, 1.00f);
        style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.19f, 0.24f, 0.31f, 1.00f);
        style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.29f, 0.38f, 1.00f);
        style.Colors[ImGuiCol_Header] = ImVec4(0.15f, 0.24f, 0.36f, 0.85f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.20f, 0.33f, 0.50f, 0.95f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.24f, 0.40f, 0.60f, 1.00f);
        style.Colors[ImGuiCol_Button] = ImVec4(0.16f, 0.22f, 0.30f, 1.00f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.31f, 0.43f, 1.00f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.26f, 0.38f, 0.54f, 1.00f);
    }
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    AppState state;
    state.satdump_bridge.init();
    // RDS decoder expects FM discriminator output at fs_mid = 2048000/8 = 256000 Hz
    state.rds_decoder = std::make_unique<RDSDecoder>(256000.0);
    state.bandplan_mgr.load_from_directory("bandplans");
    state.bandplan_mgr.select_plan("New Zealand");
    state.gain_tenths.store(static_cast<int>(state.settings.default_gain * 10.0f));
    if (state.settings.auto_update_tles)
        state.tracker.update_tles_async(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);
    else
        state.tracker.compute_passes(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);

    // Set up RDS tap callback - receives FM discriminator output at 256 kHz
    state.demod.rds_tap = [&](const float* discriminator_out, int num_samples, double fs_mid, uint32_t vfo_bw) {
        uint64_t vfo = state.vfo_freq.load();
        // Reset RDS decoder when VFO frequency changes significantly
        if (state.last_vfo_freq != 0 && std::abs(static_cast<int64_t>(vfo) - static_cast<int64_t>(state.last_vfo_freq)) > 50000) {
            state.rds_decoder->reset();
        }
        state.last_vfo_freq = vfo;
        state.rds_decoder->process(discriminator_out, num_samples);
    };

    // Control server on 127.0.0.1:7356
    CtlServer ctl_server(7356);
    
    // Telemetry provider for control server
    ctl_server.set_telemetry_provider([&state]() -> CtlServer::Telemetry {
        CtlServer::Telemetry t;
        t.center_freq = state.center_freq.load();
        t.vfo_freq = state.vfo_freq.load();
        
        int mode_val = state.demod.mode.load();
        t.mode = (mode_val == 0) ? "WFM" : (mode_val == 1) ? "NFM" : 
                 (mode_val == 2) ? "AM" : (mode_val == 3) ? "USB" : "LSB";
        
        t.bandwidth = static_cast<uint32_t>(state.vfo_bw);
        t.signal_dbfs = state.demod.signal_db.load();
        
        if (state.rds_decoder) {
            auto rds = state.rds_decoder->get_data();
            t.rds_rate = 256.0;
            t.rds_57khz_rms = rds.carrier_level;
            t.rds_carrier_locked = rds.carrier_locked;
            t.rds_sync_locked = rds.rds_lock;
            t.rds_valid_blocks = rds.blocks_decoded;
            t.rds_crc_errors = rds.crc_errors;
            t.rds_ps = rds.ps_name;
            t.rds_rt = rds.radiotext;
            t.rds_pty = (rds.pty < 32) ? RDSDecoder::PTY_NAMES[rds.pty] : "Unknown";
        }
        return t;
    });
    
    // Command handler for control commands
    ctl_server.set_command_handler([&state](const std::string& cmd) -> std::string {
        std::istringstream iss(cmd);
        std::string cmd_name;
        iss >> cmd_name;
        
        // Convert to uppercase
        std::string upper_cmd = cmd_name;
        std::transform(upper_cmd.begin(), upper_cmd.end(), upper_cmd.begin(), ::toupper);
        
        if (upper_cmd == "SET_VFO") {
            uint64_t hz;
            if (iss >> hz) {
                state.vfo_freq.store(hz);
                if (std::abs(static_cast<int64_t>(hz) - static_cast<int64_t>(state.center_freq.load())) > 
                    static_cast<int64_t>(state.sample_rate.load() / 2) - 50000) {
                    state.center_freq.store(hz);
                }
                return "OK\n";
            }
            return "ERROR: Invalid frequency\n";
        }
        else if (upper_cmd == "SET_CENTER") {
            uint64_t hz;
            if (iss >> hz) {
                state.center_freq.store(hz);
                return "OK\n";
            }
            return "ERROR: Invalid frequency\n";
        }
        else if (upper_cmd == "SET_MODE") {
            std::string mode_str;
            iss >> mode_str;
            std::transform(mode_str.begin(), mode_str.end(), mode_str.begin(), ::toupper);
            int mode = -1;
            if (mode_str == "WFM") mode = 0;
            else if (mode_str == "NFM") mode = 1;
            else if (mode_str == "AM") mode = 2;
            else if (mode_str == "USB") mode = 3;
            else if (mode_str == "LSB") mode = 4;
            
            if (mode >= 0) {
                state.demod.mode.store(mode);
                state.vfo_bw = (mode == 0) ? 180000.0f : (mode == 1 ? 12500.0f : (mode == 2 ? 10000.0f : 2800.0f));
                return "OK\n";
            }
            return "ERROR: Invalid mode\n";
        }
        else if (upper_cmd == "SET_BW") {
            uint32_t hz;
            if (iss >> hz) {
                state.vfo_bw = std::clamp(static_cast<float>(hz), 2500.0f, 250000.0f);
                return "OK\n";
            }
            return "ERROR: Invalid bandwidth\n";
        }
        return "ERROR: Unknown command\n";
    });
    
    // Start control server
    ctl_server.start();

    int tex_w = 1024;
    std::vector<uint32_t> wf_pixels(tex_w * WF_HEIGHT, 0xFF280000);
    GLuint wf_tex = 0;
    glGenTextures(1, &wf_tex);
    glBindTexture(GL_TEXTURE_2D, wf_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex_w, WF_HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, wf_pixels.data());

    std::vector<float> local_spec(1024, -100.0f);
    std::thread sdr_thread(sdr_worker, std::ref(state));

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        {
            std::lock_guard<std::mutex> lock(state.fft_mutex);
            local_spec = state.spectrum_db;
            int spec_w = static_cast<int>(local_spec.size());
            if (spec_w != tex_w && spec_w > 0) {
                tex_w = spec_w;
                wf_pixels.assign(tex_w * WF_HEIGHT, 0xFF280000);
                glBindTexture(GL_TEXTURE_2D, wf_tex);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex_w, WF_HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, wf_pixels.data());
            }
            if (state.wf_shift_bins != 0) {
                int sh = std::clamp(state.wf_shift_bins, -tex_w, tex_w);
                state.wf_shift_bins = 0;
                for (int r = 0; r < WF_HEIGHT; ++r) {
                    uint32_t* row_ptr = &wf_pixels[r * tex_w];
                    if (sh > 0) {
                        std::move_backward(row_ptr, row_ptr + tex_w - sh, row_ptr + tex_w);
                        std::fill(row_ptr, row_ptr + sh, 0xFF280000);
                    } else if (sh < 0) {
                        int ash = -sh;
                        std::move(row_ptr + ash, row_ptr + tex_w, row_ptr);
                        std::fill(row_ptr + tex_w - ash, row_ptr + tex_w, 0xFF280000);
                    }
                }
                glBindTexture(GL_TEXTURE_2D, wf_tex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_w, WF_HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, wf_pixels.data());
            }
            if (!state.new_wf_rows.empty() && (int)state.new_wf_rows[0].size() == tex_w) {
                int rows_to_add = static_cast<int>(state.new_wf_rows.size());
                std::move_backward(wf_pixels.begin(), wf_pixels.end() - rows_to_add * tex_w, wf_pixels.end());
                for (int r = 0; r < rows_to_add; ++r) {
                    const auto& row = state.new_wf_rows[rows_to_add - 1 - r];
                    for (int x = 0; x < tex_w; ++x)
                        wf_pixels[r * tex_w + x] = db_to_rgba(row[x], state.min_db, state.max_db, state.colormap_idx);
                }
                state.new_wf_rows.clear();
                glBindTexture(GL_TEXTURE_2D, wf_tex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_w, WF_HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, wf_pixels.data());
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("Root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoBringToFrontOnFocus);
        RenderTopBar(state);
        RenderSidebar(state);
        ImGui::SameLine();
        RenderMainView(state, wf_tex, local_spec);
        ImGui::End();
        ImGui::Render();

        int w, h; glfwGetFramebufferSize(window, &w, &h); glViewport(0, 0, w, h);
        glClearColor(0.06f, 0.07f, 0.09f, 1.0f); glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    state.running.store(false);
    sdr_thread.join();
    state.recorder.stop();
    state.audio_recorder.stop();
    state.satdump_bridge.shutdown();
    ctl_server.stop();
    glDeleteTextures(1, &wf_tex);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}