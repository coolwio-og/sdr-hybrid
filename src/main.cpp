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
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    AppState state;
    state.satdump_bridge.init();
    state.gain_tenths.store(static_cast<int>(state.settings.default_gain * 10.0f));
    if (state.settings.auto_update_tles)
        state.tracker.update_tles_async(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);
    else
        state.tracker.compute_passes(state.settings.observer_lat, state.settings.observer_lon, state.settings.observer_alt, state.settings.min_pass_el);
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
