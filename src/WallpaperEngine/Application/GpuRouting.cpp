#include "GpuRouting.h"

#include "ApplicationContext.h"
#include "Config.h"
#include "WallpaperEngine/Logging/Log.h"

#include <cstdlib>
#include <string>

namespace WallpaperEngine::Application {
namespace {
    GpuRoutingState state;

    bool isSoftwareRenderer (const std::string_view renderer) {
	return renderer.find ("llvmpipe") != std::string_view::npos
	    || renderer.find ("softpipe") != std::string_view::npos
	    || renderer.find ("Software Rasterizer") != std::string_view::npos;
    }

    const char* gpuChoiceReason () {
	if (const char* explicitGpu = getenv ("LWE_GPU"); explicitGpu != nullptr && *explicitGpu != '\0') {
	    return "explicit";
	}
	if (const char* prime = getenv ("DRI_PRIME"); prime != nullptr && *prime != '\0') {
	    return "DRI_PRIME";
	}
	return "screen";
    }
} // namespace

const GpuRoutingState& gpuRoutingState () { return state; }

void observeOpenGLRenderer (const std::string_view renderer, ApplicationContext& context) {
    state.renderer = std::string (renderer.empty () ? "unknown" : renderer);
    state.softwareGL = isSoftwareRenderer (renderer);
    state.graphicsUsing = state.softwareGL ? "software-gl" : "gpu";
    state.graphicsWhy = state.softwareGL ? "llvmpipe" : gpuChoiceReason ();

    (void)context;
    if (state.softwareGL) {
	sLog.out ("GPU routing: software GL (", state.renderer, ")");
    }
}

} // namespace WallpaperEngine::Application
