#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "WallpaperEngine/Render/Objects/PathCurve.h"
#include "WallpaperEngine/Render/Objects/PathStrip.h"

using namespace WallpaperEngine::Render::Objects;
using Catch::Approx;

namespace {
PathCurve through (const std::vector<glm::vec2>& positions, const bool closed, const PathHandles handles = PathHandles::Auto) {
    std::vector<PathCurvePoint> points;
    for (const auto& position : positions) {
	points.push_back ({ .position = { position, 0.0f }, .handles = handles });
    }
    return { std::move (points), closed, 1 };
}

const std::vector<glm::vec2> kSquare { { -100, 0 }, { 0, 100 }, { 100, 0 }, { 0, -100 } };
} // namespace

TEST_CASE ("Four automatic points make a circle") {
    const auto circle = through (kSquare, true);
    CHECK (circle.getLength () == Approx (2.0 * M_PI * 100.0).epsilon (0.001));
    for (float progress = 0.0f; progress < 1.0f; progress += 0.05f) {
	const auto pose = circle.at (progress);
	CHECK (glm::length (pose.position) == Approx (100.0f).epsilon (0.002));
	CHECK (std::abs (glm::dot (pose.tangent, pose.position)) < 1.0f);
    }
}

TEST_CASE ("Progress measures distance, not points") {
    const auto line = through ({ { 0, 0 }, { 10, 0 }, { 100, 0 } }, false, PathHandles::Corner);
    CHECK (line.at (0.5f).position.x == Approx (50.0f));
    CHECK (line.at (-1.0f).position.x == Approx (0.0f));
    CHECK (line.at (2.0f).position.x == Approx (100.0f));
}

TEST_CASE ("A closed curve goes on around, and its end is its start") {
    const auto square = through (kSquare, true, PathHandles::Corner);
    CHECK (square.at (1.0f).position == square.at (0.0f).position);
    CHECK (glm::distance (square.at (1.25f).position, square.at (0.25f).position) < 0.01f);
    CHECK (glm::distance (square.at (-0.25f).position, square.at (0.75f).position) < 0.01f);
}

TEST_CASE ("A mirrored point takes the handle a scene leaves out from the other one") {
    std::vector<PathCurvePoint> points (2);
    points[0].handles = points[1].handles = PathHandles::Mirror;
    points[0].incoming = { -30.0f, 10.0f, 0.0f };
    points[1].position = { 100.0f, 0.0f, 0.0f };
    points[1].outgoing = { 5.0f, 0.0f, 0.0f };
    const PathCurve curve (std::move (points), false, 1);
    CHECK (curve.getPoints ()[0].outgoing == glm::vec3 (30.0f, -10.0f, 0.0f));
    CHECK (curve.getPoints ()[1].incoming == glm::vec3 (-5.0f, 0.0f, 0.0f));
}

TEST_CASE ("Curves of one point or none stay finite") {
    CHECK (PathCurve ({}, true, 1).at (0.5f).position == glm::vec3 (0.0f));
    CHECK (through ({ { 3, 4 } }, false).at (0.5f).position == glm::vec3 (3.0f, 4.0f, 0.0f));
    CHECK (through ({ { 3, 4 }, { 3, 4 } }, true).getLength () == 0.0f);
}

TEST_CASE ("A layer of fixed length slides along an open path or stays on it") {
    const auto line = through ({ { 0, 0 }, { 100, 0 } }, false, PathHandles::Corner);
    CHECK (line.span (0.0f, 20.0f, true, true) == glm::vec2 (0.0f, 20.0f));
    CHECK (line.span (1.0f, 20.0f, true, true) == glm::vec2 (80.0f, 100.0f));
    CHECK (line.span (0.0f, 20.0f, false, false) == glm::vec2 (-20.0f, 0.0f));
    CHECK (line.span (1.0f, 20.0f, false, false) == glm::vec2 (100.0f, 120.0f));
}

TEST_CASE ("A ribbon has the layer's width and its picture from end to end") {
    const auto line = through ({ { 0, 0 }, { 100, 0 } }, false, PathHandles::Corner);
    const auto ribbon = pathStrip (line, { .progress = 0.5f, .width = 10.0f, .length = 20.0f });
    REQUIRE (ribbon.size () == 4);
    CHECK (glm::distance (ribbon[0].position, glm::vec3 (40.0f, 5.0f, 0.0f)) < 0.001f);
    CHECK (glm::distance (ribbon[1].position, glm::vec3 (40.0f, -5.0f, 0.0f)) < 0.001f);
    CHECK (glm::distance (ribbon[3].position, glm::vec3 (60.0f, -5.0f, 0.0f)) < 0.001f);
    CHECK (ribbon[0].uv == glm::vec2 (0.0f, 0.0f));
    CHECK (ribbon[3].uv == glm::vec2 (1.0f, 1.0f));
}

TEST_CASE ("A ribbon crosses the point where a closed path meets itself") {
    const auto square = through (kSquare, true, PathHandles::Corner);
    const auto ribbon = pathStrip (square, { .progress = 0.05f, .width = 10.0f, .length = 100.0f });
    REQUIRE (ribbon.size () > 4);
    CHECK (ribbon.front ().distance == Approx (0.0f));
    CHECK (ribbon.back ().distance == Approx (100.0f));
    for (size_t i = 2; i < ribbon.size (); i++) {
	CHECK (ribbon[i].uv.x >= ribbon[i - 2].uv.x);
    }
}

TEST_CASE ("A reveal shows all of the layer at the end and none at the start, feather included") {
    CHECK (pathReveal (0.0f, 20.0f, 100.0f) == glm::vec2 (0.0f, 20.0f));
    CHECK (pathReveal (1.0f, 20.0f, 100.0f) == glm::vec2 (100.0f, 0.0f));
}
