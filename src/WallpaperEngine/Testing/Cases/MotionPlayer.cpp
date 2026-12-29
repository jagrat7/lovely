#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "WallpaperEngine/Render/MotionPlayer.h"

using Catch::Matchers::WithinAbs;
using WallpaperEngine::Render::ModelMotion;
using WallpaperEngine::Render::MotionPlayer;
using Exit = ModelMotion::Exit;
using Start = ModelMotion::Start;

namespace {
float never () { return 0.0f; }

/** Idle (1 s) and walk (2 s) loop; wave (1 s) goes back to idle on its own. */
ModelMotion person () {
    ModelMotion motion;
    motion.clips = { { 1, { 1.0f, { { "left", 0.25f }, { "right", 0.75f } } } },
		     { 2, { 2.0f, { { "left", 1.0f }, { "right", 2.0f } } } },
		     { 3, { 1.0f, {} } } };
    motion.machines = { {
	.id = 10,
	.name = "Person",
	.initial = 20,
	.targets = { { 20, "idle", 30 }, { 21, "walk", 31 }, { 22, "wave", 32 } },
	.states = { { .id = 30, .name = "Idle", .source = 1, .onExit = { "left idle" } },
		    { .id = 31, .name = "Walk", .source = 2, .onEnter = { "walks" } },
		    { .id = 32, .name = "Wave", .source = 3 } },
	.transitions = { { .from = { 30 }, .to = 30 },
			 { .from = { 31 }, .to = 31 },
			 { .from = { 32 }, .to = 30, .blend = 0.5f },
			 { .from = { 30 }, .to = 31, .target = 21, .exit = Exit::Cycle },
			 { .from = { 30, 31 }, .to = 32, .target = 22 } },
    } };
    return motion;
}
MotionPlayer play (const ModelMotion& motion, MotionPlayer::Random random = never) {
    return { motion, motion.machines[0], std::nullopt, std::move (random) };
}
float weightOf (const MotionPlayer& player, const int clip) {
    float sum = 0.0f;
    for (const auto& part : player.parts ()) {
	sum += part.clip == clip ? part.weight : 0.0f;
    }
    return sum;
}
} // namespace

TEST_CASE ("a machine starts at its initial target and loops there", "[motion]") {
    const auto motion = person ();
    auto player = play (motion);
    CHECK (player.getState () == "Idle");
    CHECK (player.getTarget () == "idle");
    player.advance (3.25f);
    CHECK (player.getState () == "Idle");
    REQUIRE (player.parts ().size () == 1);
    CHECK_THAT (player.parts ()[0].time, WithinAbs (0.25f, 1e-4f));
}

TEST_CASE ("a request waits for the exit its transition names", "[motion]") {
    const auto motion = person ();
    auto player = play (motion);
    player.advance (0.4f);
    CHECK (player.requestTarget ("walk"));
    CHECK (player.getTarget () == "walk");
    player.advance (0.4f);
    CHECK (player.getState () == "Idle");
    player.advance (0.4f);
    CHECK (player.getState () == "Walk");
    CHECK_THAT (player.parts ()[0].time, WithinAbs (0.2f, 1e-4f));

    const auto events = player.takeEvents ();
    REQUIRE (events.size () == 2);
    CHECK ((events[0].name == "left idle" && !events[0].enter && events[0].state == "Idle"));
    CHECK ((events[1].name == "walks" && events[1].enter && events[1].machine == "Person"));
    CHECK (player.takeEvents ().empty ());
}

TEST_CASE ("a state that plays out fades into the next", "[motion]") {
    const auto motion = person ();
    auto player = play (motion);
    CHECK (player.requestTarget ("wave"));
    player.advance (0.0f);
    CHECK (player.getState () == "Wave");
    player.advance (1.0f);
    CHECK (player.getState () == "Idle");
    player.advance (0.25f);
    CHECK_THAT (weightOf (player, 3), WithinAbs (0.5f, 1e-4f));
    CHECK_THAT (weightOf (player, 1), WithinAbs (0.5f, 1e-4f));
    player.advance (0.25f);
    CHECK_THAT (weightOf (player, 1), WithinAbs (1.0f, 1e-4f));
}

TEST_CASE ("requests name what can be asked for, and force skips the way there", "[motion]") {
    const auto motion = person ();
    auto player = play (motion);
    CHECK (player.getAvailableTargetRequests () == std::vector<std::string> { "walk", "wave" });
    CHECK (player.getAvailableTargetRequests ("walk") == std::vector<std::string> { "wave" });
    CHECK_FALSE (player.getAvailableTargetRequests ("fly").has_value ());
    CHECK_FALSE (player.requestTarget ("fly"));
    CHECK (player.requestTarget ("walk", true));
    CHECK (player.getState () == "Walk");
}

TEST_CASE ("repeats and weights are drawn at random", "[motion]") {
    auto motion = person ();
    motion.machines[0].states[2].fewestRepeats = 1;
    motion.machines[0].states[2].mostRepeats = 2;
    motion.machines[0].transitions.push_back ({ .from = { 32 }, .to = 31, .weight = 3.0f });
    float drawn = 0.0f;
    auto player = play (motion, [&drawn] { return drawn; });
    drawn = 0.99f;
    player.requestTarget ("wave");
    player.advance (2.5f);
    CHECK (player.getState () == "Wave");
    player.advance (1.0f);
    CHECK (player.getState () == "Walk");
}

TEST_CASE ("matching markers keep the step", "[motion]") {
    auto motion = person ();
    motion.machines[0].transitions[3].exit = Exit::Now;
    motion.machines[0].transitions[3].start = Start::Markers;
    auto player = play (motion);
    // halfway from the left foot to the right one
    player.advance (0.5f);
    player.requestTarget ("walk");
    player.advance (0.0f);
    CHECK_THAT (player.parts ()[0].time, WithinAbs (1.5f, 1e-4f));
}

TEST_CASE ("a transition can leave at a marker both animations have", "[motion]") {
    auto motion = person ();
    motion.machines[0].transitions[3].exit = Exit::Common;
    auto player = play (motion);
    player.advance (0.5f);
    player.requestTarget ("walk");
    player.advance (0.2f);
    CHECK (player.getState () == "Idle");
    player.advance (0.1f);
    CHECK (player.getState () == "Walk");
}

TEST_CASE ("a state left midway goes on there when it may", "[motion]") {
    auto motion = person ();
    motion.machines[0].states[0].resume = true;
    auto player = play (motion);
    player.advance (0.6f);
    player.requestTarget ("wave");
    // the wave plays out, and idle has a quarter second of its fade behind it
    player.advance (1.25f);
    CHECK (player.getState () == "Idle");
    const auto parts = player.parts ();
    CHECK (std::ranges::any_of (parts, [] (const auto& part) {
	return part.clip == 1 && std::abs (part.time - 0.85f) < 1e-3f;
    }));
}

TEST_CASE ("one parameter mixes the two samples around it", "[motion]") {
    const ModelMotion::Blend blend { .id = 1, .parameters = { 5 }, .samples = { { 2, { 4, 0 } }, { 1, { 0, 0 } }, { 3, { 10, 0 } } } };
    CHECK (MotionPlayer::sampleWeights (blend, { 1.0f, 0.0f }) == std::vector<float> { 0.25f, 0.75f, 0.0f });
    CHECK (MotionPlayer::sampleWeights (blend, { 99.0f, 0.0f }) == std::vector<float> { 0.0f, 0.0f, 1.0f });
}

TEST_CASE ("two parameters mix the triangle around them, and the nearest edge outside", "[motion]") {
    const ModelMotion::Blend blend { .id = 1,
				     .parameters = { 5, 6 },
				     .samples = { { 1, { 0, 0 } }, { 2, { 1, 0 } }, { 3, { 0, 1 } }, { 4, { 1, 1 } } } };
    for (const glm::vec2 at : { glm::vec2 (0.25f, 0.5f), glm::vec2 (0.9f, 0.8f), glm::vec2 (3.0f, 0.5f) }) {
	const auto weights = MotionPlayer::sampleWeights (blend, at);
	glm::vec2 shown {};
	float sum = 0.0f;
	for (size_t i = 0; i < weights.size (); i++) {
	    shown += blend.samples[i].at * weights[i];
	    sum += weights[i];
	}
	CHECK_THAT (sum, WithinAbs (1.0f, 1e-4f));
	CHECK_THAT (shown.x, WithinAbs (std::min (at.x, 1.0f), 1e-4f));
	CHECK_THAT (shown.y, WithinAbs (at.y, 1e-4f));
    }
}

TEST_CASE ("a blend keeps mixed animations in step and its parameters in range", "[motion]") {
    auto motion = person ();
    motion.parameters = { { 5, "speed", 0.0f, 1.0f, 0.0f } };
    motion.blends = { { .id = 40, .name = "Move", .parameters = { 5 }, .samples = { { 1, { 0, 0 } }, { 2, { 1, 0 } } } } };
    MotionPlayer player (motion, motion.blends[0], never);
    CHECK (player.setBlendParameter ("speed", 0.5f));
    CHECK_FALSE (player.setBlendParameter ("height", 1.0f));
    player.advance (0.75f);
    // 1 s and 2 s mix to 1.5 s, so both are halfway
    const auto parts = player.parts ();
    REQUIRE (parts.size () == 2);
    CHECK_THAT (parts[0].time, WithinAbs (0.5f, 1e-4f));
    CHECK_THAT (parts[1].time, WithinAbs (1.0f, 1e-4f));
    player.setBlendParameter ("5", 9.0f);
    CHECK (player.getBlendParameter ("speed") == 1.0f);
    CHECK (player.resetBlendParameter ("speed"));
    CHECK (player.getBlendParameter ("speed") == 0.0f);
}

TEST_CASE ("a blend at a negative rate runs its clips backwards", "[motion]") {
    auto motion = person ();
    motion.blends = { { .id = 5, .name = "Still", .samples = { { .clip = 1 } } } };
    MotionPlayer player (motion, motion.blends[0], never);
    player.advance (-0.25f);
    REQUIRE (player.parts ().size () == 1);
    CHECK_THAT (player.parts ()[0].time, WithinAbs (0.75f, 1e-4f));
    player.advance (-3.5f);
    CHECK_THAT (player.parts ()[0].time, WithinAbs (0.25f, 1e-4f));
}
