#pragma once

#include <string>
#include <string_view>

namespace WallpaperEngine::Application {
class ApplicationContext;

struct GpuRoutingState {
    std::string renderer;
    std::string graphicsUsing = "gpu";
    std::string graphicsWhy = "egl";
    std::string videoUsing = "auto-safe";
    std::string videoWhy = "auto";
    bool softwareGL = false;
    float sceneScale = 1.0f;
    bool videoFallback = false;
};

/** The one process-wide decision point for graphics and video routing. */
const GpuRoutingState& gpuRoutingState ();
/** Record the renderer after an EGL/GL context is ready and apply the software policy. */
void observeOpenGLRenderer (std::string_view renderer, ApplicationContext& context);
/** Record the decoder mpv selected for the current file. */
void observeVideoDecoder (std::string_view decoder, bool fallback = false);
/** The scene scale used when llvmpipe or another software GL renderer is active. */
float softwareSceneScale ();
} // namespace WallpaperEngine::Application
