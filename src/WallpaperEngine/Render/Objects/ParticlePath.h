#pragma once

#include "PathCurve.h"

#include <algorithm>
#include <functional>
#include <glm/geometric.hpp>
#include <limits>
#include <vector>

namespace WallpaperEngine::Render::Objects {
/**
 * A path layer's curve where a particle system sees it, measured there, so particles keep an even speed on a path
 * that is stretched.
 */
class ParticlePath {
public:
    ParticlePath () = default;

    /** @param place Takes a point of the path layer to the particles' space */
    ParticlePath (const PathCurve& curve, const std::function<glm::vec3 (const glm::vec3&)>& place) :
	m_closed (curve.isClosed ()) {
	const auto& samples = curve.getSamples ();
	if (samples.empty ()) {
	    return;
	}
	// Every particle may search it on every step, so a very long path is followed in less detail
	constexpr size_t most = 512;
	const size_t last = samples.size () - 1, stride = last / most + 1;
	for (size_t i = 0; i <= last; i = i == last ? last + 1 : std::min (i + stride, last)) {
	    const glm::vec3 point = place (samples[i].position);
	    m_distances.push_back (
		m_points.empty () ? 0.0f : m_distances.back () + glm::distance (m_points.back (), point)
	    );
	    m_points.push_back (point);
	}
    }

    [[nodiscard]] bool empty () const { return m_points.size () < 2 || this->length () <= 0.0f; }
    [[nodiscard]] bool closed () const { return m_closed; }
    [[nodiscard]] float length () const { return m_distances.empty () ? 0.0f : m_distances.back (); }

    [[nodiscard]] PathPose at (const float progress) const {
	const float target = std::clamp (progress, 0.0f, 1.0f) * this->length ();
	const auto after = std::upper_bound (m_distances.begin () + 1, m_distances.end () - 1, target);
	const size_t next = static_cast<size_t> (after - m_distances.begin ());
	const float span = m_distances[next] - m_distances[next - 1];
	const float t = span > 0.0f ? (target - m_distances[next - 1]) / span : 0.0f;
	const glm::vec3 step = m_points[next] - m_points[next - 1];
	return { m_points[next - 1] + step * t, span > 0.0f ? step / span : glm::vec3 (1.0f, 0.0f, 0.0f) };
    }

    /** The progress of the point nearest to `point` between `from` and `to`. */
    [[nodiscard]] float nearest (const glm::vec3& point, const float from, const float to) const {
	const float low = std::min (from, to) * this->length (), high = std::max (from, to) * this->length ();
	float best = std::clamp (from, 0.0f, 1.0f), bestDistance = std::numeric_limits<float>::max ();
	for (size_t i = 1; i < m_points.size (); i++) {
	    const float start = m_distances[i - 1], span = m_distances[i] - start;
	    if (span <= 0.0f || start + span < low || start > high) {
		continue;
	    }
	    const glm::vec3 step = m_points[i] - m_points[i - 1];
	    const float t = glm::dot (point - m_points[i - 1], step) / (span * span);
	    const float along = std::clamp (start + std::clamp (t, 0.0f, 1.0f) * span, low, high);
	    const glm::vec3 away = m_points[i - 1] + step * ((along - start) / span) - point;
	    if (const float distance = glm::dot (away, away); distance < bestDistance) {
		bestDistance = distance;
		best = along / this->length ();
	    }
	}
	return best;
    }

private:
    std::vector<glm::vec3> m_points;
    std::vector<float> m_distances;
    bool m_closed = false;
};
} // namespace WallpaperEngine::Render::Objects
