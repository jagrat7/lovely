#include <catch2/catch_test_macros.hpp>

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
