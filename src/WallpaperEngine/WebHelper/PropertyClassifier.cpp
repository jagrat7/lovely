#include "PropertyClassifier.h"

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"

#include <cctype>
#include <iomanip>
#include <sstream>
#include <string_view>

using namespace WallpaperEngine::WebHelper;
using namespace WallpaperEngine::Data::Model;

/** An absolute path as pages expect one: URL-encoded, to put right after `file:///` */
static std::string encodePath (const std::string& path) {
    std::ostringstream encoded;
    encoded << std::hex << std::uppercase;

    for (const unsigned char c : path.starts_with ('/') ? path.substr (1) : path) {
	if (std::isalnum (c) || std::string_view ("/-_.~").find (static_cast<char> (c)) != std::string_view::npos) {
	    encoded << c;
	} else {
	    encoded << '%' << std::setw (2) << std::setfill ('0') << static_cast<int> (c);
	}
    }

    return encoded.str ();
}

std::optional<PropertyValue> WallpaperEngine::WebHelper::classifyProperty (
    const std::string& key, const WallpaperEngine::Data::Model::Property& property
) {
    // PropertyText is a display-label with no JS-visible value
    if (dynamic_cast<const PropertyText*> (&property) != nullptr) {
	return std::nullopt;
    }

    // scenes only, and no page gets to read what one opens
    if (dynamic_cast<const PropertyUserShortcut*> (&property) != nullptr) {
	return std::nullopt;
    }

    PropertyValue value;
    value.key = key;

    if (const auto* color = dynamic_cast<const PropertyColor*> (&property); color != nullptr) {
	// WE convention: "r g b" space-separated floats in the 0-1 range. A string, not three
	// numbers, because that is the shape the pages parse.
	const auto& vector = color->getVec4 ();
	std::ostringstream stream;
	stream << vector.r << " " << vector.g << " " << vector.b;
	value.kind = PropertyValue::Kind::String;
	value.stringValue = stream.str ();
    } else if (const auto* boolean = dynamic_cast<const PropertyBoolean*> (&property); boolean != nullptr) {
	value.kind = PropertyValue::Kind::Boolean;
	value.booleanValue = boolean->getBool ();
    } else if (const auto* slider = dynamic_cast<const PropertySlider*> (&property); slider != nullptr) {
	value.kind = PropertyValue::Kind::Number;
	value.numberValue = slider->getFloat ();
    } else if (dynamic_cast<const PropertyFile*> (&property) != nullptr) {
	value.kind = PropertyValue::Kind::String;
	value.stringValue = encodePath (property.toString ());
    } else {
	// Combos and text inputs stay strings. Combo option values are authored as strings in
	// every observed wallpaper, and JS arithmetic coerces the numeric-looking ones.
	value.kind = PropertyValue::Kind::String;
	value.stringValue = property.toString ();
    }

    return value;
}

std::vector<PropertyValue>
WallpaperEngine::WebHelper::classifyProperties (const WallpaperEngine::Data::Model::Properties& properties) {
    std::vector<PropertyValue> values;
    values.reserve (properties.size ());

    for (const auto& [key, property] : properties) {
	if (property == nullptr) {
	    continue;
	}

	if (auto value = classifyProperty (key, *property); value.has_value ()) {
	    values.push_back (std::move (*value));
	}
    }

    return values;
}
