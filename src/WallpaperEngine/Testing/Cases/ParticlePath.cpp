#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "WallpaperEngine/Data/Model/ParticleFields.h"
#include "WallpaperEngine/Render/Objects/ParticlePath.h"

using Catch::Matchers::WithinAbs;
using WallpaperEngine::Data::Model::ParticleFields;
using namespace WallpaperEngine::Render::Objects;

namespace {
// a side of 150 and one of 100 with a corner between them, in a layer twice as wide
ParticlePath corner () {
    const auto point = [] (const float x, const float y) {
	return PathCurvePoint { .position = { x, y, 0.0f }, .handles = PathHandles::Corner };
    };
    return { PathCurve ({ point (0, 0), point (150, 0), point (150, 100) }, false, 1),
	     [] (const glm::vec3& at) { return at * glm::vec3 (2, 1, 1); } };
}
} // namespace

TEST_CASE ("Particles keep an even speed on a stretched path") {
    const auto path = corner ();
    CHECK_THAT (path.length (), WithinAbs (400.0, 0.1));
    CHECK_THAT (path.at (0.5f).position.x, WithinAbs (200.0, 0.5));
    CHECK_THAT (path.at (0.5f).tangent.x, WithinAbs (1.0, 1e-3));
    CHECK_THAT (path.at (1.0f).position.y, WithinAbs (100.0, 0.1));
    CHECK_THAT (path.at (1.0f).tangent.y, WithinAbs (1.0, 1e-3));
}

TEST_CASE ("The nearest point of a path stays inside the part asked for") {
    const auto path = corner ();
    CHECK_THAT (path.nearest ({ 100, -50, 0 }, 0.0f, 1.0f), WithinAbs (0.25, 1e-3));
    CHECK_THAT (path.nearest ({ 100, -50, 0 }, 0.5f, 1.0f), WithinAbs (0.5, 1e-3));
    CHECK_THAT (path.nearest ({ 100, -50, 0 }, 1.0f, 0.5f), WithinAbs (0.5, 1e-3));
}

TEST_CASE ("A path of a great many points keeps its shape and both ends") {
    std::vector<PathCurvePoint> points;
    for (int i = 0; i <= 5000; i++) {
	points.push_back ({ .position = { static_cast<float> (i), 0.0f, 0.0f }, .handles = PathHandles::Corner });
    }
    const ParticlePath path (PathCurve (std::move (points), false, 1), [] (const glm::vec3& at) { return at; });
    CHECK_THAT (path.length (), WithinAbs (5000.0, 1.0));
    CHECK_THAT (path.at (0.0f).position.x, WithinAbs (0.0, 1e-3));
    CHECK_THAT (path.at (1.0f).position.x, WithinAbs (5000.0, 1e-3));
    CHECK_THAT (path.nearest ({ 1250, 30, 0 }, 0.0f, 1.0f), WithinAbs (0.25, 1e-3));
}

TEST_CASE ("A path without points is empty") { CHECK (ParticlePath ().empty ()); }

TEST_CASE ("Particle fields read numbers, vectors and lists as a file writes them") {
    const ParticleFields fields (
	"test",
	{ { "max", "12.5" }, { "size", "3" }, { "axis", "1 2 3" }, { "colors", "1 0 0;0 1 0" }, { "flags", "5" } }
    );
    CHECK (fields.number ("max", 0.0f) == 12.5f);
    CHECK (fields.number ("missing", 7.0f) == 7.0f);
    CHECK (fields.vector ("size", glm::vec3 (0.0f)) == glm::vec3 (3.0f));
    CHECK (fields.vector ("axis", glm::vec3 (0.0f)) == glm::vec3 (1, 2, 3));
    CHECK (fields.vectors ("colors").size () == 2);
    CHECK (fields.flag (4));
    CHECK_FALSE (fields.flag (2));
}
