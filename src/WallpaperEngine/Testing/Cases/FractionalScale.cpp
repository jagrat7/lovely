#ifdef ENABLE_WAYLAND
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Drivers/Output/WaylandOutputViewport.h"

using WallpaperEngine::Render::Drivers::Output::WaylandOutputViewport;

// Sway gives a 2560x1440 screen at 1.5 a width of 1706, which is 2559 pixels, and a 320x200
// one 213x133, which is exactly between two sizes both ways. The compositor rounds those up.
TEST_CASE ("A fractionally scaled size rounds to the nearest pixel, and halves up", "[scaling]") {
    CHECK (WaylandOutputViewport::scaledSize ({ 1706, 960 }, 180) == glm::ivec2 (2559, 1440));
    CHECK (WaylandOutputViewport::scaledSize ({ 213, 133 }, 180) == glm::ivec2 (320, 200));
    CHECK (WaylandOutputViewport::scaledSize ({ 1537, 865 }, 150) == glm::ivec2 (1921, 1081));
    CHECK (WaylandOutputViewport::scaledSize ({ 1920, 1080 }, 240) == glm::ivec2 (3840, 2160));
}
#endif
