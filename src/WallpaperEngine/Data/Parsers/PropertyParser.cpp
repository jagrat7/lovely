#include "PropertyParser.h"
#include "../Model/Property.h"

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Model;

PropertySharedPtr PropertyParser::parse (const JSON& it, const std::string& name) {
    // type might not be included, in which case means the same as a group
    const auto type = it.optional ("type");

    if (type == "color") {
	return parseColor (it, name);
    }
    if (type == "bool") {
	return parseBoolean (it, name);
    }
    if (type == "slider") {
	return parseSlider (it, name);
    }
    if (type == "combo") {
	return parseCombo (it, name);
    }
    if (type == "text") {
	return parseText (it, name);
    }
    if (type == "scenetexture") {
	return parseSceneTexture (it, name);
    }
    if (type == "file" || type == "directory") {
	return parseFile (it, name);
    }
    if (type == "textinput") {
	return parseTextInput (it, name);
    }
    if (type == "usershortcut") {
	return std::make_shared<PropertyUserShortcut> (PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	});
    }

    // these only lay out the list the user sees
    const bool layout
	= type == "group" || type == "groupend" || type == "title" || type == "image" || type == "divider";

    if (type.has_value () && !layout) {
	// show the error and ignore this property
	sLog.error ("Unexpected type for property: ", type);
	sLog.error (it.dump ());
    }

    return nullptr;
}

namespace {
/** What a setting holds; one bad value must not refuse the whole wallpaper, so it is logged and the fallback used */
template <typename T> T valueOr (const JSON& it, const std::string& name, const T& fallback) {
    if (const auto value = it.optional<T> ("value"); value.has_value ()) {
	return *value;
    }

    const auto value = it.optional ("value");
    sLog.error ("Setting '", name, "' has no usable value, using its default: ", value.value_or (nullptr).dump ());
    return fallback;
}

std::optional<std::string> comboText (const std::optional<JSON>& value) {
    if (!value.has_value ()) {
	return std::nullopt;
    }
    if (value->is_number ()) {
	return std::to_string (value->get<int> ());
    }
    return value->is_string () ? value->get<std::string> () : value->dump ();
}
} // namespace

PropertySharedPtr PropertyParser::parseCombo (const JSON& it, const std::string& name) {
    std::map<std::string, std::string> optionsMap = {};
    std::string first;

    const auto options = it.optional ("options");

    if (!options.has_value () || !options->is_array ()) {
	sLog.error ("Setting '", name, "' has no list of options");
    } else {
	for (const auto& cur : *options) {
	    const auto value = comboText (cur.optional ("value"));

	    if (!value.has_value ()) {
		sLog.error ("Setting '", name, "' has an option without a value: ", cur.dump ());
		continue;
	    }

	    if (optionsMap.empty ()) {
		first = *value;
	    }

	    optionsMap.emplace (*value, comboText (cur.optional ("label")).value_or (*value));
	}
    }

    const auto value = comboText (it.optional ("value"));

    if (!value.has_value ()) {
	sLog.error ("Setting '", name, "' has no value, using its first option");
    }

    return std::make_shared<PropertyCombo> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	ComboData { .values = optionsMap }, value.value_or (first)
    );
}

PropertySharedPtr PropertyParser::parseColor (const JSON& it, const std::string& name) {
    return std::make_shared<PropertyColor> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	valueOr<std::string> (it, name, "1 1 1")
    );
}

PropertySharedPtr PropertyParser::parseBoolean (const JSON& it, const std::string& name) {
    return std::make_shared<PropertyBoolean> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	valueOr (it, name, false)
    );
}

PropertySharedPtr PropertyParser::parseSlider (const JSON& it, const std::string& name) {
    const SliderData slider {
	.min = it.optional ("min", 0.0f),
	.max = it.optional ("max", 0.0f),
	.step = it.optional ("step", 0.0f),
    };

    return std::make_shared<PropertySlider> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	slider, valueOr (it, name, slider.min)
    );
}

PropertySharedPtr PropertyParser::parseText (const JSON& it, const std::string& name) {
    return std::make_shared<PropertyText> (PropertyData {
	.name = name,
	.text = it.optional<std::string> ("text", ""),
    });
}

PropertySharedPtr PropertyParser::parseSceneTexture (const JSON& it, const std::string& name) {
    return std::make_shared<PropertySceneTexture> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	valueOr<std::string> (it, name, "")
    );
}

PropertySharedPtr PropertyParser::parseFile (const JSON& it, const std::string& name) {
    const bool folder = it.optional<std::string> ("type", "") == "directory";

    return std::make_shared<PropertyFile> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	it.optional<std::string> ("value", ""),
	folder ? std::optional (
		     FolderData {
			 .fileType = it.optional<std::string> ("fileType", "image"),
			 .fetchAll = it.optional<std::string> ("mode", "") == "fetchall",
		     }
		 )
	       : std::nullopt
    );
}

PropertySharedPtr PropertyParser::parseTextInput (const JSON& it, const std::string& name) {
    return std::make_shared<PropertyTextInput> (
	PropertyData {
	    .name = name,
	    .text = it.optional<std::string> ("text", ""),
	},
	it.optional<std::string> ("value", "")
    );
}
