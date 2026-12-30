#include <filesystem>
#include <thread>
#include <algorithm>
#include "gl3w/gl3w.h"
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "app_state.hpp"
#include "sdr_device.hpp"
#include "ui_widgets.hpp"

int main() {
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
    glDeleteTextures(1, &wf_tex);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
