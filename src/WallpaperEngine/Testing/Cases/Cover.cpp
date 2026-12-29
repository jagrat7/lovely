#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "WallpaperEngine/Media/Cover.h"

using namespace WallpaperEngine::Media;

namespace {
/** One red pixel as a PNG */
const std::string RED = "data:image/png;base64,"
			"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
} // namespace

// Regression: only file:// covers were read, and Spotify's are on the web. A data address takes the same way there.
TEST_CASE ("a cover is read from an address that is no file", "[media]") {
    const auto cover = loadCover (RED);

    REQUIRE (cover != nullptr);
    CHECK (cover->width == 1);
    CHECK (cover->height == 1);
    CHECK (cover->pixels == std::vector<uint8_t> { 255, 0, 0, 255 });
    CHECK (cover->colors.primary.r > 0.9f);
}

TEST_CASE ("a cover that isn't there is none", "[media]") {
    CHECK (loadCover ("file:///nowhere/at%20all.png") == nullptr);
    CHECK (loadCover ("spotify:nonsense") == nullptr);
}
