#pragma once

#include "../Builders/ColorBuilder.h"
#include "../Utils/TypeCaster.h"
#include "DynamicValue.h"
#include "WallpaperEngine/Logging/Log.h"

#include <cmath>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Data::Utils;
using namespace WallpaperEngine::Data::Builders;

struct PropertyData {
    std::string name;
    std::string text;
};

struct SliderData {
    float min;
    float max;
    float step;
};

struct ComboData {
    std::map<std::string, std::string> values;
};

class Property : public DynamicValue, public TypeCaster, public PropertyData {
public:
    explicit Property (PropertyData data) : DynamicValue (), TypeCaster (), PropertyData (std::move (data)) { }

    using DynamicValue::update;
    virtual void update (const std::string& value, UpdateSource source) = 0;
    [[nodiscard]] virtual std::string dump () const = 0;
};

class PropertySlider final : public Property, SliderData {
public:
    PropertySlider (PropertyData data, SliderData sliderData, const float value) :
	Property (std::move (data)), SliderData (sliderData) {
	this->Property::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	try {
	    const float number = std::stof (value);

	    // "nan" and "inf" are numbers to stof
	    if (!std::isfinite (number)) {
		throw std::invalid_argument (value);
	    }

	    this->update (number, source);
	} catch (const std::exception&) {
	    sLog.error ("Setting '", this->name, "' stays as it is, because this is not a number: ", value);
	}
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - slider" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tMin: " << this->min << std::endl
	   << "\tMax: " << this->max << std::endl
	   << "\tStep: " << this->step << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }
};

class PropertyBoolean final : public Property {
public:
    explicit PropertyBoolean (PropertyData data, const bool value) : Property (std::move (data)) {
	this->Property::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	this->update (value == "true" || value == "1", source);
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - boolean" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }
};

class PropertyColor final : public Property {
public:
    explicit PropertyColor (PropertyData data, const std::string& value) : Property (std::move (data)) {
	this->Property::update (ColorBuilder::White, UpdateSource::Initialization);
	this->PropertyColor::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	try {
	    this->update (ColorBuilder::parse (value), source);
	} catch (const std::exception&) {
	    sLog.error ("Setting '", this->name, "' stays as it is, because this is not a color: ", value);
	}
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - color" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }
};

class PropertyCombo final : public Property, ComboData {
public:
    PropertyCombo (PropertyData data, ComboData comboData, const std::string& value) :
	Property (std::move (data)), ComboData (std::move (comboData)) {
	this->PropertyCombo::update (value, UpdateSource::Initialization);
    }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override {
	if (this->values.contains (value) == false) {
	    sLog.error ("Combo value not found in combo options: ", value);
	    return;
	}

	// search for the value in the combo options or default to the textual value
	this->DynamicValue::update (value, source);
    }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - combo" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl
	   << "Values: " << std::endl;

	for (const auto& [key, value] : this->values) {
	    ss << "\t\t" << key << " = " << value << std::endl;
	}

	return ss.str ();
    }
};

class PropertyText final : public Property {
public:
    explicit PropertyText (PropertyData data) : Property (std::move (data)) { }

    using Property::update;
    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string toString () const override { return this->text; }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - text" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->toString () << std::endl;

	return ss.str ();
    }
};

class PropertySceneTexture final : public Property {
public:
    explicit PropertySceneTexture (PropertyData data, const std::string& value) : Property (std::move (data)) {
	this->PropertySceneTexture::update (value, UpdateSource::Initialization);
    }

    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - scene texture" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->m_value << std::endl;

	return ss.str ();
    }

private:
    std::string m_value;
};

/** What a web page gets of the folder a user picked */
struct FolderData {
    /** "image" or "video" */
    std::string fileType;
    /** Every file at once, in place of one when it asks */
    bool fetchAll;
};

/**
 * A file or folder of the user's own. A page may read what it holds, so an absolute path only ever
 * comes from the user, and never from the wallpaper or a preset.
 */
class PropertyFile final : public Property {
public:
    explicit PropertyFile (
	PropertyData data, const std::string& value, std::optional<FolderData> folder = std::nullopt
    ) : Property (std::move (data)), m_folder (std::move (folder)) {
	this->PropertyFile::update (value.starts_with ('/') ? std::string () : value, UpdateSource::Initialization);
    }

    /** Set when it picks a folder, and not one file */
    [[nodiscard]] const std::optional<FolderData>& getFolder () const { return this->m_folder; }

    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - file" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->m_value << std::endl;

	return ss.str ();
    }

private:
    std::optional<FolderData> m_folder;
    std::string m_value;
};

/** What a user's shortcut opens. The app that runs the engine writes it as JSON. */
struct UserShortcut {
    /** "file", "directory", "web" or "cmd" */
    std::string type;
    /** The path, address or command line */
    std::string path;
    /** Of a program in `path`, split on spaces */
    std::string arguments;
    /** An image file to show for it */
    std::string icon;

    /** The file or folder name, the address, or the command without its arguments */
    [[nodiscard]] std::string label () const {
	if (type == "web") {
	    return path;
	}
	return type == "cmd" ? path.substr (0, path.find (' ')) : path.substr (path.find_last_of ('/') + 1);
    }
};

/**
 * A shortcut only the user can assign: whatever the wallpaper or a preset says it opens is ignored
 */
class PropertyUserShortcut final : public Property {
public:
    explicit PropertyUserShortcut (PropertyData data) : Property (std::move (data)) {
	this->DynamicValue::update (std::string (), UpdateSource::Initialization);
    }

    void update (const std::string& value, UpdateSource source) override {
	this->m_shortcut = parse (value);
	this->DynamicValue::update (this->m_shortcut.has_value () ? value : std::string (), source);
    }

    [[nodiscard]] const std::optional<UserShortcut>& getShortcut () const { return this->m_shortcut; }

    [[nodiscard]] std::string dump () const override {
	return this->name + " - user shortcut\n\tText: " + this->text + "\n\tValue: " + this->toString () + "\n";
    }

private:
    static std::optional<UserShortcut> parse (const std::string& value) {
	const auto json = nlohmann::json::parse (value, nullptr, false);

	if (!json.is_object ()) {
	    return std::nullopt;
	}

	const auto field = [&json] (const char* key) {
	    const auto it = json.find (key);
	    return it != json.end () && it->is_string () ? it->get<std::string> () : std::string ();
	};
	UserShortcut shortcut { field ("type"), field ("path"), field ("arguments"), field ("icon") };
	const auto& [type, path, arguments, icon] = shortcut;
	const bool opens = type == "cmd" || ((type == "file" || type == "directory") && path.starts_with ('/'))
	    || (type == "web"
		&& (path.starts_with ("https://") || path.starts_with ("http://") || path.starts_with ("steam://")));

	return opens && !path.empty () ? std::optional (shortcut) : std::nullopt;
    }

    std::optional<UserShortcut> m_shortcut;
};

class PropertyTextInput final : public Property {
public:
    explicit PropertyTextInput (PropertyData data, const std::string& value) : Property (std::move (data)) {
	this->PropertyTextInput::update (value, UpdateSource::Initialization);
    }

    void update (const std::string& value, UpdateSource source) override { this->DynamicValue::update (value, source); }

    [[nodiscard]] std::string dump () const override {
	std::stringstream ss;

	ss << this->name << " - textinput" << std::endl
	   << "\tText: " << this->text << std::endl
	   << "\tValue: " << this->m_value << std::endl;

	return ss.str ();
    }

private:
    std::string m_value;
};
}