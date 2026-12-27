#include <catch2/catch_test_macros.hpp>
#include <string>

#include "WallpaperEngine/Data/Model/AnimationTimeline.h"

using WallpaperEngine::Data::Model::AnimationMode;
using WallpaperEngine::Data::Model::AnimationTimeline;

namespace {
AnimationTimeline timeline (const AnimationMode mode) {
    AnimationTimeline result;
    result.mode = mode;
    result.fps = 10.0f;
    result.length = 10.0f;
    result.events = { { "start", 0.0f }, { "late", 8.0f }, { "end", 10.0f }, { "beyond", 11.0f } };
    return result;
}

std::string names (const AnimationTimeline& animation, const double from, const double to) {
    std::string result;
    for (const auto* event : animation.eventsBetween (from, to)) {
	result += event->name + " ";
    }
    return result;
}
} // namespace

TEST_CASE ("A loop runs its events on every pass, in playback order") {
    const auto loop = timeline (AnimationMode::Loop);
    CHECK (names (loop, -1.0, 0.0) == "start ");
    CHECK (names (loop, 0.0, 0.7) == "");
    CHECK (names (loop, 0.7, 0.8) == "late ");
    CHECK (names (loop, 0.8, 0.9) == "");
    CHECK (names (loop, 0.75, 1.05) == "late end start ");
    CHECK (names (loop, 1.05, 1.85) == "late ");
}

TEST_CASE ("A mirrored animation runs its events in both directions") {
    const auto mirror = timeline (AnimationMode::Mirror);
    CHECK (names (mirror, 0.75, 0.85) == "late ");
    CHECK (names (mirror, 0.95, 1.05) == "end ");
    CHECK (names (mirror, 1.15, 1.25) == "late ");
    CHECK (names (mirror, 1.95, 2.05) == "start ");
    CHECK (names (mirror, 2.75, 2.85) == "late ");
}

TEST_CASE ("A single animation runs its events once") {
    const auto single = timeline (AnimationMode::Single);
    CHECK (names (single, 0.75, 5.0) == "late end ");
    CHECK (names (single, 1.0, 5.0) == "");
}
