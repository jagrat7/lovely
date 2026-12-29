#include "WallpaperParser.h"

#include "CameraParser.h"
#include "DynamicValueParser.h"
#include "ObjectParser.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <iterator>

using namespace WallpaperEngine::Data::Parsers;

WallpaperUniquePtr WallpaperParser::parse (const JSON& file, Project& project) {
    switch (project.type) {
	case Project::Type_Scene:
	    return parseScene (file, project);
	case Project::Type_Video:
	    return parseVideo (file, project);
	case Project::Type_Web:
	    return parseWeb (file, project);
	default:
	    sLog.exception ("Unexpected project type value found... This is likely a bug");
    }
}

SceneUniquePtr WallpaperParser::parseScene (const JSON& file, Project& project) {
    const auto scene = WallpaperEngine::Data::JSON::parseLenient (project.assetLocator->readString (file));
    const auto camera = scene.require ("camera", "Scenes must have a camera section");
    const auto general = scene.require ("general", "Scenes must have a general section");
    // null or left out in a 3D scene, as in Wallpaper Engine's own arsenal and dna_fragment
    const JSON projection = general.contains ("orthogonalprojection") ? JSON (general.at ("orthogonalprojection")) : JSON ();
    const bool isPerspectiveScene = projection.is_null ();
    const auto objects = scene.require ("objects", "Scenes must have an objects section");
    const auto& properties = project.properties;

    std::vector<CameraPath> paths;
    if (const auto files = camera.optional ("paths"); files.has_value () && files->is_array ()) {
	for (const auto& file : *files) {
	    if (file.is_string ()) {
		std::ranges::move (CameraParser::parsePaths (file, project), std::back_inserter (paths));
	    }
	}
    }

    // TODO: FIND IF THESE DEFAULTS ARE SENSIBLE OR NOT AND PERFORM PROPER VALIDATION WHEN CAMERA PREVIEW AND CAMERA
    // PARALLAX ARE PRESENT

    return std::make_unique <Scene> (
        WallpaperData {
            .filename = "",
            .project = project
        }, SceneData {
            .colors = {
                .ambient  = general.user ("ambientcolor", properties, glm::vec3 (0.3f)),
                .skylight = general.user ("skylightcolor", properties, glm::vec3 (0.3f)),
                .clear = general.user ("clearcolor", properties, glm::vec3 (1.0f)),
            },
            .fog = {
                .distance = {
                    .enabled = general.user ("fogdistance", properties, false),
                    .color = general.user ("fogdistancecolor", properties, glm::vec3 (0.0f)),
                    .start = general.user ("fogdistancestart", properties, 0.0f),
                    .end = general.user ("fogdistanceend", properties, 1.0f),
                    .startDensity = general.user ("fogdistancestartdensity", properties, 0.0f),
                    .endDensity = general.user ("fogdistanceenddensity", properties, 1.0f),
                },
                .height = {
                    .enabled = general.user ("fogheight", properties, false),
                    .color = general.user ("fogheightcolor", properties, glm::vec3 (0.0f)),
                    .start = general.user ("fogheightstart", properties, 0.0f),
                    .end = general.user ("fogheightend", properties, 1.0f),
                    .startDensity = general.user ("fogheightstartdensity", properties, 0.0f),
                    .endDensity = general.user ("fogheightenddensity", properties, 1.0f),
                },
            },
            .camera = {
                .fade = general.user ("camerafade", properties, false),
                .preview = general.optional ("camerapreview", false),
                .bloom = {
                    .enabled = general.user ("bloom", properties, false),
                    .strength = general.user ("bloomstrength", properties, 0.0f),
                    .threshold = general.user ("bloomthreshold", properties, 0.0f),
                    .tint = general.user ("bloomtint", properties, glm::vec3 (1.0f)),
                    .hdr = general.user ("hdr", properties, false),
                    .hdrIterations = general.user ("bloomhdriterations", properties, 8),
                    .hdrScatter = general.user ("bloomhdrscatter", properties, 1.619f),
                    .hdrFeather = general.user ("bloomhdrfeather", properties, 0.1f),
                    .hdrStrength = general.user ("bloomhdrstrength", properties, 2.0f),
                    .hdrThreshold = general.user ("bloomhdrthreshold", properties, 1.0f),
                },
                .parallax = {
                    .enabled = general.user ("cameraparallax", properties, false),
                    .amount = general.user ("cameraparallaxamount", properties, 0.5f),
                    .delay = general.user ("cameraparallaxdelay", properties, 0.1f),
                    .mouseInfluence = general.user ("cameraparallaxmouseinfluence", properties, 0.5f),
                },
                .shake = {
                    .enabled = general.user ("camerashake", properties, false),
                    // Wallpaper Engine's defaults (FUN_140182d60)
                    .amplitude = general.user ("camerashakeamplitude", properties, 0.5f),
                    .roughness = general.user ("camerashakeroughness", properties, 1.0f),
                    .speed = general.user ("camerashakespeed", properties, 3.0f),
                },
                .configuration = {
                    .center = camera.user ("center", properties, glm::vec3 (0.0f)),
                    .eye = camera.user ("eye", properties, glm::vec3 (0.0f, 0.0f, 1.0f)),
                    .up = camera.user ("up", properties, glm::vec3 (0.0f, 1.0f, 0.0f)),
                    .paths = std::move (paths),
                },
                .projection = {
                    .width  = isPerspectiveScene || projection.optional ("auto", false)
                        ? 0 : projection.require <int> ("width",  "Projection must have a width"),
                    .height = isPerspectiveScene || projection.optional ("auto", false)
                        ? 0 : projection.require <int> ("height", "Projection must have a height"),
                    .isAuto = !isPerspectiveScene && projection.optional ("auto", false),
                    .isPerspective = isPerspectiveScene,
                    .nearz = general.find ("nearz") != general.end () ? general.user ("nearz", properties, 0.0f)
                                                                      : camera.user ("nearz", properties, 0.0f),
                    .farz = general.find ("farz") != general.end () ? general.user ("farz", properties, 1000.0f)
                                                                    : camera.user ("farz", properties, 1000.0f),
                    .fov = general.find ("fov") != general.end () ? general.user ("fov", properties, 50.0f)
                                                                  : camera.user ("fov", properties, 50.0f),
                    .overrideFov = general.user ("perspectiveoverridefov", properties, 95.0f),
                    .zoom = general.user ("zoom", properties, 1.0f)
                }
            },
            .transparentSorting = general.optional ("transparentsorting", false),
            .customSortOrder = general.optional ("customsortorder", false),
            .globalAnimations = parseGlobalAnimations (scene),
            .physics = {
                .gravityDirection = general.user ("gravitydirection", properties, glm::vec3 (0.0f, -1.0f, 0.0f)),
                .gravityStrength = general.user ("gravitystrength", properties, 1.0f),
                .windEnabled = general.user ("windenabled", properties, false),
                .windDirection = general.user ("winddirection", properties, glm::vec3 (0.707f, 0.707f, 0.0f)),
                .windStrength = general.user ("windstrength", properties, 1.0f),
            },
            .objects = parseObjects (objects, project),
        }
    );
}

std::map<int, AnimationTimeline> WallpaperParser::parseGlobalAnimations (const JSON& scene) {
    std::map<int, AnimationTimeline> result;
    const auto found = scene.find ("globalanimations");
    if (found == scene.end () || !found->is_array ()) {
	return result;
    }
    for (const auto& cur : *found) {
	const auto id = cur.is_object () ? cur.optional<int> ("id") : std::nullopt;
	const auto options = id.has_value () ? cur.optional ("options") : std::nullopt;
	if (options.has_value () && options->is_object ()) {
	    DynamicValueParser::parseOptions (*options, result[*id]);
	}
    }
    return result;
}

VideoUniquePtr WallpaperParser::parseVideo (const JSON& file, Project& project) {
    return std::make_unique<Video> (WallpaperData { .filename = file, .project = project });
}

WebUniquePtr WallpaperParser::parseWeb (const JSON& file, Project& project) {
    return std::make_unique<Web> (WallpaperData {
	.filename = file,
	.project = project,
    });
}

ObjectList WallpaperParser::parseObjects (const JSON& objects, const Project& project) {
    ObjectList result = {};

    for (const auto& cur : objects) {
	result.emplace_back (ObjectParser::parse (cur, project));
    }

    return result;
}