#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/AnimationPlayer.h"

using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Render;

namespace {
/** A second at 10 frames per second that goes from 0 to 10 in a straight line */
AnimationTimeline line (const AnimationMode mode) {
    AnimationTimeline timeline;
    timeline.mode = mode;
    timeline.fps = 10.0f;
    timeline.length = 10.0f;
    AnimationKeyframe start, end;
    start.frame = 0.0f;
    start.value = 0.0f;
    end.frame = 10.0f;
    end.value = 10.0f;
    timeline.channels = { { start, end } };
    return timeline;
}

DynamicValue animated (AnimationTimeline timeline) {
    DynamicValue value (0.0f);
    value.setAnimation (std::move (timeline));
    return value;
}
} // namespace

TEST_CASE ("Properties on a global animation share its clock") {
    const std::map<int, AnimationTimeline> shared { { 7, line (AnimationMode::Loop) } };
    AnimationPlayer player (shared);
    // Wallpaper Engine leaves the timing out of what shares it, but for the events
    auto timeline = line (AnimationMode::Unknown);
    timeline.length = 0.0f;
    timeline.global = 7;
    timeline.events = { { "late", 8.0f } };
    auto first = animated (timeline);
    auto second = animated (timeline);
    player.add (first, nullptr, "alpha");
    player.tick (0.4, 0.0);
    // One that joins later is where the others are
    player.add (second, nullptr, "brightness");
    player.tick (0.0, 0.0);
    REQUIRE (player.getAnimations ().size () == 2);
    CHECK (first.getFloat () == Catch::Approx (4.0f));
    CHECK (second.getFloat () == Catch::Approx (4.0f));

    player.getClock (player.getAnimations ().front ().handle)->pause ();
    player.tick (0.3, 0.0);
    CHECK (second.getFloat () == Catch::Approx (4.0f));

    player.getClock (player.getAnimations ().front ().handle)->play ();
    CHECK (player.tick (0.5, 0.0).size () == 2);
}

TEST_CASE ("An animation without its global one does not play") {
    const std::map<int, AnimationTimeline> none;
    AnimationPlayer player (none);
    auto timeline = line (AnimationMode::Loop);
    timeline.global = 3;
    auto value = animated (timeline);
    player.add (value, nullptr, "alpha");
    CHECK (player.getAnimations ().empty ());
}

TEST_CASE ("A time-of-day animation is where the day is, whatever time passes") {
    const std::map<int, AnimationTimeline> none;
    AnimationPlayer player (none);
    auto value = animated (line (AnimationMode::TimeOfDay));
    player.add (value, nullptr, "alpha");
    player.tick (5.0, 0.25);
    CHECK (value.getFloat () == Catch::Approx (2.5f));
    player.tick (5.0, 0.75);
    CHECK (value.getFloat () == Catch::Approx (7.5f));
}

TEST_CASE ("Scripts can stop, move and restart an animation") {
    const std::map<int, AnimationTimeline> none;
    AnimationPlayer player (none);
    auto timeline = line (AnimationMode::Single);
    timeline.startPaused = true;
    auto value = animated (timeline);
    player.add (value, nullptr, "alpha");
    auto* clock = player.getClock (player.getAnimations ().front ().handle);
    REQUIRE (clock != nullptr);
    player.tick (0.5, 0.0);
    CHECK_FALSE (clock->isPlaying ());
    CHECK (value.getFloat () == Catch::Approx (0.0f));

    clock->play ();
    clock->rate = 2.0;
    player.tick (0.3, 0.0);
    CHECK (value.getFloat () == Catch::Approx (6.0f));
    player.tick (1.0, 0.0);
    CHECK_FALSE (clock->isPlaying ());
    CHECK (value.getFloat () == Catch::Approx (10.0f));

    clock->play ();
    player.tick (0.1, 0.0);
    CHECK (value.getFloat () == Catch::Approx (2.0f));
}
