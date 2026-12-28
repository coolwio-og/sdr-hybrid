#pragma once
#include "app_state.hpp"
#include "gl3w/gl3w.h"

void RenderTopBar(AppState& state);
void RenderSidebar(AppState& state);
void RenderMainView(AppState& state, GLuint wf_tex, const std::vector<float>& local_spec);
