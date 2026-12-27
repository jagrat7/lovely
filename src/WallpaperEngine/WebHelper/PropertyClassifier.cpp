#include "PropertyClassifier.h"

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iomanip>
#include <set>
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

/** The pictures or videos in a folder and those in it, as many as one message takes */
static std::vector<std::string> listFolder (const std::string& folder, const std::string& type, const bool encoded) {
    static const std::set<std::string> images
	= { ".png", ".apng", ".jpg", ".jpeg", ".bmp", ".gif", ".svg", ".webp" };
    static const std::set<std::string> videos = { ".webm", ".ogv" };
    const auto& extensions = type == "video" ? videos : images;
    std::vector<std::string> files;
    size_t bytes = 0;
    std::error_code error;

    if (!folder.starts_with ('/')) {
	return files;
    }

    std::filesystem::recursive_directory_iterator entries (
	folder, std::filesystem::directory_options::skip_permission_denied, error
    );

    for (; !error && entries != std::filesystem::recursive_directory_iterator (); entries.increment (error)) {
	std::string extension = entries->path ().extension ().string ();
	std::ranges::transform (extension, extension.begin (), [] (const unsigned char c) { return std::tolower (c); });

	std::error_code unreadable;
	if (!extensions.contains (extension) || !entries->is_regular_file (unreadable)) {
	    continue;
	}

	const std::string path = entries->path ().string ();
	files.push_back (encoded ? encodePath (path) : path.substr (1));
	bytes += files.back ().size () + sizeof (uint32_t);

	if (bytes > MAX_PAYLOAD_BYTES / 2) {
	    sLog.error ("Only the first ", files.size (), " files of ", folder, " are used");
	    break;
	}
    }

    return files;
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
    } else if (const auto* file = dynamic_cast<const PropertyFile*> (&property); file != nullptr && property.toString ().starts_with ('/')) {
	const auto& folder = file->getFolder ();
	value.kind = folder.has_value () ? PropertyValue::Kind::Folder : PropertyValue::Kind::File;
	value.stringValue = encodePath (property.toString ());
	if (folder.has_value ()) {
	    value.fetchAll = folder->fetchAll;
	    value.files = listFolder (property.toString (), folder->fileType, folder->fetchAll);
	}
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
