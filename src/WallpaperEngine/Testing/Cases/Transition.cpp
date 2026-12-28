#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "WallpaperEngine/Application/Transition.h"

using Catch::Matchers::WithinAbs;
using WallpaperEngine::Application::Transition;
using WallpaperEngine::Application::TransitionClock;
using json = nlohmann::json;

TEST_CASE ("a transition is read from the show, and awww's values fill what it leaves out", "[transition]") {
    CHECK_FALSE (Transition::fromJson (json { { "type", "none" }, { "duration_ms", 600 } }).has_value ());

    const auto plain = Transition::fromJson (json { { "type", "fade" } });
    REQUIRE (plain.has_value ());
    CHECK (plain->type == Transition::Type::Fade);
    CHECK_THAT (plain->duration, WithinAbs (3.0, 1e-6));
    CHECK_THAT (plain->angle, WithinAbs (45.0, 1e-6));
    CHECK (plain->position == glm::vec2 (0.5f, 0.5f));

    const auto full = Transition::fromJson (
	json { { "type", "grow" }, { "duration_ms", 600 }, { "angle", -30 }, { "position", { 0, 0.25 } } }
    );
    REQUIRE (full.has_value ());
    CHECK (full->type == Transition::Type::Grow);
    CHECK_THAT (full->duration, WithinAbs (0.6, 1e-6));
    CHECK_THAT (full->angle, WithinAbs (-30.0, 1e-6));
    CHECK (full->position == glm::vec2 (0.0f, 0.25f));

    CHECK (Transition::fromJson (json { { "type", "wipe" } })->type == Transition::Type::Wipe);
    CHECK (Transition::fromJson (json { { "type", "wave" } })->type == Transition::Type::Wave);
}

TEST_CASE ("a transition stands still until the new wallpaper has a picture", "[transition]") {
    TransitionClock clock (1.0f);

    for (int i = 0; i < 20; i++) {
	clock.tick (0.05f);
	clock.drawn (false);
	REQUIRE (clock.progress () == 0.0f);
	REQUIRE_FALSE (clock.done ());
    }

    // the frame that has the first picture still shows the old one
    clock.drawn (true);
    CHECK (clock.progress () == 0.0f);
    clock.tick (0.05f);
    CHECK (clock.progress () > 0.0f);

    // a wallpaper that blanks for a moment once it started does not hold it up
    const float before = clock.progress ();
    clock.drawn (false);
    clock.tick (0.05f);
    CHECK (clock.progress () > before);
}

TEST_CASE ("a wallpaper that never shows anything is waited for only so long", "[transition]") {
    TransitionClock clock (1.0f);
    float waited = 0.0f;

    while (clock.progress () == 0.0f) {
	clock.tick (0.05f);
	clock.drawn (false);
	waited += 0.05f;
	REQUIRE (waited < 6.0f);
    }

    CHECK (waited > 4.5f);
}

TEST_CASE ("a transition only moves forward, along awww's curve, and ends on time", "[transition]") {
    const float duration = GENERATE (0.2f, 0.6f, 3.0f, 60.0f);
    CAPTURE (duration);
    constexpr int STEPS = 1000;
    TransitionClock clock (duration);
    clock.drawn (true);
    float last = 0.0f;

    for (int i = 1; i <= STEPS; i++) {
	REQUIRE_FALSE (clock.done ());
	clock.tick (duration / STEPS);
	const float now = clock.progress ();
	REQUIRE (now >= last);
	REQUIRE (now <= 1.0f);
	last = now;

	// read off cubic-bezier (.54, 0, .34, .99)
	if (i == STEPS / 4) {
	    CHECK_THAT (now, WithinAbs (0.105, 0.005));
	} else if (i == STEPS / 2) {
	    CHECK_THAT (now, WithinAbs (0.604, 0.005));
	} else if (i == STEPS * 3 / 4) {
	    CHECK_THAT (now, WithinAbs (0.933, 0.005));
	} else if (i == STEPS - 2) {
	    break; // the last steps are within what adding floats loses
	}
    }

    for (int i = 0; i < 4; i++) {
	clock.tick (duration / STEPS);
    }

    CHECK (clock.done ());
    CHECK (clock.progress () == 1.0f);
}

TEST_CASE ("a stalled engine delays a transition instead of skipping it", "[transition]") {
    TransitionClock clock (0.6f);
    clock.drawn (true);
    clock.tick (30.0f);
    CHECK_FALSE (clock.done ());
    CHECK (clock.progress () < 0.2f);
    clock.tick (-1.0f);
    CHECK (clock.progress () > 0.0f);
}

TEST_CASE ("a transition that takes no time is a cut at the first picture", "[transition]") {
    TransitionClock clock (0.0f);
    clock.tick (0.05f);
    clock.drawn (false);
    CHECK_FALSE (clock.done ());
    CHECK (clock.progress () == 0.0f);
    clock.drawn (true);
    CHECK (clock.done ());
    CHECK (clock.progress () == 1.0f);
}
