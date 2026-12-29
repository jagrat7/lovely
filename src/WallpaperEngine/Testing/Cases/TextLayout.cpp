#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"
#include "WallpaperEngine/Render/Objects/TextLayout.h"

using namespace WallpaperEngine::Render::Objects;

namespace {
using Rows = std::vector<std::u32string>;

// Every glyph is 10 pixels wide
Rows layout (const char* text, const TextLimits& limits = {}) {
    Rows rows;
    for (const auto& row :
	 layoutTextRows (decodeUtf8 (text), limits, [] (char32_t, char32_t) { return GlyphExtent { 10.0f, 10.0f }; })) {
	rows.push_back (row.text);
    }
    return rows;
}
} // namespace

TEST_CASE ("text without limits keeps its own lines", "[text]") {
    CHECK (layout ("") == Rows { U"" });
    CHECK (layout ("one two") == Rows { U"one two" });
    CHECK (layout ("one\r\n\ntwo\n") == Rows { U"one", U"", U"two", U"" });
}

TEST_CASE ("a width limit wraps at the last blank that fits", "[text]") {
    CHECK (layout ("aaa bbb ccc", { .maxWidth = 70 }) == Rows { U"aaa bbb", U"ccc" });
    CHECK (layout ("aaa\tbbb   ccc", { .maxWidth = 69 }) == Rows { U"aaa", U"bbb", U"ccc" });
}

TEST_CASE ("a word wider than the limit breaks inside", "[text]") {
    CHECK (layout ("abcdefgh", { .maxWidth = 30 }) == Rows { U"abc", U"def", U"gh" });
    CHECK (layout ("abc", { .maxWidth = 1 }) == Rows { U"a", U"b", U"c" });
}

TEST_CASE ("a row limit cuts lines and wrapped text", "[text]") {
    CHECK (layout ("one\ntwo\nthree", { .maxRows = 2 }) == Rows { U"one", U"two" });
    CHECK (layout ("one\ntwo", { .maxRows = 2, .ellipsis = U"…" }) == Rows { U"one", U"two" });
    CHECK (layout ("one\ntwo \nthree", { .maxRows = 2, .ellipsis = U"…" }) == Rows { U"one", U"two…" });
    CHECK (layout ("aaa bbb ccc", { .maxWidth = 50, .maxRows = 1 }) == Rows { U"aaa b" });
}

TEST_CASE ("an ellipsis stays inside the width limit", "[text]") {
    CHECK (layout ("aaa bbb ccc", { .maxWidth = 60, .maxRows = 1, .ellipsis = U"…" }) == Rows { U"aaa b…" });
    CHECK (layout ("aaa bbb ccc", { .maxWidth = 50, .maxRows = 1, .ellipsis = U"…" }) == Rows { U"aaa…" });
    CHECK (layout ("aaaa\nb", { .maxWidth = 40, .maxRows = 1, .ellipsis = U"…" }) == Rows { U"aaa…" });
}

TEST_CASE ("justifying widens the blanks of wrapped rows only", "[text]") {
    const auto rows = layoutTextRows (decodeUtf8 ("a b c ddd\nend of"), { .maxWidth = 60 }, [] (char32_t, char32_t) {
	return GlyphExtent { 10.0f, 10.0f };
    });
    REQUIRE (rows == std::vector<TextRow> { { U"a b c", true }, { U"ddd" }, { U"end of" } });
    CHECK (justifyBlanks (rows[0], 50.0f, 60.0f) == 5.0f);
    CHECK (justifyBlanks (rows[2], 50.0f, 60.0f) == 0.0f);
    CHECK (justifyBlanks ({ U"abc", true }, 30.0f, 60.0f) == 0.0f);
}

TEST_CASE ("font effect sizes follow the text size and stay inside the distance field", "[text]") {
    // 24 points are 100 pixels per em
    const auto fitted = fitFontEffects ({ .outline = 4, .blur = 2, .shadow = 6, .shadowOffset = { 10, -10 } }, 100);
    CHECK (fitted.outline == Catch::Approx (1.28f));
    CHECK (fitted.blur == Catch::Approx (0.64f));
    CHECK (fitted.shadow == Catch::Approx (1.92f));
    CHECK (fitted.shadowOffset.x == Catch::Approx (3.2f));
    CHECK (fitted.shadowOffset.y == Catch::Approx (-3.2f));

    const auto large = fitFontEffects ({ .outline = 90, .blur = 9, .shadow = 90, .shadowOffset = { 90, 0 } }, 32);
    CHECK (large.outline == 0.0f);
    CHECK (large.blur == 6.0f);
    CHECK (large.shadow == 6.0f);
    CHECK (large.shadowOffset.x == 6.0f);
    CHECK (fitFontEffects ({ .outline = 90 }, 32).outline == Catch::Approx (5.1f));
}

TEST_CASE ("utf-8 decodes, and broken bytes become the replacement character", "[text]") {
    CHECK (decodeUtf8 ("é…😀") == U"é…😀");
    CHECK (decodeUtf8 ("a\xFFz") == U"a\uFFFDz");
}

TEST_CASE ("a screen anchor follows the edge the screen crops", "[text]") {
    const glm::vec4 sides { 100.0f, 0.0f, 100.0f, 0.0f };
    CHECK (screenAnchorOffset ("none", sides) == glm::vec2 (0.0f, 0.0f));
    CHECK (screenAnchorOffset ("center", sides) == glm::vec2 (0.0f, 0.0f));
    CHECK (screenAnchorOffset ("topright", sides) == glm::vec2 (-100.0f, 0.0f));
    CHECK (screenAnchorOffset ("left", sides) == glm::vec2 (100.0f, 0.0f));

    const glm::vec4 ends { 0.0f, 50.0f, 0.0f, 50.0f };
    CHECK (screenAnchorOffset ("top", ends) == glm::vec2 (0.0f, -50.0f));
    CHECK (screenAnchorOffset ("bottomleft", ends) == glm::vec2 (0.0f, 50.0f));
}

TEST_CASE ("only text with effects or a blend mode gets a layer to draw into", "[text]") {
    using namespace WallpaperEngine::Data;
    const Model::Project project {};
    JSON::JSON text = { { "id", 7 }, { "name", "caption" }, { "origin", "0 0 0" }, { "text", "hi" } };

    const auto plain = Parsers::ObjectParser::parse (text, project);
    CHECK (Model::effectImage (*plain) == nullptr);

    text["colorBlendMode"] = 4;
    const auto blended = Parsers::ObjectParser::parse (text, project);
    const auto* layer = Model::effectImage (*blended);
    REQUIRE (layer != nullptr);
    CHECK (layer->id == 7);
    CHECK (layer->colorBlendMode->value->getInt () == 4);
}

TEST_CASE ("Kerning lets a row hold more before it wraps") {
    const auto rows = [] (const float kern) {
	return layoutTextRows (U"AVAV b", { .maxWidth = 38 }, [kern] (char32_t, const char32_t before) {
	    return GlyphExtent { 10.0f, 10.0f, before != 0 ? kern : 0.0f };
	});
    };
    CHECK (rows (0.0f).front ().text == U"AVA");
    CHECK (rows (-1.0f).front ().text == U"AVAV");
}

TEST_CASE ("a font keeps its name, also with spaces and numbers in it", "[text]") {
    using namespace WallpaperEngine::Data;
    const Model::Project project {};
    for (const std::string name : { "fonts/Steelfish Rg.ttf", "fonts/Tourner (592).ttf", "1 2 3", "007" }) {
	const JSON::JSON text = { { "id", 1 }, { "name", "caption" }, { "text", "a" }, { "font", name } };
	const auto parsed = Parsers::ObjectParser::parse (text, project);
	CHECK (parsed->as<Model::Text> ()->font->value->getString () == name);
    }
}
