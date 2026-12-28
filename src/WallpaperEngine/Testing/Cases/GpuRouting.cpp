#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/GpuRouting.h"
#include "WallpaperEngine/Render/LoadQuality.h"

using namespace WallpaperEngine::Application;

TEST_CASE ("GPU routing bounds software GL and restores hardware routing", "[routing]") {
    char program[] = "tests";
    char* argv[] = { program, nullptr };
    ApplicationContext context (1, argv);
    context.settings.render.maximumFPS = 60;

    observeOpenGLRenderer ("llvmpipe (LLVM 19.0.0, 256 bits)", context);
    CHECK (gpuRoutingState ().softwareGL);
    CHECK (gpuRoutingState ().graphicsUsing == "software-gl");
    CHECK (gpuRoutingState ().graphicsWhy == "llvmpipe");
    CHECK (context.settings.render.maximumFPS == 30);
    CHECK (softwareSceneScale () == 0.5f);

    observeOpenGLRenderer ("Mesa Intel(R) Arc", context);
    CHECK_FALSE (gpuRoutingState ().softwareGL);
    CHECK (gpuRoutingState ().graphicsUsing == "gpu");
    CHECK (softwareSceneScale () == 1.0f);
}

TEST_CASE ("video routing records a per-file software fallback", "[routing]") {
    observeVideoDecoder ("software", true);
    CHECK (gpuRoutingState ().videoUsing == "software");
    CHECK (gpuRoutingState ().videoWhy == "fallback");
    CHECK (gpuRoutingState ().videoFallback);

    observeVideoDecoder ("vaapi");
    CHECK (gpuRoutingState ().videoUsing == "vaapi");
    CHECK_FALSE (gpuRoutingState ().videoFallback);
}
