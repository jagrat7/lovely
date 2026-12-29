#include "PuppetRope.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace WallpaperEngine::Render::Objects {

glm::mat4 aimBone (glm::mat4 matrix, const glm::vec2 from, const glm::vec2 to, const glm::vec2 place) {
    const float angle = std::atan2 (from.x * to.y - from.y * to.x, glm::dot (from, to));
    const float depth = matrix[3].z;
    matrix[3] = { 0, 0, 0, 1 };
    matrix = glm::rotate (glm::mat4 (1), angle, { 0, 0, 1 }) * matrix;
    matrix[3] = { place, depth, 1 };
    return matrix;
}

void swingRope (
    const PuppetModel::Chain& chain, const PuppetModel::Dynamics& end, const glm::mat4* target,
    const PuppetModel::Weather& weather, const glm::mat4& object, const float dt, PuppetModel::Simulation& state,
    std::vector<glm::mat4>& world
) {
    const size_t count = chain.joints.size ();
    if (std::abs (glm::determinant (glm::mat2 (object))) < 1e-8f) {
	return;
    }
    const auto toPuppet = glm::inverse (object);
    const auto inScene = [&] (const glm::vec2 place) { return glm::vec2 (object * glm::vec4 (place, 0, 1)); };
    const auto inPuppet = [&] (const glm::vec2 place) { return glm::vec2 (toPuppet * glm::vec4 (place, 0, 1)); };

    std::vector<glm::vec2> rest (count);
    std::vector<float> lengths (count);
    for (size_t i = 0; i < count; ++i) {
	rest[i] = world[chain.joints[i]][3];
	lengths[i] = i ? glm::distance (rest[i], rest[i - 1]) : 0;
    }
    if (state.rope.size () != world.size ()) {
	state.rope.assign (world.size (), glm::vec2 (NAN));
	state.ropeBefore = state.rope;
    }
    // A rope starts out where the animation has it
    if (!std::isfinite (state.rope[chain.joints.back ()].x)) {
	for (size_t i = 0; i < count; ++i) {
	    state.rope[chain.joints[i]] = state.ropeBefore[chain.joints[i]] = inScene (rest[i]);
	}
    }

    const size_t loose = end.freeEnd ? count : count - 1;
    // The puppet's own size says how strongly the scene pulls on it
    const float scale = (glm::length (glm::vec2 (object[0])) + glm::length (glm::vec2 (object[1]))) / 2;
    for (size_t i = 1; i < loose; ++i) {
	auto& place = state.rope[chain.joints[i]];
	auto& before = state.ropeBefore[chain.joints[i]];
	const auto speed = (place - before) * (1 - end.drag);
	const auto pull = (end.gravity ? weather.gravity * end.mass * scale : glm::vec2 (0)) + weather.wind * scale;
	before = place;
	place += speed + pull * dt * dt;
    }

    std::vector<glm::vec2> places (count);
    for (size_t i = 0; i < count; ++i) {
	places[i] = inPuppet (state.rope[chain.joints[i]]);
    }
    places[0] = rest[0];
    float stretch = 1;
    if (!end.freeEnd) {
	places[count - 1] = target ? glm::vec2 ((*target)[3]) : rest[count - 1];
	const float distance = glm::distance (places[0], places[count - 1]);
	const float length = std::max (chain.length, 1e-3f);
	if (distance > length && end.stretch) {
	    stretch = distance / length;
	} else if (distance > length) {
	    places[count - 1] = places[0] + (places[count - 1] - places[0]) * (length / distance);
	}
    }
    for (int round = 0; round < 10; ++round) {
	for (size_t i = 1; i < count; ++i) {
	    const auto along = places[i] - places[i - 1];
	    const float distance = glm::length (along);
	    const float apart = lengths[i] * stretch - distance;
	    if (std::abs (apart) < 1e-3f) {
		continue;
	    }
	    const auto direction = distance > 1e-2f ? along / distance : glm::vec2 (0, -1);
	    const bool firstStays = i == 1, lastStays = i == count - 1 && !end.freeEnd;
	    if (firstStays && !lastStays) {
		places[i] += direction * apart;
	    } else if (lastStays && !firstStays) {
		places[i - 1] -= direction * apart;
	    } else if (!firstStays) {
		places[i] += direction * apart * 0.5f;
		places[i - 1] -= direction * apart * 0.5f;
	    }
	}
    }

    for (size_t i = 0; i < count; ++i) {
	state.rope[chain.joints[i]] = inScene (places[i]);
    }
    for (size_t i = 0; i + 1 < count; ++i) {
	auto& matrix = world[chain.joints[i]];
	matrix = aimBone (matrix, rest[i + 1] - rest[i], places[i + 1] - places[i], places[i]);
    }
    auto& last = world[chain.joints[count - 1]];
    if (end.freeEnd) {
	last = aimBone (
	    last, rest[count - 1] - rest[count - 2], places[count - 1] - places[count - 2], places[count - 1]
	);
    } else {
	last = target ? *target : last;
	last[3] = { places[count - 1], last[3].z, 1 };
    }
}

} // namespace WallpaperEngine::Render::Objects
