#include "TextLayout.h"

#include <algorithm>
#include <cstdint>

#include <glm/common.hpp>

namespace WallpaperEngine::Render::Objects {
namespace {
    bool isBlank (const char32_t code) { return code == U' ' || code == U'\t'; }

    void trimEnd (std::u32string& row) {
	while (!row.empty () && isBlank (row.back ())) {
	    row.pop_back ();
	}
    }

    uint32_t nextUtf8Codepoint (const std::string_view text, size_t& offset) {
	const auto lead = static_cast<uint8_t> (text[offset]);
	int continuations;
	uint32_t code;

	if (lead < 0x80) {
	    continuations = 0;
	    code = lead;
	} else if ((lead & 0xE0) == 0xC0) {
	    continuations = 1;
	    code = lead & 0x1Fu;
	} else if ((lead & 0xF0) == 0xE0) {
	    continuations = 2;
	    code = lead & 0x0Fu;
	} else if ((lead & 0xF8) == 0xF0) {
	    continuations = 3;
	    code = lead & 0x07u;
	} else {
	    offset++;
	    return 0xFFFD;
	}

	if (offset + continuations >= text.size ()) {
	    offset++;
	    return 0xFFFD;
	}

	for (int i = 1; i <= continuations; i++) {
	    const auto cont = static_cast<uint8_t> (text[offset + i]);
	    if ((cont & 0xC0) != 0x80) {
		offset++;
		return 0xFFFD;
	    }
	    code = (code << 6) | (cont & 0x3Fu);
	}

	offset += continuations + 1;
	return code;
    }
} // namespace

std::u32string decodeUtf8 (const std::string_view text) {
    std::u32string decoded;
    for (size_t offset = 0; offset < text.size ();) {
	decoded.push_back (nextUtf8Codepoint (text, offset));
    }
    return decoded;
}

std::vector<TextRow>
layoutTextRows (const std::u32string_view text, const TextLimits& limits, const MeasureGlyph& measure) {
    // The first glyph that ends past the width limit, or the length of the row when all of it fits
    const auto fitting = [&] (const std::u32string& row) {
	float pen = 0.0f;
	for (size_t i = 0; limits.maxWidth > 0.0f && i < row.size (); i++) {
	    const auto [advance, right, kern] = measure (row[i], i > 0 ? row[i - 1] : U'\0');
	    pen += kern;
	    if (i > 0 && !isBlank (row[i]) && pen + right > limits.maxWidth) {
		return i;
	    }
	    pen += advance;
	}
	return row.size ();
    };
    const auto cut = [&] (std::u32string& row) {
	trimEnd (row);
	if (limits.ellipsis.empty () || row.ends_with (limits.ellipsis)) {
	    return;
	}
	while (!row.empty () && fitting (row + limits.ellipsis) < row.size () + limits.ellipsis.size ()) {
	    row.pop_back ();
	    trimEnd (row);
	}
	row += limits.ellipsis;
    };

    std::vector<TextRow> rows;
    std::u32string rest (text);
    std::erase (rest, U'\r');

    while (true) {
	const size_t lineEnd = std::min (rest.find (U'\n'), rest.size ());
	std::u32string row = rest.substr (0, lineEnd);
	const bool last = limits.maxRows > 0 && rows.size () + 1 == limits.maxRows;
	const size_t end = fitting (row);

	if (end == row.size ()) {
	    rows.push_back ({ std::move (row) });
	    if (lineEnd == rest.size ()) {
		return rows;
	    }
	    if (last) {
		cut (rows.back ().text);
		return rows;
	    }
	    rest.erase (0, lineEnd + 1);
	    continue;
	}

	if (last) {
	    row.resize (end);
	    cut (row);
	    rows.push_back ({ std::move (row) });
	    return rows;
	}

	const size_t blank = row.find_last_of (U" \t", end);
	const size_t breakAt = blank == std::u32string::npos ? end : blank;
	rest.erase (0, std::min (rest.find_first_not_of (U" \t", breakAt), rest.size ()));
	row.resize (breakAt);
	trimEnd (row);
	rows.push_back ({ std::move (row), true });
    }
}

float justifyBlanks (const TextRow& row, const float rowWidth, const float maxWidth) {
    const auto blanks = std::ranges::count_if (row.text, isBlank);
    return row.wrapped && blanks > 0 ? (maxWidth - rowWidth) / static_cast<float> (blanks) : 0.0f;
}

FontEffects fitFontEffects (const FontEffects& effects, const float pixelsPerEm) {
    constexpr float kMaxOutline = 5.1f;
    constexpr float kMaxSize = 6.0f;
    const float scale = kFieldPixelsPerEm / pixelsPerEm;
    const float blur = std::min (effects.blur * scale, kMaxSize);
    return {
	.outline = std::min (effects.outline * scale, std::max (kMaxOutline - blur, 0.0f)),
	.blur = blur,
	.shadow = std::min (effects.shadow * scale, kMaxSize),
	.shadowOffset = glm::min (effects.shadowOffset * scale, glm::vec2 (kMaxSize)),
    };
}

glm::vec2 screenAnchorOffset (const std::string_view anchor, const glm::vec4& cropped) {
    if (anchor.empty () || anchor == "none") {
	return { 0.0f, 0.0f };
    }
    const float left = cropped.x, top = cropped.y, right = cropped.z, bottom = cropped.w;
    return {
	anchor.ends_with ("left")        ? left
	    : anchor.ends_with ("right") ? -right
					 : (left - right) * 0.5f,
	anchor.starts_with ("top")          ? -top
	    : anchor.starts_with ("bottom") ? bottom
					    : (bottom - top) * 0.5f,
    };
}

} // namespace WallpaperEngine::Render::Objects
