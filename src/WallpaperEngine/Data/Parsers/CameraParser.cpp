#include "CameraParser.h"

#include "DynamicValueParser.h"
#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Data::Parsers;

namespace {
AnimationTimeline parseChannel (const JSON& it, const std::string& key, const JSON& options) {
    const auto found = it.optional (key);
    if (!found.has_value () || found->is_null ()) {
	return {};
    }
    // a single number may be stored as its bare list of keys
    JSON channel = found->is_array () ? JSON { { "c0", *found } } : JSON (*found);
    if (!channel.is_object ()) {
	return {};
    }
    channel["options"] = options;
    channel.erase ("relative");
    return DynamicValueParser::parseAnimation (channel, glm::vec4 (0.0f));
}

void pushLinear (AnimationTimeline& timeline, const size_t channel, const float frame, const float value) {
    if (timeline.channels.size () <= channel) {
	timeline.channels.resize (channel + 1);
    }
    // zero-length handles make a straight line
    const AnimationTangent flat { .enabled = true, .x = 0.0f, .y = 0.0f };
    timeline.channels[channel].push_back ({ .frame = frame, .value = value, .back = flat, .front = flat });
}

CameraPath parseTransforms (const JSON& it, const JSON& transforms) {
    CameraPath path;
    const float duration = it.optional ("duration", 0.0f);
    // one frame a second, so a timestamp is its frame
    path.clock.fps = 1.0f;
    path.clock.length = duration;
    path.clock.mode = AnimationMode::Single;
    for (auto* channel : { &path.eye, &path.center, &path.up, &path.zoom }) {
	channel->fps = 1.0f;
	channel->length = duration;
    }

    const float last = static_cast<float> (transforms.size ()) - 1.0f;
    float index = 0.0f;
    for (const auto& cur : transforms) {
	const float spread = last > 0.0f ? index++ / last * duration : 0.0f;
	if (!cur.is_object () || cur.optional ("disabled", false)) {
	    continue;
	}
	const float frame = cur.optional ("timestamp", spread);
	const glm::vec3 eye = cur.optional ("eye", glm::vec3 (0.0f));
	const glm::vec3 center = cur.optional ("center", glm::vec3 (0.0f));
	const glm::vec3 up = cur.optional ("up", glm::vec3 (0.0f, 1.0f, 0.0f));
	for (int axis = 0; axis < 3; axis++) {
	    pushLinear (path.eye, axis, frame, eye[axis]);
	    pushLinear (path.center, axis, frame, center[axis]);
	    pushLinear (path.up, axis, frame, up[axis]);
	}
	pushLinear (path.zoom, 0, frame, cur.optional ("zoom", 1.0f));
    }
    return path;
}

std::string identifier (const JSON& it) {
    const auto id = it.optional ("id");
    if (!id.has_value ()) {
	return "";
    }
    return id->is_string () ? id->get<std::string> () : id->is_number_integer () ? std::to_string (id->get<int64_t> ()) : "";
}
} // namespace

std::optional<CameraPath> CameraParser::parsePath (const JSON& it) {
    if (!it.is_object () || it.optional ("disabled", false)) {
	return std::nullopt;
    }

    CameraPath path;
    const auto transforms = it.optional ("transforms");
    if (transforms.has_value () && transforms->is_array ()) {
	if (transforms->empty ()) {
	    return std::nullopt;
	}
	path = parseTransforms (it, *transforms);
    } else {
	const JSON options = it.optional ("options").value_or (JSON::object ());
	path.eye = parseChannel (it, "eye", options);
	path.center = parseChannel (it, "center", options);
	path.up = parseChannel (it, "up", options);
	path.zoom = parseChannel (it, "zoom", options);
	path.fov = parseChannel (it, "fov", options);
	path.clock = DynamicValueParser::parseAnimation (JSON { { "options", options } }, glm::vec4 (0.0f));
    }

    path.id = identifier (it);
    path.name = it.optional ("name", std::string ());
    path.visible = it.optional ("visible", true);
    path.rate = it.optional ("rate", 1.0f);
    return path;
}

std::vector<CameraPath> CameraParser::parsePaths (const std::string& file, const Project& project) {
    std::vector<CameraPath> result;

    try {
	const auto json = WallpaperEngine::Data::JSON::parseLenient (project.assetLocator->readString (file));
	const auto paths = json.optional ("paths");
	if (paths.has_value () && paths->is_array ()) {
	    for (const auto& cur : *paths) {
		if (auto path = parsePath (cur)) {
		    result.push_back (std::move (*path));
		}
	    }
	}
    } catch (const std::exception& e) {
	sLog.error ("Cannot read camera paths from ", file, ": ", e.what ());
    }

    return result;
}

std::unique_ptr<CameraObject> CameraParser::parse (const JSON& it, const Project& project, ObjectData base) {
    const auto file = it.optional ("path");
    const auto queue = it.optional ("queuemode");

    return std::make_unique<CameraObject> (
	std::move (base),
	CameraObjectData {
	    .fov = it.user ("fov", project.properties, 50.0f),
	    .zoom = it.user ("zoom", project.properties, 1.0f),
	    .paths = file.has_value () && file->is_string () ? parsePaths (*file, project) : std::vector<CameraPath> {},
	    .sequential = queue.has_value () && queue->is_string () && queue->get<std::string> () == "sequential",
	    .repeatSequence = it.optional ("repeatsequence", true),
	    .disableAfterCompletion = it.optional ("disableaftercompletion", false),
	    .backgroundPlay = it.optional ("backgroundplay", true),
	}
    );
}
