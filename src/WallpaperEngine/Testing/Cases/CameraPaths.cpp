#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "WallpaperEngine/Data/Parsers/CameraParser.h"
#include "WallpaperEngine/Render/CameraSequence.h"

using Catch::Matchers::WithinAbs;
using WallpaperEngine::Data::JSON::JSON;
using WallpaperEngine::Data::Model::AnimationMode;
using WallpaperEngine::Data::Model::CameraPath;
using WallpaperEngine::Data::Parsers::CameraParser;
using WallpaperEngine::Render::CameraPose;
using WallpaperEngine::Render::CameraSequence;

namespace {
CameraPath path (const char* json) { return CameraParser::parsePath (JSON::parse (json)).value (); }

/** A path of `length` frames at 10 fps whose eye stays at x = `eye`. */
CameraPath shot (const float eye, const float length, const AnimationMode mode = AnimationMode::Single) {
    CameraPath result;
    result.clock.fps = 10.0f;
    result.clock.length = length;
    result.clock.mode = mode;
    result.eye = result.clock;
    result.eye.channels = { { { .frame = 0.0f, .value = eye } }, {}, {} };
    return result;
}

size_t first (size_t) { return 0; }
float eyeOf (const CameraSequence& sequence) { return sequence.pose (CameraPose {}).eye.x; }
} // namespace

TEST_CASE ("a 2.9 camera path keys what it names and leaves the rest to the camera", "[camera]") {
    const std::vector<CameraPath> paths { path (R"({
	"id": 7, "name": "Fly in",
	"options": { "fps": 10, "length": 20, "mode": "single" },
	"eye": {
	    "c0": [{ "frame": 0, "value": 0, "front": { "enabled": true, "x": 0, "y": 0 } },
		   { "frame": 20, "value": 8, "back": { "enabled": true, "x": 0, "y": 0 } }],
	    "c1": [{ "frame": 0, "value": 2 }],
	    "c2": [{ "frame": 0, "value": 5 }]
	},
	"fov": [{ "frame": 0, "value": 30 }]
    })") };
    CHECK (paths[0].id == "7");
    CHECK (paths[0].name == "Fly in");

    CameraSequence sequence (paths, {}, first);
    sequence.advance (1.0);
    const CameraPose rest { .center = { 1.0f, 1.0f, 1.0f }, .fov = 70.0f };
    const CameraPose pose = sequence.pose (rest);
    CHECK_THAT (pose.eye.x, WithinAbs (4.0f, 1e-3f));
    CHECK (pose.eye.y == 2.0f);
    CHECK (pose.eye.z == 5.0f);
    CHECK (pose.fov == 30.0f);
    CHECK (pose.center == rest.center);
}

TEST_CASE ("an older path moves straight between its timed transforms", "[camera]") {
    const std::vector<CameraPath> paths { path (R"({ "duration": 30, "name": "", "transforms": [
	{ "center": "0 0 0", "eye": "-2 1 4", "timestamp": 0, "up": "0 1 0" },
	{ "center": "0 0 2", "eye": "2 1 4", "timestamp": 30, "up": "0 1 0" } ] })") };
    CameraSequence sequence (paths, {}, first);
    sequence.advance (7.5);
    const CameraPose pose = sequence.pose ({});
    CHECK_THAT (pose.eye.x, WithinAbs (-1.0f, 1e-3f));
    CHECK_THAT (pose.center.z, WithinAbs (0.5f, 1e-3f));

    // a path switched off, or without transforms, is no path
    CHECK_FALSE (CameraParser::parsePath (JSON::parse (R"({ "disabled": true, "transforms": [{}] })")));
    CHECK_FALSE (CameraParser::parsePath (JSON::parse (R"({ "duration": 5, "transforms": [] })")));
}

TEST_CASE ("sequential paths follow each other, start over, and skip hidden ones", "[camera]") {
    std::vector<CameraPath> paths { shot (1.0f, 10.0f), shot (2.0f, 10.0f), shot (3.0f, 10.0f) };
    paths[1].visible = false;
    CameraSequence sequence (paths, { .sequential = true }, first);
    CHECK (eyeOf (sequence) == 1.0f);
    sequence.advance (1.5);
    CHECK (eyeOf (sequence) == 3.0f);
    sequence.advance (1.0);
    CHECK (eyeOf (sequence) == 1.0f);
    CHECK_FALSE (sequence.finished ());
}

TEST_CASE ("random paths never repeat a shot while there is another", "[camera]") {
    const std::vector<CameraPath> paths { shot (1.0f, 10.0f), shot (2.0f, 10.0f) };
    CameraSequence sequence (paths, {}, first);
    float before = eyeOf (sequence);
    for (int i = 0; i < 6; i++) {
	sequence.advance (1.0);
	CHECK (eyeOf (sequence) != before);
	before = eyeOf (sequence);
    }
}

TEST_CASE ("without repeating, each path plays once and the last holds its final pose", "[camera]") {
    const std::vector<CameraPath> paths { shot (1.0f, 10.0f), shot (2.0f, 10.0f) };
    CameraSequence sequence (paths, { .sequential = true, .repeat = false }, first);
    sequence.advance (1.0);
    CHECK_FALSE (sequence.finished ());
    sequence.advance (5.0);
    CHECK (sequence.finished ());
    CHECK (eyeOf (sequence) == 2.0f);
    sequence.restart ();
    CHECK (eyeOf (sequence) == 1.0f);
}

TEST_CASE ("a looping path never hands over", "[camera]") {
    const std::vector<CameraPath> paths { shot (1.0f, 10.0f, AnimationMode::Loop), shot (2.0f, 10.0f) };
    CameraSequence sequence (paths, { .sequential = true }, first);
    sequence.advance (100.0);
    CHECK (eyeOf (sequence) == 1.0f);
}
