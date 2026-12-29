#include "MotionParser.h"

#include <algorithm>
#include <array>

#include "WallpaperEngine/Render/Objects/PuppetModel.h"

using namespace WallpaperEngine::Data::Parsers;
using WallpaperEngine::Render::ModelMotion;

namespace {
/** The place of a word among those an enum's values go by, or the first. */
template <typename Enum, size_t Count>
Enum named (const JSON& it, const std::string& key, const std::array<const char*, Count>& words) {
    const std::string word = it.optional (key, std::string (words[0]));
    const auto found = std::ranges::find (words, word);
    return static_cast<Enum> (found == words.end () ? 0 : found - words.begin ());
}

template <typename Read> void each (const JSON& it, const std::string& key, Read read) {
    const auto list = it.optional (key);
    if (list.has_value () && list->is_array ()) {
	for (const auto& cur : *list) {
	    read (cur);
	}
    }
}

std::vector<std::string> names (const JSON& it, const std::string& key) {
    std::vector<std::string> result;
    each (it, key, [&] (const auto& cur) {
	if (cur.is_string ()) {
	    result.push_back (cur.template get<std::string> ());
	}
    });
    return result;
}

std::vector<int> ids (const JSON& it, const std::string& key) {
    std::vector<int> result;
    each (it, key, [&] (const auto& cur) {
	if (cur.is_number ()) {
	    result.push_back (cur.template get<int> ());
	}
    });
    return result;
}

ModelMotion::State parseState (const JSON& it) {
    const JSON source = it.optional ("source").value_or (JSON::object ());
    const auto repeats = ids (it, "repeats");
    return {
	.id = it.optional ("id", 0),
	.name = it.optional ("name", std::string ()),
	.blend = source.optional ("kind", std::string ("clip")) == "blend",
	.source = source.optional ("id", 0),
	.rate = std::max (1e-3f, it.optional ("rate", 1.0f)),
	.fewestRepeats = repeats.empty () ? 0 : std::max (0, repeats.front ()),
	.mostRepeats = repeats.empty () ? 0 : std::max (0, repeats.back ()),
	.resume = it.optional ("resume", false),
	.onEnter = names (it, "onEnter"),
	.onExit = names (it, "onExit"),
    };
}

ModelMotion::Transition parseTransition (const JSON& it) {
    return {
	.from = ids (it, "from"),
	.to = it.optional ("to", 0),
	.target = it.optional<int> ("target"),
	.blend = std::max (0.0f, it.optional ("blend", 0.0f)),
	.easing = named<ModelMotion::Easing> (it, "easing", std::array { "linear", "in", "out", "inout" }),
	.weight = std::max (0.0f, it.optional ("weight", 1.0f)),
	.exit = named<ModelMotion::Exit> (
	    it, "exit", std::array { "now", "cycle", "repeats", "common", "marker", "time" }
	),
	.exitMarker = it.optional ("exitMarker", std::string ()),
	.exitTime = it.optional ("exitTime", 0.0f),
	.start
	= named<ModelMotion::Start> (it, "start", std::array { "beginning", "time", "share", "cycle", "markers" }),
	.startAt = it.optional ("startAt", 0.0f),
	.consume = it.optional ("consume", false),
    };
}
} // namespace

std::unique_ptr<ModelMotion> MotionParser::parse (const JSON& it, const Render::Objects::PuppetModel& model) {
    const auto found = it.optional ("lwemotion");
    if (!found.has_value () || !found->is_object ()) {
	return nullptr;
    }

    const JSON motion = *found;
    auto result = std::make_unique<ModelMotion> ();
    for (const auto& clip : model.clips) {
	result->clips[static_cast<int> (clip.id)].seconds
	    = clip.fps > 0.0f ? static_cast<float> (clip.frameCount) / clip.fps : 0.0f;
    }
    each (motion, "markers", [&] (const JSON& cur) {
	const auto* clip = model.findClip (static_cast<uint64_t> (cur.optional ("clip", 0)));
	if (clip != nullptr && clip->fps > 0.0f) {
	    result->clips[static_cast<int> (clip->id)].markers.push_back (
		{ .name = cur.optional ("name", std::string ()), .time = cur.optional ("frame", 0.0f) / clip->fps }
	    );
	}
    });
    each (motion, "parameters", [&] (const JSON& cur) {
	result->parameters.push_back ({
	    .id = cur.optional ("id", 0),
	    .name = cur.optional ("name", std::string ()),
	    .minimum = cur.optional ("min", 0.0f),
	    .maximum = cur.optional ("max", 1.0f),
	    .initial = cur.optional ("initial", 0.0f),
	});
    });
    each (motion, "blends", [&] (const JSON& cur) {
	ModelMotion::Blend blend { .id = cur.optional ("id", 0),
				   .name = cur.optional ("name", std::string ()),
				   .parameters = ids (cur, "parameters") };
	each (cur, "samples", [&] (const JSON& sample) {
	    // Which of them are neighbours takes the fourth power of their number to find out
	    if (blend.samples.size () >= 64) {
		return;
	    }
	    blend.samples.push_back (
		{ .clip = sample.optional ("clip", 0),
		  .at = { sample.optional ("x", 0.0f), sample.optional ("y", 0.0f) } }
	    );
	});
	result->blends.push_back (std::move (blend));
    });
    each (motion, "machines", [&] (const JSON& cur) {
	ModelMotion::Machine machine { .id = cur.optional ("id", 0),
				       .name = cur.optional ("name", std::string ()),
				       .initial = cur.optional ("initial", 0) };
	each (cur, "targets", [&] (const JSON& target) {
	    machine.targets.push_back (
		{ .id = target.optional ("id", 0),
		  .name = target.optional ("name", std::string ()),
		  .entry = target.optional ("entry", 0) }
	    );
	});
	each (cur, "states", [&] (const JSON& state) { machine.states.push_back (parseState (state)); });
	each (cur, "transitions", [&] (const JSON& way) { machine.transitions.push_back (parseTransition (way)); });
	result->machines.push_back (std::move (machine));
    });
    if (const auto root = motion.optional ("root"); root.has_value () && root->is_object ()) {
	const JSON bone = *root;
	result->root = { .bone = bone.optional ("bone", 0),
			 .position = bone.optional ("position", true),
			 .rotation = bone.optional ("rotation", true) };
    }
    return result;
}

std::map<std::string, UserSettingUniquePtr>
MotionParser::parseParameters (const JSON& it, const Properties& properties) {
    std::map<std::string, UserSettingUniquePtr> result;
    each (it, "parameters", [&] (const JSON& cur) {
	if (const auto id = cur.optional<int> ("id"); id.has_value ()) {
	    result.emplace (std::to_string (*id), cur.user ("value", properties, 0.0f));
	}
    });
    return result;
}
