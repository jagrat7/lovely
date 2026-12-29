#include "DynamicValueParser.h"

#include "UserSettingParser.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"

using namespace WallpaperEngine::Data::Parsers;

DynamicValueUniquePtr
DynamicValueParser::parse (const json& data, const Properties& properties, bool expectColor, bool expectText) {
    auto value = std::make_unique<DynamicValue> ();
    auto valueIt = data;
    std::optional<std::string> scriptSource = std::nullopt;
    std::optional<json> scriptPropsJson = std::nullopt;

    if (data.is_object ()) {
	const auto user = data.optional ("user");
	const auto script = data.optional ("script");
	valueIt = data.require ("value", "User setting must have a value");

	if (script.has_value () && !script->is_null ()) {
	    scriptSource = script->get<std::string> ();
	    scriptPropsJson = data.optional ("scriptproperties");
	}
    }

    // actual value parsing
    if (valueIt.is_string ()) {
	if (expectText) {
	    value->update (valueIt.get<std::string> (), DynamicValue::UpdateSource::Initialization);
	} else if (expectColor) {
	    value->update (Builders::ColorBuilder::parse (valueIt), DynamicValue::UpdateSource::Initialization);
	} else {
	    std::string str = valueIt;
	    int size = Builders::VectorBuilder::preparseSize (str);

	    if (size == 1) {
		// scalar? text value?
		std::size_t parsed = 0;
		try {
		    float f = std::stof (str, &parsed);

		    if (parsed == str.size ()) {
			value->update (f, DynamicValue::UpdateSource::Initialization);
		    } else {
			value->update (str, DynamicValue::UpdateSource::Initialization);
		    }
		} catch (const std::exception&) {
		    value->update (str, DynamicValue::UpdateSource::Initialization);
		}
	    } else if (size == 2) {
		value->update (static_cast<glm::vec2> (valueIt), DynamicValue::UpdateSource::Initialization);
	    } else if (size == 3) {
		value->update (static_cast<glm::vec3> (valueIt), DynamicValue::UpdateSource::Initialization);
	    } else {
		value->update (static_cast<glm::vec4> (valueIt), DynamicValue::UpdateSource::Initialization);
	    }
	}
    } else if (valueIt.is_number_integer ()) {
	value->update (valueIt.get<int> (), DynamicValue::UpdateSource::Initialization);
    } else if (valueIt.is_number_float ()) {
	value->update (valueIt.get<float> (), DynamicValue::UpdateSource::Initialization);
    } else if (valueIt.is_boolean ()) {
	value->update (valueIt.get<bool> (), DynamicValue::UpdateSource::Initialization);
    } else if (valueIt.is_null ()) {
	// null value with no connection to property
	value->update (DynamicValue::UpdateSource::Initialization);
    }

    if (scriptSource.has_value ()) {
	std::map<std::string, UserSettingUniquePtr> scriptProps;

	if (scriptPropsJson.has_value () && scriptPropsJson->is_object ()) {
	    for (const auto& [key, propData] : scriptPropsJson->items ()) {
		scriptProps[key] = UserSettingParser::parse (propData, properties, false, true);
	    }
	}

	value->setProperties (std::move (scriptProps));
	value->setScriptSource (scriptSource.value ());
    }

    if (data.is_object ()) {
	const auto animationIt = data.optional ("animation");

	if (animationIt.has_value () && animationIt->is_object ()) {
	    value->setAnimation (DynamicValueParser::parseAnimation (*animationIt, value->getVec4 ()));
	}
    }

    return value;
}

namespace {
AnimationTangent parseTangent (const WallpaperEngine::Data::Parsers::json& data) {
    AnimationTangent tangent;
    // Only `"enabled": false` turns off a handle that is there
    const auto enabledIt = data.optional ("enabled");
    const auto xIt = data.optional ("x");
    const auto yIt = data.optional ("y");

    if (enabledIt.has_value () && enabledIt->is_boolean () && !enabledIt->get<bool> ()) {
	return tangent;
    }
    tangent.x = xIt.has_value () && xIt->is_number () ? xIt->get<float> () : 0.0f;
    tangent.y = yIt.has_value () && yIt->is_number () ? yIt->get<float> () : 0.0f;

    return tangent;
}

std::vector<AnimationKeyframe> parseChannel (const WallpaperEngine::Data::Parsers::json& data) {
    std::vector<AnimationKeyframe> keyframes;

    if (!data.is_array ()) {
	return keyframes;
    }

    keyframes.reserve (data.size ());

    for (const auto& cur : data) {
	AnimationKeyframe keyframe;
	const auto frameIt = cur.optional ("frame");
	const auto valueIt = cur.optional ("value");
	const auto backIt = cur.optional ("back");
	const auto frontIt = cur.optional ("front");

	keyframe.frame = frameIt.has_value () && frameIt->is_number () ? frameIt->get<float> () : 0.0f;
	keyframe.value = valueIt.has_value () && valueIt->is_number () ? valueIt->get<float> () : 0.0f;
	keyframe.back = backIt.has_value () && backIt->is_object () ? parseTangent (*backIt) : AnimationTangent {};
	keyframe.front = frontIt.has_value () && frontIt->is_object () ? parseTangent (*frontIt) : AnimationTangent {};
	keyframe.step = cur.optional ("step", false);

	keyframes.push_back (keyframe);
    }

    std::ranges::sort (keyframes, {}, &AnimationKeyframe::frame);

    return keyframes;
}
} // namespace

void DynamicValueParser::parseOptions (const json& options, AnimationTimeline& timeline) {
    static const std::map<std::string, AnimationMode> modes {
	{ "single", AnimationMode::Single },
	{ "loop", AnimationMode::Loop },
	{ "mirror", AnimationMode::Mirror },
	{ "timeofday", AnimationMode::TimeOfDay },
    };
    timeline.fps = options.optional ("fps", 30.0f);
    timeline.length = options.optional ("length", 0.0f);
    timeline.rate = options.optional ("rate", 1.0f);
    timeline.name = options.optional ("name", std::string ());
    timeline.startPaused = options.optional ("startpaused", false);
    timeline.random = options.optional ("random", false);
    timeline.wrapLoop = options.optional ("wraploop", false);
    if (const auto mode = modes.find (options.optional ("mode", std::string ())); mode != modes.end ()) {
	timeline.mode = mode->second;
    }
    if (const auto parent = options.optional ("parent"); parent.has_value () && parent->is_object ()) {
	timeline.parent = parent->optional ("key", std::string ());
    }
    if (const auto events = options.optional ("events"); events.has_value () && events->is_array ()) {
	for (const auto& cur : *events) {
	    if (cur.is_object () && cur.contains ("name") && cur["name"].is_string () && cur.contains ("frame")
		&& cur["frame"].is_number ()) {
		timeline.events.push_back (
		    { .name = cur["name"].get<std::string> (), .frame = cur["frame"].get<float> () }
		);
	    }
	}
    }
}

AnimationTimeline DynamicValueParser::parseAnimation (const json& data, const glm::vec4& baseValue) {
    AnimationTimeline timeline;
    timeline.baseValue = baseValue;

    timeline.relative = data.optional ("relative", false);
    if (data.optional ("scope", std::string ()) == "global") {
	timeline.global = data.optional ("globalanimation", 0);
    }

    if (const auto options = data.optional ("options"); options.has_value () && options->is_object ()) {
	parseOptions (*options, timeline);
    }

    for (int index = 0; index < 4; ++index) {
	const auto channelIt = data.optional ("c" + std::to_string (index));

	if (!channelIt.has_value () || !channelIt->is_array ()) {
	    break;
	}

	timeline.channels.push_back (parseChannel (*channelIt));
    }

    // One that shares a global animation has its timing from there
    if (!timeline.global.has_value ()) {
	timeline.closeLoop ();
    }
    return timeline;
}