#include <catch2/catch_test_macros.hpp>
#include <initializer_list>
#include <vector>

#include <glm/geometric.hpp>

#include "WallpaperEngine/Media/CoverColors.h"

using WallpaperEngine::Media::coverColors;

namespace {
struct Area {
    glm::ivec3 color;
    int pixels;
};
std::vector<uint8_t> picture (const std::initializer_list<Area> areas) {
    std::vector<uint8_t> result;
    for (const auto& [color, pixels] : areas) {
	for (int i = 0; i < pixels; i++) {
	    // A little noise, as photos have
	    const auto at = [i] (const int value) { return static_cast<uint8_t> (value + i % 3); };
	    result.insert (result.end (), { at (color.r), at (color.g), at (color.b), 255 });
	}
    }
    return result;
}
bool near (const glm::vec3& color, const glm::ivec3& expected) {
    return glm::distance (color * 255.0f, glm::vec3 (expected)) < 4.0f;
}
} // namespace

TEST_CASE ("A cover's colours come by how much of it they fill, without near doubles") {
    const auto colors = coverColors (picture (
	{ { { 20, 24, 60 }, 500 }, { { 40, 40, 80 }, 300 }, { { 240, 220, 40 }, 200 }, { { 200, 40, 40 }, 90 } }
    ));
    CHECK (near (colors.primary, { 20, 24, 60 }));
    CHECK (near (colors.secondary, { 240, 220, 40 }));
    CHECK (near (colors.tertiary, { 200, 40, 40 }));
    // Yellow reads well on dark blue
    CHECK (colors.text == colors.secondary);
    CHECK (colors.highContrast == glm::vec3 (1.0f));
}

TEST_CASE ("Text on a light cover of one colour is black") {
    const auto colors = coverColors (picture ({ { { 240, 240, 240 }, 100 } }));
    CHECK (colors.text == glm::vec3 (0.0f));
    CHECK (colors.secondary != colors.primary);
}
