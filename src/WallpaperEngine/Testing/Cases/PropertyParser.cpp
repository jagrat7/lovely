#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Parsers/PropertyParser.h"

using WallpaperEngine::Data::JSON::JSON;
using WallpaperEngine::Data::Model::DynamicValue;
using WallpaperEngine::Data::Parsers::PropertyParser;

TEST_CASE ("Bool properties without a value default to false") {
    const JSON propertyData = {
	{ "type", "bool" },
	{ "text", "Enabled" },
    };

    const auto property = PropertyParser::parse (propertyData, "enabled");

    REQUIRE (property != nullptr);
    CHECK (property->getType () == DynamicValue::Boolean);
    CHECK_FALSE (property->getBool ());
}

TEST_CASE ("Directory properties are parsed as file-like properties") {
    const JSON propertyData = {
	{ "type", "directory" },
	{ "text", "Folder" },
    };

    const auto property = PropertyParser::parse (propertyData, "folder");

    REQUIRE (property != nullptr);
    CHECK (property->dump ().find ("folder - file") != std::string::npos);
}

TEST_CASE ("Settings stored as text keep their number or bool") {
    const auto slider = [] (const JSON& value) {
	return PropertyParser::parse ({ { "type", "slider" }, { "min", "0" }, { "max", 200 }, { "value", value } }, "s")
	    ->getFloat ();
    };
    CHECK (slider ("150") == 150.0f);
    CHECK (slider ("-0.5") == -0.5f);
    CHECK (slider (150) == 150.0f);

    const auto boolean
	= [] (const JSON& value) { return PropertyParser::parse ({ { "type", "bool" }, { "value", value } }, "b")->getBool (); };
    CHECK (boolean ("true"));
    CHECK (boolean ("1"));
    CHECK_FALSE (boolean ("false"));
    CHECK_FALSE (boolean ("0"));
}

TEST_CASE ("One bad setting does not refuse the wallpaper") {
    const JSON bad = GENERATE (
	JSON (nullptr), JSON ("a lot"), JSON (""), JSON ("nan"), JSON::array ({ 1, 2 }), JSON::object (), JSON (true)
    );
    CAPTURE (bad.dump ());

    const auto parse = [&bad] (JSON setting) {
	if (!bad.is_null ()) {
	    setting["value"] = bad;
	}
	return PropertyParser::parse (setting, "setting");
    };

    // a bool in a number's place is 1, anything else is the lowest the slider goes
    CHECK (parse ({ { "type", "slider" }, { "min", 3 }, { "max", 9 } })->getFloat () == (bad.is_boolean () ? 1.0f : 3.0f));
    CHECK (parse ({ { "type", "bool" } })->getBool () == bad.is_boolean ());
    CHECK (parse ({ { "type", "color" } })->getVec4 () == glm::vec4 (1.0f));
    CHECK (parse ({ { "type", "scenetexture" } }) != nullptr);
    CHECK (parse ({ { "type", "combo" } }) != nullptr);
    CHECK (parse ({ { "type", "combo" }, { "options", { { { "label", "no value" } }, 7, nullptr } } }) != nullptr);
}

TEST_CASE ("A combo without a value uses its first option") {
    const auto combo = PropertyParser::parse (
	{ { "type", "combo" }, { "options", { { { "label", "Z" }, { "value", "z" } }, { { "label", 1 }, { "value", 1 } } } } },
	"combo"
    );
    CHECK (combo->getString () == "z");
    combo->update (std::string ("1"), DynamicValue::User);
    CHECK (combo->getString () == "1");
}

TEST_CASE ("A setting keeps its value when it is given a bad one") {
    const auto slider = PropertyParser::parse ({ { "type", "slider" }, { "value", 5 } }, "slider");
    for (const std::string bad : { "wide", "", "nan", "-nan", "inf", "-inf", "infinity", "1e999" }) {
	CAPTURE (bad);
	CHECK_NOTHROW (slider->update (bad, DynamicValue::User));
	CHECK (slider->getFloat () == 5.0f);
    }

    const auto color = PropertyParser::parse ({ { "type", "color" }, { "value", "0 1 0" } }, "color");
    CHECK_NOTHROW (color->update (std::string ("greenish"), DynamicValue::User));
    CHECK (color->getVec4 () == glm::vec4 (0.0f, 1.0f, 0.0f, 1.0f));
}

TEST_CASE ("Directory properties keep what a page gets of the folder") {
    const auto property = PropertyParser::parse (
	JSON { { "type", "directory" }, { "text", "Folder" }, { "fileType", "video" }, { "mode", "fetchall" } }, "folder"
    );
    const auto* folder = dynamic_cast<const WallpaperEngine::Data::Model::PropertyFile*> (property.get ());

    REQUIRE (folder != nullptr);
    REQUIRE (folder->getFolder ().has_value ());
    CHECK (folder->getFolder ()->fileType == "video");
    CHECK (folder->getFolder ()->fetchAll);
}

TEST_CASE ("Properties that only lay out the settings are left out") {
    for (const char* type : { "group", "groupend", "title", "image", "divider" }) {
	CHECK (PropertyParser::parse (JSON { { "type", type } }, "layout") == nullptr);
    }
}

TEST_CASE ("Only a user says what a shortcut opens") {
    const std::string assigned = R"({"type":"file","path":"/usr/bin/true","arguments":"-v","icon":"/icon.png"})";
    const auto property = PropertyParser::parse (
	JSON { { "type", "usershortcut" }, { "text", "Open" }, { "value", assigned } }, "open"
    );
    const auto* shortcut = dynamic_cast<const WallpaperEngine::Data::Model::PropertyUserShortcut*> (property.get ());

    REQUIRE (shortcut != nullptr);
    CHECK_FALSE (shortcut->getShortcut ().has_value ());

    property->update (assigned, DynamicValue::UpdateSource::User);
    REQUIRE (shortcut->getShortcut ().has_value ());
    CHECK (shortcut->getShortcut ()->label () == "true");

    for (const char* invalid : { "", "file:abc:/bin/sh", R"json({"type":"web","path":"javascript:alert(1)"})json",
				 R"({"type":"file","path":"bin/sh"})", R"({"type":"cmd","path":""})" }) {
	property->update (std::string (invalid), DynamicValue::UpdateSource::User);
	CHECK_FALSE (shortcut->getShortcut ().has_value ());
    }
}

TEST_CASE ("Only a user picks a file or folder a page can read") {
    for (const char* type : { "file", "directory" }) {
	const auto property = PropertyParser::parse (JSON { { "type", type }, { "value", "/home" } }, "picked");

	REQUIRE (property != nullptr);
	CHECK (property->toString ().empty ());
	property->update (std::string ("/home/me/pictures"), DynamicValue::UpdateSource::User);
	CHECK (property->toString () == "/home/me/pictures");
    }
}
