#pragma once

#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace WallpaperEngine::Render::Objects {

/** How a point's handles are set, as scene.json numbers them */
enum class PathHandles { Auto = 0, Mirror = 1, Independent = 2, Corner = 3 };

struct PathCurvePoint {
    glm::vec3 position = {};
    /** Handles, relative to the position */
    glm::vec3 incoming = {};
    glm::vec3 outgoing = {};
    PathHandles handles = PathHandles::Auto;
};

/** Where a curve is, and the unit vector it heads along */
struct PathPose {
    glm::vec3 position = {};
    glm::vec3 tangent = { 1.0f, 0.0f, 0.0f };
};

/**
 * The curve of a path layer, in the path's own space with y up, as Wallpaper Engine 2.9.74 evaluates it. Places
 * on it are given by distance or by progress, the part of its length from 0 to 1.
 */
class PathCurve {
public:
    /** A place on the flattened curve, and how far along it is */
    struct Sample {
	glm::vec3 position = {};
	glm::vec3 tangent = {};
	float distance = 0.0f;
    };

    PathCurve () = default;
    /** @param quality 0 to 2: how closely straight lines follow the curve */
    PathCurve (std::vector<PathCurvePoint> points, bool closed, int quality);

    [[nodiscard]] bool isClosed () const { return m_closed; }
    [[nodiscard]] float getLength () const { return m_samples.empty () ? 0.0f : m_samples.back ().distance; }
    [[nodiscard]] const std::vector<Sample>& getSamples () const { return m_samples; }
    /** The points with the handles worked out for the ones that set none of their own */
    [[nodiscard]] const std::vector<PathCurvePoint>& getPoints () const { return m_points; }

    /**
     * The pose at a part of the length. An open curve stops at its ends, and a closed one goes on around
     * unless `around` is off.
     */
    [[nodiscard]] PathPose at (float progress, bool around = true) const;

    /**
     * The distances something `length` long covers at `progress` (FUN_140297f90). On an open curve it slides
     * in from before the start and out past the end, unless told to stay on the curve there.
     */
    [[nodiscard]] glm::vec2 span (float progress, float length, bool stayAtStart, bool stayAtEnd) const;

private:
    void solveHandles ();
    void add (const glm::vec3& position, glm::vec3 tangent);
    void flatten (const glm::vec3 (&curve)[4], int depth, const glm::vec2& tolerance);

    std::vector<PathCurvePoint> m_points = {};
    std::vector<Sample> m_samples = {};
    bool m_closed = false;
};

} // namespace WallpaperEngine::Render::Objects
