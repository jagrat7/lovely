#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/PuppetModel.h"

#include <cmath>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>

using WallpaperEngine::Render::Objects::PuppetModel;

namespace {
/** Bones one after another, each `length` right of the one before. */
PuppetModel arm (const size_t count, const float length) {
    PuppetModel model;
    glm::mat4 world (1);
    for (size_t i = 0; i < count; ++i) {
	PuppetModel::Bone bone;
	bone.parent = static_cast<int> (i) - 1;
	bone.bindTransform.position = { i ? length : 0, 0, 0 };
	bone.bindLocal = glm::translate (glm::mat4 (1), bone.bindTransform.position);
	world = world * bone.bindLocal;
	bone.bindWorldInverse = glm::inverse (world);
	model.bones.push_back (bone);
    }
    return model;
}

glm::vec2 placeOf (const PuppetModel& model, const std::vector<glm::mat4>& skin, const size_t bone) {
    return (skin[bone] * glm::inverse (model.bones[bone].bindWorldInverse))[3];
}

float angleOf (const glm::mat4& matrix) { return std::atan2 (matrix[0].y, matrix[0].x); }
} // namespace

TEST_CASE ("An animation fades in once and out at every end", "[puppet]") {
    PuppetModel::Clip clip;
    clip.fps = 10;
    clip.frameCount = 40;
    PuppetModel::ActiveLayer layer { .clip = &clip, .blendIn = true, .blendOut = true, .blendTime = 1 };
    REQUIRE (layer.weight (0) == 0);
    REQUIRE (std::abs (layer.weight (0.5) - 0.5f) < 1e-4f);
    REQUIRE (layer.weight (2) == 1);
    REQUIRE (std::abs (layer.weight (3.5) - 0.5f) < 1e-4f);
    // The second time round it starts at full strength
    REQUIRE (layer.weight (4.1) == 1);
    // A fade takes half the clip at most
    layer.blendTime = 100;
    REQUIRE (std::abs (layer.weight (1) - 0.5f) < 1e-4f);
}

TEST_CASE ("A bone with gravity ends up hanging down", "[puppet]") {
    auto model = arm (1, 0);
    model.simulated = true;
    auto& bone = model.bones[0].dynamics;
    bone.rotate = bone.gravity = true;
    std::vector<glm::mat4> skin;
    PuppetModel::Simulation state;
    for (int frame = 0; frame < 1200; ++frame) {
	model.evaluateSkinning ({}, frame / 60.0, skin, &state);
    }
    REQUIRE (std::abs (angleOf (skin[0]) + 1.5708f) < 0.05f);

    bone.limitAngle = true;
    bone.minimumAngle = -0.5f;
    state = {};
    for (int frame = 0; frame < 1200; ++frame) {
	model.evaluateSkinning ({}, frame / 60.0, skin, &state);
    }
    REQUIRE (std::abs (angleOf (skin[0]) + 0.5f) < 0.02f);
}

TEST_CASE ("A springy bone trails the puppet as it moves, then settles", "[puppet]") {
    auto model = arm (1, 0);
    model.simulated = true;
    model.bones[0].dynamics.rotate = model.bones[0].dynamics.spring = true;
    std::vector<glm::mat4> skin;
    PuppetModel::Simulation state;
    float furthest = 0;
    for (int frame = 0; frame < 900; ++frame) {
	const float y = std::min (frame, 30) * 10.0f;
	const auto object = glm::translate (glm::mat4 (1), { 0, y, 0 });
	model.evaluateSkinning ({}, frame / 60.0, skin, &state, object);
	furthest = std::min (furthest, angleOf (skin[0]));
	REQUIRE (std::isfinite (angleOf (skin[0])));
    }
    REQUIRE (furthest < -0.05f);
    REQUIRE (std::abs (angleOf (skin[0])) < 0.01f);
}

TEST_CASE ("A chain reaches its controller, bent to the side of its pole", "[puppet]") {
    auto model = arm (3, 100);
    model.chains.push_back ({ .joints = { 0, 1, 2 }, .length = 200 });
    model.controllers = {
	{ 2, 0, glm::translate (glm::mat4 (1), { 120, 0, 0 }) },
	{ 2, 1, glm::translate (glm::mat4 (1), { 60, 500, 0 }) },
    };
    std::vector<glm::mat4> skin;
    model.evaluateSkinning ({}, 0, skin);
    REQUIRE (glm::distance (placeOf (model, skin, 2), glm::vec2 (120, 0)) < 1);
    REQUIRE (glm::length (placeOf (model, skin, 0)) < 1e-3f);
    REQUIRE (std::abs (glm::length (placeOf (model, skin, 1)) - 100) < 0.1f);
    REQUIRE (placeOf (model, skin, 1).y > 50);

    // Out of reach, it points straight at it
    model.controllers[0].matrix = glm::translate (glm::mat4 (1), { 0, 900, 0 });
    model.evaluateSkinning ({}, 0, skin);
    REQUIRE (glm::distance (placeOf (model, skin, 2), glm::vec2 (0, 200)) < 0.1f);
}

TEST_CASE ("Two chains from one bone each reach their own controller", "[puppet]") {
    auto model = arm (3, 100);
    for (const int parent : { 0, 3 }) {
	auto bone = model.bones[1];
	bone.parent = parent;
	const auto world = glm::inverse (model.bones[parent].bindWorldInverse) * bone.bindLocal;
	bone.bindWorldInverse = glm::inverse (world);
	model.bones.push_back (bone);
    }
    model.chains = { { .joints = { 0, 1, 2 }, .length = 200 }, { .joints = { 0, 3, 4 }, .length = 200 } };
    model.controllers = {
	{ 2, 0, glm::translate (glm::mat4 (1), { 60, 150, 0 }) },
	{ 4, 0, glm::translate (glm::mat4 (1), { 60, -150, 0 }) },
    };
    std::vector<glm::mat4> skin;
    model.evaluateSkinning ({}, 0, skin);
    REQUIRE (glm::distance (placeOf (model, skin, 2), glm::vec2 (60, 150)) < 3);
    REQUIRE (glm::distance (placeOf (model, skin, 4), glm::vec2 (60, -150)) < 3);
}

TEST_CASE ("A swinging bone holds still with time, and comes back from a scale of nothing", "[puppet]") {
    auto model = arm (1, 0);
    model.simulated = true;
    model.bones[0].dynamics.rotate = model.bones[0].dynamics.gravity = true;
    std::vector<glm::mat4> skin;
    PuppetModel::Simulation state;
    double time = 0;
    const auto run = [&] (const int frames, const float scale = 1) {
	const auto object = glm::scale (glm::mat4 (1), glm::vec3 (scale));
	for (int frame = 0; frame < frames; ++frame) {
	    model.evaluateSkinning ({}, time += 1 / 60.0, skin, &state, object);
	}
    };
    run (600);
    const float hanging = angleOf (skin[0]);
    REQUIRE (hanging < -1);
    model.evaluateSkinning ({}, time, skin, &state);
    REQUIRE (std::abs (angleOf (skin[0]) - hanging) < 0.01f);
    run (5, 0);
    run (1200);
    REQUIRE (std::abs (angleOf (skin[0]) + 1.5708f) < 0.05f);
}

TEST_CASE ("A model without normals gets ones that point out of its front", "[puppet]") {
    std::vector<char> data;
    const auto add = [&] (const auto& value) {
	const auto* bytes = reinterpret_cast<const char*> (&value);
	data.insert (data.end (), bytes, bytes + sizeof (value));
    };
    const auto text = [&] (const char* value) { data.insert (data.end (), value, value + std::strlen (value) + 1); };
    text ("MDLV0004");
    for (const uint32_t value : { 0x9u, 1u, 1u }) {
	add (value);
    }
    text ("materials/sign.json");
    add (uint32_t { 0 });
    add (uint32_t { 60 });
    // Counterclockwise as seen from +Z, which is a front in every model Wallpaper Engine ships
    for (const auto& corner : { glm::vec2 (0, 0), glm::vec2 (1, 0), glm::vec2 (0, 1) }) {
	for (const float value : { corner.x, corner.y, 0.0f, corner.x, 1 - corner.y }) {
	    add (value);
	}
    }
    add (uint32_t { 6 });
    for (const uint16_t index : { 0, 1, 2 }) {
	add (index);
    }
    std::string error;
    const auto model = PuppetModel::parse (data, error, true);
    REQUIRE (error.empty ());
    REQUIRE (model->meshes[0].vertices[0].normal == glm::vec3 (0, 0, 1));
}

TEST_CASE ("A rope hangs from its first bone, and comes to rest", "[puppet]") {
    auto model = arm (4, 100);
    model.simulated = true;
    model.chains = { { .joints = { 0, 1, 2, 3 }, .length = 300, .rope = true } };
    auto& end = model.bones[3].dynamics;
    end.gravity = end.freeEnd = true;
    end.mass = 600;
    std::vector<glm::mat4> skin;
    PuppetModel::Simulation state;
    for (int frame = 0; frame < 3000; ++frame) {
	model.evaluateSkinning ({}, frame / 60.0, skin, &state);
    }
    REQUIRE (glm::length (placeOf (model, skin, 0)) < 1e-3f);
    REQUIRE (glm::distance (placeOf (model, skin, 3), glm::vec2 (0, -300)) < 15);
    // Its bones keep their distances, and point along it
    REQUIRE (std::abs (glm::distance (placeOf (model, skin, 1), placeOf (model, skin, 2)) - 100) < 2);
    REQUIRE (std::abs (angleOf (skin[1]) + 1.5708f) < 0.1f);

    // One whose end is held sags between the two
    end.freeEnd = false;
    model.controllers = { { 3, 0, glm::translate (glm::mat4 (1), { 200, 0, 0 }) } };
    state = {};
    for (int frame = 0; frame < 3000; ++frame) {
	model.evaluateSkinning ({}, frame / 60.0, skin, &state);
    }
    REQUIRE (glm::distance (placeOf (model, skin, 3), glm::vec2 (200, 0)) < 1);
    REQUIRE (placeOf (model, skin, 1).y < -50);
}

TEST_CASE ("A joint of a chain turns no further than its limits", "[puppet]") {
    auto model = arm (3, 100);
    model.chains = { { .joints = { 0, 1, 2 }, .length = 200 } };
    model.controllers = {
	{ 2, 0, glm::translate (glm::mat4 (1), { 50, 0, 0 }) },
	{ 2, 1, glm::translate (glm::mat4 (1), { 60, 500, 0 }) },
    };
    model.bones[1].dynamics.limitJoint = true;
    model.bones[1].dynamics.minimumJoint = -0.5f;
    model.bones[1].dynamics.maximumJoint = 0;
    std::vector<glm::mat4> skin;
    model.evaluateSkinning ({}, 0, skin);
    REQUIRE (angleOf (skin[1]) - angleOf (skin[0]) > -0.51f);
    REQUIRE (angleOf (skin[1]) - angleOf (skin[0]) < 0.01f);
}

TEST_CASE ("A blend rule takes a bone to another, by as much as its clip says", "[puppet]") {
    auto model = arm (3, 100);
    // The first bone follows the last, which hangs on another
    model.bones[0].bindTransform.position = { 0, 50, 0 };
    model.rules = { { 0, 2, false } };
    model.bones[1].parent = -1;
    PuppetModel::Clip clip;
    clip.frameCount = 1;
    clip.rules = { { 0.5f, 0.5f } };
    std::vector<glm::mat4> skin;
    model.order = { 1, 2, 0 };
    model.evaluateSkinning ({ { .clip = &clip, .additive = false } }, 0, skin);
    const auto end = placeOf (model, skin, 2);
    REQUIRE (glm::distance (placeOf (model, skin, 0), end / 2.0f) < 1);
}

TEST_CASE ("Clips fade, reorder and reshape a puppet", "[puppet]") {
    auto model = arm (2, 100);
    model.positions = { { 0, 0, 0 }, { 100, 0, 0 } };
    model.blendIndices = { { 0, 0, 0, 0 }, { 1, 0, 0, 0 } };
    model.blendWeights = { { 1, 0, 0, 0 }, { 1, 0, 0, 0 } };
    model.parts = { { 0, 0, 3 }, { 1, 3, 3 } };
    model.priorities = { 0, 100 };
    model.morphSets = { { .rows = { 0, 1 }, .morphs = { { .offsets = { { 0, 10, 0 } }, .alphas = { 0.5f } } } } };
    PuppetModel::Clip clip;
    clip.frameCount = 1;
    clip.alphas = { { 1, 1 }, { 0.5f, 0.5f } };
    clip.priorities = { { 200, 200 }, { 0, 0 } };
    clip.morphs = { { 0, 0, { 1, 1 } } };
    std::vector<glm::mat4> skin;
    const std::vector<PuppetModel::ActiveLayer> layers { { .clip = &clip, .additive = false } };
    model.evaluateSkinning (layers, 0, skin);
    PuppetModel::Surface surface;
    model.evaluateSurface (layers, 0, surface);
    REQUIRE (surface.order == std::vector<uint32_t> { 1, 0 });
    std::vector<glm::vec3> places;
    std::vector<float> alphas;
    model.skinPositions (skin, places, &surface, &alphas);
    REQUIRE (glm::distance (places[1], glm::vec3 (100, 10, 0)) < 1e-3f);
    REQUIRE (alphas[0] == 1);
    REQUIRE (std::abs (alphas[1] - 0.25f) < 1e-3f);
}

TEST_CASE ("A 3D model's bone hangs down whichever way it is turned", "[puppet]") {
    auto model = arm (1, 0);
    model.simulated = model.solid = true;
    auto& bone = model.bones[0].dynamics;
    bone.rotate = bone.gravity = true;
    bone.spatialTip = { 0, 0, 1 };
    std::vector<glm::mat4> skin;
    PuppetModel::Simulation state;
    for (int frame = 0; frame < 2400; ++frame) {
	model.evaluateSkinning ({}, frame / 60.0, skin, &state);
    }
    REQUIRE ((skin[0] * glm::vec4 (0, 0, 1, 0)).y < -0.95f);
}
