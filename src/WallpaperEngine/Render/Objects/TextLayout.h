#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

namespace WallpaperEngine::Render::Objects {

/** How far a glyph moves the pen, and where its ink ends, both from the pen in pixels */
struct GlyphExtent {
    float advance;
    float right;
    /** How far the pen moves before it, for the glyph it comes after */
    float kern = 0.0f;
};

/** Measures a character that comes after another, or first in its row (0) */
using MeasureGlyph = std::function<GlyphExtent (char32_t code, char32_t before)>;

struct TextLimits {
    /** Widest a row may be in pixels; 0 = no limit */
    float maxWidth = 0.0f;
    /** Most rows to draw; 0 = no limit */
    size_t maxRows = 0;
    /** Ends text cut by the row limit; empty = cut without a mark */
    std::u32string ellipsis;
};

std::u32string decodeUtf8 (std::string_view text);

struct TextRow {
    std::u32string text;
    /** The width limit ended the row, not a line break or the end of the text */
    bool wrapped = false;

    bool operator== (const TextRow&) const = default;
};

/**
 * Splits text into the rows Wallpaper Engine draws (wallpaper64.exe 2.8.52, FUN_1401ac4e0): one per
 * line, broken at the last blank before `maxWidth`, or inside a word too wide for a row of its own.
 */
std::vector<TextRow> layoutTextRows (std::u32string_view text, const TextLimits& limits, const MeasureGlyph& measure);

/**
 * How much wider each blank of a row gets so the row fills the width limit (`blockalign`, FUN_1401ac4e0).
 * 0 for the last row of a line, and for a row without blanks.
 */
float justifyBlanks (const TextRow& row, float rowWidth, float maxWidth);

/** Pixels per em Wallpaper Engine draws its glyph distance fields at, and font effects are limited in */
constexpr float kFieldPixelsPerEm = 32.0f;

/** Sizes of a font's outline, blur and drop shadow; an outline, blur or shadow of 0 is off */
struct FontEffects {
    float outline = 0.0f;
    float blur = 0.0f;
    float shadow = 0.0f;
    glm::vec2 shadowOffset = { 0.0f, 0.0f };
};

/**
 * Turns font effect sizes from text pixels into distance field pixels, no larger than the field around a
 * glyph can hold (wallpaper64.exe 2.8.52, FUN_1401afc30).
 */
FontEffects fitFontEffects (const FontEffects& effects, float pixelsPerEm);

/**
 * How far a screen anchor moves text, in canvas pixels with y up, so it keeps its distance from the
 * visible edge when the screen crops the canvas (wallpaper64.exe 2.8.52, 0x1402546a0).
 *
 * @param cropped Canvas pixels hidden at the left, top, right and bottom
 */
glm::vec2 screenAnchorOffset (std::string_view anchor, const glm::vec4& cropped);

} // namespace WallpaperEngine::Render::Objects
