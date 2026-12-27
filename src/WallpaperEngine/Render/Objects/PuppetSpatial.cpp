#include "PuppetRope.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace WallpaperEngine::Render::Objects {

namespace {
/** A turn as its axis, as long as its angle, and back. */
glm::quat turnBy (const glm::vec3 turn) {
    const float angle = glm::length (turn);
    return angle > 1e-6f ? glm::angleAxis (angle, turn / angle) : glm::quat (1, 0, 0, 0);
}

glm::vec3 turnOf (glm::quat turn) {
    if (turn.w < 0) {
	turn = -turn;
    }
    const glm::vec3 axis (turn.x, turn.y, turn.z);
    const float length = glm::length (axis);
    return length > 1e-6f ? axis / length * 2.0f * std::atan2 (length, turn.w) : glm::vec3 (0);
}
} // namespace

glm::mat4 swingInSpace (
    const PuppetModel::Dynamics& d, PuppetModel::SpatialMotion& m, const glm::mat4& world, const float scale,
    const float dt
) {
    if (std::abs (glm::determinant (glm::mat3 (world))) < 1e-12f) {
	m = {};
	return glm::mat4 (1);
    }
    const glm::vec3 anchor (world[3]);
    const glm::mat3 toBone = glm::inverse (glm::mat3 (world));
    const glm::vec3 behind = toBone * (glm::vec3 (m.world * glm::vec4 (d.spatialTip, 1)) - anchor);
    const glm::vec3 pose = turnBy (m.turn) * d.spatialTip;
    glm::vec3 reach = pose + toBone * m.offset;
    if (d.gravity) {
	const glm::vec3 fall = toBone * d.spatialGravity * d.gravityStrength * scale;
	const glm::vec3 along = pose / std::max (glm::length (pose), 1e-6f);
	reach -= fall - along * glm::dot (along, fall);
	if (d.translate) {
	    m.velocity += d.spatialGravity * d.gravityStrength * scale * dt * 1000.0f;
	}
    }
    if (d.rotate && dt > 0) {
	const glm::vec3 axis = glm::cross (reach, behind);
	const float sine = glm::length (axis);
	// As a share of the tip, in hundredths: a model's units say nothing about how large it is
	const float distance = std::min (glm::length (reach - behind) / std::max (glm::length (d.spatialTip), 1e-6f) * 100, 900 * dt);
	if (sine > 1e-9f) {
	    m.spin += axis / sine * std::atan2 (sine, glm::dot (reach, behind))
		* std::min (1.0f, distance * glm::radians (d.rotationInertia));
	}
	if (d.spring) {
	    m.spin -= m.turn * std::min (1.0f, glm::radians (d.rotationStiffness) * dt);
	}
	if (d.limitSpin) {
	    const float most = glm::radians (d.maximumSpin);
	    m.spin = glm::clamp (m.spin, glm::vec3 (-most), glm::vec3 (most));
	}
	for (int i = 0; i < 3; ++i) {
	    if (d.lockTurn[i]) {
		m.spin[i] = 0;
	    }
	}
	m.turn = turnOf (turnBy (m.spin * std::min (1.0f, 60 * dt)) * turnBy (m.turn));
	for (int i = 0; i < 3; ++i) {
	    if (d.lockTurn[i]) {
		m.turn[i] = 0;
	    }
	    if (d.limitAngle) {
		const float limited = std::clamp (m.turn[i], d.lowestTurn[i], std::max (d.lowestTurn[i], d.highestTurn[i]));
		m.spin[i] += limited - m.turn[i];
		m.turn[i] = limited;
	    }
	}
	m.spin *= 1 - std::min (1.0f, d.rotationFriction * dt);
    }
    if (d.translate && dt > 0) {
	m.offset -= (m.offset + anchor - glm::vec3 (m.world[3])) * d.translationInertia;
	if (d.spring) {
	    m.velocity -= m.offset * d.translationStiffness * dt;
	}
	m.offset += m.velocity * dt;
	for (int i = 0; i < 3; ++i) {
	    const glm::vec3 line (world[i]);
	    if (d.lockMove[i]) {
		m.offset -= line * glm::dot (m.offset, line) / glm::dot (line, line);
	    }
	}
	const float limit = d.maximumDistance * scale;
	if (limit > 0 && glm::length (m.offset) > limit) {
	    m.offset = glm::normalize (m.offset) * limit;
	}
	m.velocity *= 1 - std::min (1.0f, d.translationFriction * dt);
    }
    return glm::translate (glm::mat4 (1), toBone * m.offset) * glm::mat4_cast (turnBy (m.turn));
}

} // namespace WallpaperEngine::Render::Objects
