#pragma once

#include <string>
#include <string_view>

namespace WallpaperEngine::Application {
class ApplicationContext;

struct GpuRoutingState {
    std::string renderer;
    std::string graphicsUsing = "gpu";
    std::string graphicsWhy = "egl";
    bool softwareGL = false;
};

/** The one process-wide decision point for graphics and video routing. */
const GpuRoutingState& gpuRoutingState ();
/** Record the renderer after an EGL/GL context is ready and apply the software policy. */
void observeOpenGLRenderer (std::string_view renderer, ApplicationContext& context);
} // namespace WallpaperEngine::Application
