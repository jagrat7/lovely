#pragma once

#include "WallpaperEngine/Data/Model/ParticleFields.h"

#include <algorithm>
#include <functional>
#include <glm/geometric.hpp>
#include <limits>
#include <vector>

namespace WallpaperEngine::Render::Utils {
/** A path measured along its length, so progress from 0 to 1 moves at an even speed. */
class PathCurve {
public:
    struct Sample {
	glm::vec3 position { 0.0f };
	glm::vec3 tangent { 1.0f, 0.0f, 0.0f };
    };

    PathCurve () = default;

    /** @param place Takes a point of the path to the space the curve is used in */
    PathCurve (const Data::Model::PathShape& shape, const std::function<glm::vec3 (const glm::vec3&)>& place) :
	m_closed (shape.closed) {
	const size_t count = shape.points.size ();
	if (count < 2) {
	    return;
	}
	static constexpr int STEPS[] = { 12, 32, 64 };
	const int steps = STEPS[std::clamp (shape.quality, 0, 2)];
	const size_t segments = shape.closed ? count : count - 1;
	for (size_t i = 0; i < segments; i++) {
	    const auto& from = shape.points[i];
	    const auto& to = shape.points[(i + 1) % count];
	    const glm::vec3 a = place (from.position), b = place (from.position + from.outgoing);
	    const glm::vec3 c = place (to.position + to.incoming), d = place (to.position);
	    for (int step = i == 0 ? 0 : 1; step <= steps; step++) {
		const float t = static_cast<float> (step) / static_cast<float> (steps), s = 1.0f - t;
		this->add (s * s * s * a + 3.0f * s * s * t * b + 3.0f * s * t * t * c + t * t * t * d);
	    }
	}
    }

    [[nodiscard]] bool empty () const { return this->m_points.size () < 2 || this->length () <= 0.0f; }
    [[nodiscard]] bool closed () const { return this->m_closed; }
    [[nodiscard]] float length () const { return this->m_distances.empty () ? 0.0f : this->m_distances.back (); }

    [[nodiscard]] Sample at (const float progress) const {
	const float target = std::clamp (progress, 0.0f, 1.0f) * this->length ();
	const auto after = std::upper_bound (this->m_distances.begin () + 1, this->m_distances.end () - 1, target);
	const size_t next = static_cast<size_t> (after - this->m_distances.begin ());
	const float span = this->m_distances[next] - this->m_distances[next - 1];
	const float t = span > 0.0f ? (target - this->m_distances[next - 1]) / span : 0.0f;
	const glm::vec3 step = this->m_points[next] - this->m_points[next - 1];
	return { this->m_points[next - 1] + step * t, span > 0.0f ? step / span : glm::vec3 (1.0f, 0.0f, 0.0f) };
    }

    /** The progress of the point nearest to `point` between `from` and `to`. */
    [[nodiscard]] float nearest (const glm::vec3& point, const float from, const float to) const {
	const float low = std::min (from, to) * this->length (), high = std::max (from, to) * this->length ();
	float best = std::clamp (from, 0.0f, 1.0f), bestDistance = std::numeric_limits<float>::max ();
	for (size_t i = 1; i < this->m_points.size (); i++) {
	    const float start = this->m_distances[i - 1], span = this->m_distances[i] - start;
	    if (span <= 0.0f || start + span < low || start > high) {
		continue;
	    }
	    const glm::vec3 step = this->m_points[i] - this->m_points[i - 1];
	    const float t = glm::dot (point - this->m_points[i - 1], step) / (span * span);
	    const float along = std::clamp (start + std::clamp (t, 0.0f, 1.0f) * span, low, high);
	    const glm::vec3 away = this->m_points[i - 1] + step * ((along - start) / span) - point;
	    if (const float distance = glm::dot (away, away); distance < bestDistance) {
		bestDistance = distance;
		best = along / this->length ();
	    }
	}
	return best;
    }

private:
    void add (const glm::vec3& point) {
	this->m_distances.push_back (
	    this->m_points.empty () ? 0.0f : this->m_distances.back () + glm::distance (this->m_points.back (), point)
	);
	this->m_points.push_back (point);
    }

    std::vector<glm::vec3> m_points;
    std::vector<float> m_distances;
    bool m_closed = false;
};
} // namespace WallpaperEngine::Render::Utils
