#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "WallpaperEngine/Render/Utils/PathCurve.h"

using Catch::Matchers::WithinAbs;
using WallpaperEngine::Data::Model::ParticleFields;
using WallpaperEngine::Data::Model::PathShape;
using WallpaperEngine::Render::Utils::PathCurve;

namespace {
const auto SAME = [] (const glm::vec3& point) { return point; };
const glm::vec3 NONE (0.0f);

// a long side and a short one, with a corner between them
const PathShape CORNER {
    .points = { { { 0, 0, 0 }, NONE, NONE }, { { 300, 0, 0 }, NONE, NONE }, { { 300, 100, 0 }, NONE, NONE } }
};
} // namespace

TEST_CASE ("A path moves at an even speed over segments of different lengths") {
    const PathCurve curve (CORNER, SAME);
    CHECK_THAT (curve.length (), WithinAbs (400.0, 1e-2));
    CHECK_THAT (curve.at (0.5f).position.x, WithinAbs (200.0, 0.5));
    CHECK_THAT (curve.at (0.5f).tangent.x, WithinAbs (1.0, 1e-3));
    CHECK_THAT (curve.at (1.0f).position.y, WithinAbs (100.0, 1e-2));
    CHECK_THAT (curve.at (1.0f).tangent.y, WithinAbs (1.0, 1e-3));
}

TEST_CASE ("The nearest point of a path stays inside the part asked for") {
    const PathCurve curve (CORNER, SAME);
    CHECK_THAT (curve.nearest ({ 100, -50, 0 }, 0.0f, 1.0f), WithinAbs (0.25, 1e-3));
    CHECK_THAT (curve.nearest ({ 100, -50, 0 }, 0.5f, 1.0f), WithinAbs (0.5, 1e-3));
    CHECK_THAT (curve.nearest ({ 100, -50, 0 }, 1.0f, 0.5f), WithinAbs (0.5, 1e-3));
}

TEST_CASE ("A path without a length is empty") {
    CHECK (PathCurve ().empty ());
    CHECK (PathCurve ({ .points = { { NONE, NONE, NONE }, { NONE, NONE, NONE } } }, SAME).empty ());
}

TEST_CASE ("Particle fields read numbers, vectors and lists as a file writes them") {
    const ParticleFields fields (
	"test",
	{ { "max", "12.5" }, { "size", "3" }, { "axis", "1 2 3" }, { "colors", "1 0 0;0 1 0" }, { "flags", "5" } }
    );
    CHECK (fields.number ("max", 0.0f) == 12.5f);
    CHECK (fields.number ("axis2", 7.0f) == 7.0f);
    CHECK (fields.vector ("size", NONE) == glm::vec3 (3.0f));
    CHECK (fields.vector ("axis", NONE) == glm::vec3 (1, 2, 3));
    CHECK (fields.vectors ("colors").size () == 2);
    CHECK (fields.flag (4));
    CHECK_FALSE (fields.flag (2));
}
