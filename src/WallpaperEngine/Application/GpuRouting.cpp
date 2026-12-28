#include "GpuRouting.h"

#include "ApplicationContext.h"
#include "Config.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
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

const GpuRoutingState& gpuRoutingState () {
    static const bool initialized = [] {
	const auto& config = Config::get ();
	if (config.hwdec.value == "no") {
	    state.videoUsing = "software";
	} else if (config.hwdec.source != "default") {
	    state.videoUsing = config.hwdec.value;
	}
	state.videoWhy = config.hwdec.source == "default" ? "auto" : "explicit";
	return true;
    }();
    (void)initialized;
    return state;
}

void observeOpenGLRenderer (const std::string_view renderer, ApplicationContext& context) {
    state.renderer = std::string (renderer.empty () ? "unknown" : renderer);
    state.softwareGL = isSoftwareRenderer (renderer);
    state.sceneScale = context.settings.render.headless ? 1.0f : 0.5f;
    state.graphicsUsing = state.softwareGL ? "software-gl" : "gpu";
    state.graphicsWhy = state.softwareGL ? "llvmpipe" : gpuChoiceReason ();

    if (!state.softwareGL) {
	return;
    }

    // Software GL remains a functional fallback, but it must not monopolize the host.
    context.settings.render.maximumFPS = std::min (context.settings.render.maximumFPS, 30);
    sLog.out (
	"GPU routing: software GL (", state.renderer, "), limiting scenes to ", context.settings.render.maximumFPS,
	" fps and ", softwareSceneScale (), "x scene size"
    );
}

void observeVideoDecoder (const std::string_view decoder, const bool fallback) {
    (void)gpuRoutingState ();
    state.videoUsing = std::string (decoder.empty () ? "software" : decoder);
    state.videoFallback = fallback;
    state.videoWhy = fallback ? "fallback" : (Config::get ().hwdec.source == "default" ? "auto" : "explicit");
}

float softwareSceneScale () { return state.softwareGL ? state.sceneScale : 1.0f; }
} // namespace WallpaperEngine::Application
