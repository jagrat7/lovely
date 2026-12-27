#include "PathCurve.h"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

using namespace WallpaperEngine::Render::Objects;

// Read from wallpaper64.exe 2.9.74: the handles from FUN_140295890, the curve from FUN_140295470, FUN_1402978a0
// and FUN_140297b20, and the pose from FUN_140298070
namespace {
constexpr float kEpsilon = 1e-7f;
/** Straight lines the whole curve may be split into */
constexpr size_t kMaxSegments = 0x10000;

float squared (const glm::vec3& v) { return glm::dot (v, v); }

bool isFinite (const glm::vec3& v) { return std::isfinite (v.x) && std::isfinite (v.y) && std::isfinite (v.z); }

/** The direction through a point between two chords, leaning towards the shorter one */
glm::vec3 direction (const glm::vec3& in, const float inLength, const glm::vec3& out, const float outLength) {
    if (inLength <= kEpsilon) {
	return outLength > kEpsilon ? out / outLength : glm::vec3 (0.0f);
    }
    if (outLength <= kEpsilon) {
	return in / inLength;
    }
    const float total = inLength + outLength;
    const glm::vec3 sum = in * (outLength / (total * inLength)) + out * (inLength / (total * outLength));
    const float length = glm::length (sum);
    return length <= kEpsilon ? glm::vec3 (0.0f) : sum / length;
}

/** The slope of a cubic, with a fallback where two of its points coincide */
glm::vec3 slope (const float t, const glm::vec3 (&c)[4]) {
    const float s = 1.0f - t;
    const glm::vec3 result
	= 3.0f * s * s * (c[1] - c[0]) + 6.0f * s * t * (c[2] - c[1]) + 3.0f * t * t * (c[3] - c[2]);
    if (squared (result) > kEpsilon) {
	return result;
    }
    const glm::vec3 inner = t < 0.5f ? c[2] - c[0] : c[3] - c[1];
    return squared (inner) > kEpsilon ? inner : c[3] - c[0];
}

/** How far a point is from the line between two others, squared */
float offLine (const glm::vec3& point, const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 line = to - from;
    const float length = squared (line);
    const float along = length <= kEpsilon ? 0.0f : std::clamp (glm::dot (point - from, line) / length, 0.0f, 1.0f);
    return squared (point - (from + line * along));
}

/** Whether two directions are nearly the same; `tolerance` is the largest squared sine */
bool aligned (const glm::vec3& a, const glm::vec3& b, const float tolerance) {
    return glm::dot (a, b) >= 0.0f && squared (glm::cross (a, b)) <= squared (a) * squared (b) * tolerance;
}
} // namespace

PathCurve::PathCurve (std::vector<PathCurvePoint> points, const bool closed, const int quality) :
    m_points (std::move (points)), m_closed (closed) {
    if (m_points.empty ()) {
	return;
    }
    solveHandles ();

    const size_t count = m_points.size ();
    const size_t segments = count < 2 ? 0 : count - (closed ? 0 : 1);
    int depth = 10;
    while (depth > 0 && segments * ((size_t { 1 } << depth) + 1) > kMaxSegments) {
	depth--;
    }
    const float scale = static_cast<float> (1 << (2 - std::clamp (quality, 0, 2)));
    const glm::vec2 tolerance = scale * scale * glm::vec2 (0.0625f, 0.0025f);

    if (segments == 0) {
	add (m_points.front ().position, { 1.0f, 0.0f, 0.0f });
    }
    for (size_t i = 0; i < segments; i++) {
	const auto& from = m_points[i];
	const auto& to = m_points[(i + 1) % count];
	const glm::vec3 curve[4]
	    = { from.position, from.position + from.outgoing, to.position + to.incoming, to.position };
	// A corner has one sample for each way it is seen from
	add (from.position, slope (0.0f, curve));
	flatten (curve, depth, tolerance);
    }
}

void PathCurve::solveHandles () {
    const size_t count = m_points.size ();
    // From the authored positions alone, so the order they are solved in doesn't matter
    for (size_t i = 0; i < count; i++) {
	auto& point = m_points[i];
	if (point.handles == PathHandles::Corner) {
	    point.incoming = point.outgoing = glm::vec3 (0.0f);
	    continue;
	}
	if (point.handles == PathHandles::Mirror) {
	    // A scene may write only one side
	    if (squared (point.outgoing) <= kEpsilon) {
		point.outgoing = -point.incoming;
	    }
	    point.incoming = -point.outgoing;
	    continue;
	}
	if (point.handles != PathHandles::Auto) {
	    continue;
	}

	const bool wraps = m_closed && count > 1;
	const auto* previous = i > 0 ? &m_points[i - 1] : wraps ? &m_points.back () : nullptr;
	const auto* next = i + 1 < count ? &m_points[i + 1] : wraps ? &m_points.front () : nullptr;
	glm::vec3 in = previous != nullptr ? point.position - previous->position : glm::vec3 (0.0f);
	glm::vec3 out = next != nullptr ? next->position - point.position : in;
	if (previous == nullptr) {
	    in = out;
	}
	const float inLength = glm::length (in), outLength = glm::length (out);

	glm::vec3 heading;
	// The ends of an open curve bend like the point next to them, mirrored over the chord between the two
	const auto mirrored = [] (const glm::vec3& tangent, const glm::vec3& chord) {
	    return -tangent + 2.0f * chord * glm::dot (tangent, chord);
	};
	if (previous == nullptr && !m_closed && count > 2 && outLength > kEpsilon) {
	    const glm::vec3 beyond = m_points[2].position - next->position;
	    heading = mirrored (direction (out, outLength, beyond, glm::length (beyond)), out / outLength);
	} else if (next == nullptr && !m_closed && count > 2 && inLength > kEpsilon) {
	    const glm::vec3 beyond = previous->position - m_points[count - 3].position;
	    heading = mirrored (direction (beyond, glm::length (beyond), in, inLength), in / inLength);
	} else {
	    heading = direction (in, inLength, out, outLength);
	}

	// A third of the chord on a straight line and more around a bend, so four points make a circle
	const auto reach = [&heading] (const glm::vec3& chord, const float length) {
	    const float cosine = std::clamp (glm::dot (heading, chord) / std::max (length, kEpsilon), 0.0f, 1.0f);
	    return length / ((cosine + 1.0f) * 1.5f);
	};
	point.incoming = -heading * reach (in, inLength);
	point.outgoing = heading * reach (out, outLength);
    }
}

void PathCurve::add (const glm::vec3& position, glm::vec3 tangent) {
    if (!isFinite (position)) {
	return;
    }
    const Sample* last = m_samples.empty () ? nullptr : &m_samples.back ();
    const float distance = last == nullptr ? 0.0f : last->distance + glm::distance (position, last->position);
    if (!std::isfinite (distance)) {
	return;
    }
    if (!isFinite (tangent) || squared (tangent) <= kEpsilon) {
	tangent = last == nullptr ? glm::vec3 (1.0f, 0.0f, 0.0f) : position - last->position;
	if (squared (tangent) <= kEpsilon) {
	    tangent = last == nullptr ? glm::vec3 (1.0f, 0.0f, 0.0f) : last->tangent;
	}
    }
    m_samples.push_back ({ .position = position, .tangent = glm::normalize (tangent), .distance = distance });
}

void PathCurve::flatten (const glm::vec3 (&c)[4], const int depth, const glm::vec2& tolerance) {
    const glm::vec3 chord = c[3] - c[0];
    const bool straight = offLine (c[1], c[0], c[3]) <= tolerance.x && offLine (c[2], c[0], c[3]) <= tolerance.x
	&& aligned (slope (0.0f, c), chord, tolerance.y) && aligned (slope (1.0f, c), chord, tolerance.y);
    if (depth == 0 || straight) {
	add (c[3], slope (1.0f, c));
	return;
    }
    const glm::vec3 ab = (c[0] + c[1]) * 0.5f, bc = (c[1] + c[2]) * 0.5f, cd = (c[2] + c[3]) * 0.5f;
    const glm::vec3 abc = (ab + bc) * 0.5f, bcd = (bc + cd) * 0.5f;
    const glm::vec3 middle = (abc + bcd) * 0.5f;
    flatten ({ c[0], ab, abc, middle }, depth - 1, tolerance);
    flatten ({ middle, bcd, cd, c[3] }, depth - 1, tolerance);
}

PathPose PathCurve::at (float progress, const bool around) const {
    if (m_samples.empty ()) {
	return {};
    }
    if (!std::isfinite (progress)) {
	progress = 0.0f;
    }
    progress = m_closed && around ? progress - std::floor (progress) : std::clamp (progress, 0.0f, 1.0f);

    const float distance = progress * getLength ();
    const auto after = std::ranges::lower_bound (m_samples, distance, {}, &Sample::distance);
    if (after == m_samples.begin () || after == m_samples.end ()) {
	const auto& end = after == m_samples.end () ? m_samples.back () : *after;
	return { end.position, end.tangent };
    }
    const auto& before = *std::prev (after);
    const float gap = after->distance - before.distance;
    const float amount = gap <= kEpsilon ? 0.0f : (distance - before.distance) / gap;
    const glm::vec3 tangent = glm::mix (before.tangent, after->tangent, amount);
    return { glm::mix (before.position, after->position, amount),
	     squared (tangent) <= kEpsilon ? after->tangent : glm::normalize (tangent) };
}

glm::vec2 PathCurve::span (const float progress, const float length, const bool stayAtStart, const bool stayAtEnd)
    const {
    const float amount = std::clamp (progress, 0.0f, 1.0f);
    const float total = getLength ();
    if (m_closed) {
	// The last frame of a loop is the first one again
	const float end = amount == 1.0f ? 0.0f : amount * total;
	return { end - length, end };
    }
    const glm::vec2 first = stayAtStart ? glm::vec2 (0.0f, length) : glm::vec2 (-length, 0.0f);
    const glm::vec2 last = stayAtEnd ? glm::vec2 (total - length, total) : glm::vec2 (total, total + length);
    return glm::mix (first, last, amount);
}
