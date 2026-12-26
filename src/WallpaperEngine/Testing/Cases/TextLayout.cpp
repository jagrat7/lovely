#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/TextLayout.h"

using namespace WallpaperEngine::Render::Objects;

namespace {
using Rows = std::vector<std::u32string>;

// Every glyph is 10 pixels wide
Rows layout (const char* text, const TextLimits& limits = {}) {
    return layoutTextRows (decodeUtf8 (text), limits, [] (char32_t) { return GlyphExtent { 10.0f, 10.0f }; });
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
