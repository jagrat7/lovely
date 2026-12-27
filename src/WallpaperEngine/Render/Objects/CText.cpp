#include "CText.h"
#include "CPath.h"
#include "Effects/EngineUniforms.h"

#include "CImage.h"
#include "Kerning.h"
#include "TextLayout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <map>
#include <ranges>
#include <utility>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_SIZES_H

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/component_wise.hpp>
#include <glm/gtx/euler_angles.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

using namespace WallpaperEngine::Render::Objects;

namespace {
// TODO: Phase 2 - load font from wallpaper's materials/fonts/ using AssetLocator
// Phase 1 uses a system font instead of the font shipped by the wallpaper.
// Wallpaper Engine bundles .ttf files in `materials/fonts/`; wiring those in
// is deferred to Phase 2 along with dynamic/scripted text.
const std::vector<std::string> kFontCandidates = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
};

const char* kVertexShader = R"glsl(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aCell;
uniform mat4 uMVP;
uniform mat4 uScreenMVP;
out vec2 vUV;
out vec3 vScreen;
flat out vec4 vCell;
void main() {
    vUV = aUV;
    vCell = aCell;
    vScreen = (uScreenMVP * vec4(aPos, 0.0, 1.0)).xyw;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)glsl";

// Distances are in pixels of Wallpaper Engine's 32 pixels per em fields, positive inside a glyph. The
// coverage, outline and shadow follow its assets/shaders/font.frag, which reads them from an MSDF
const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
in vec3 vScreen;
flat in vec4 vCell;
uniform sampler2D uTexture;
uniform vec4 uColor;
uniform int uMode;
uniform float uFieldRange;
uniform float uFieldScale;
uniform bvec3 uEffects;
uniform vec4 uSizes;
uniform vec3 uOutlineColor;
uniform vec4 uShadow;
uniform vec2 uShadowOffset;
out vec4 FragColor;

float distanceAt(vec2 texel) {
    vec2 inCell = clamp(texel, vCell.xy + 0.5, vCell.zw - 0.5);
    return (texture(uTexture, inCell / vec2(textureSize(uTexture, 0))).r - 128.0 / 255.0) * uFieldRange;
}

float coverage(float distance, float threshold, float radius) {
    if (uEffects.y || uEffects.z) {
        float halfWidth = max(radius, 0.5);
        return smoothstep(-halfWidth, halfWidth, distance + threshold - 0.5);
    }
    return clamp(distance + threshold, 0.0, 1.0);
}

vec4 fieldColor() {
    float outline = uSizes.x;
    float blur = uSizes.y;
    float distance = distanceAt(vUV);
    if (!uEffects.y) {
        // Without a blur the edge is one screen pixel wide, whatever the text's size and scale
        vec2 texelsPerPixel = sqrt(dFdx(vUV) * dFdx(vUV) + dFdy(vUV) * dFdy(vUV)) / uFieldScale;
        float pixels = max(0.5 * dot(vec2(uFieldRange), 1.0 / texelsPerPixel), 1.0) / uFieldRange;
        distance *= pixels;
        outline *= pixels;
    }
    float fill = coverage(distance, 0.5, blur);
    vec4 glyph = uEffects.x
        ? vec4(mix(uOutlineColor, uColor.rgb, fill), coverage(distance, 0.5 + outline, blur) * uColor.a)
        : vec4(uColor.rgb, fill * uColor.a);
    if (!uEffects.z) {
        return glyph;
    }
    float edge = 0.5 + (uEffects.x ? uSizes.x : 0.0);
    float shadow = coverage(distanceAt(vUV - uShadowOffset * uFieldScale), edge, uSizes.z);
    shadow = clamp(uShadow.a * shadow, 0.0, 1.0) * uColor.a * (1.0 - glyph.a);
    float alpha = glyph.a + shadow;
    return vec4((glyph.rgb * glyph.a + uShadow.rgb * shadow) / max(alpha, 1e-6), alpha);
}

void main() {
    if (uMode == 0) {
        FragColor = uColor;
    } else if (uMode == 1) {
        FragColor = vec4(uColor.rgb, uColor.a * texture(uTexture, vUV).r);
    } else if (uMode == 2) {
        FragColor = fieldColor();
    } else {
        FragColor = vec4(texture(uTexture, vScreen.xy / vScreen.z * 0.5 + 0.5).rgb, 0.0);
    }
}
)glsl";

enum DrawMode { DrawMode_Background, DrawMode_Coverage, DrawMode_Field, DrawMode_Scene };

// Wallpaper Engine's fields reach 12 of their pixels past a glyph. Ours have twice its resolution, as one
// channel rounds sharp corners where its three do not
constexpr int kFieldEmPixels = 64;
constexpr float kFieldScale = kFieldEmPixels / kFieldPixelsPerEm;
constexpr int kFieldSpread = static_cast<int> (12 * kFieldScale);

GLuint compileShader (GLenum type, const char* source) {
    GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);

    GLint status = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("CText shader compile failed: ", log);
	glDeleteShader (shader);
	return 0;
    }
    return shader;
}
} // namespace

CText::CText (Wallpapers::CScene& scene, const Text& text) :
    CObject (scene, text), ScriptableObject (scene, text), m_text (text) {
    this->registerProperty ("color", *text.color->value);
    this->registerProperty ("alpha", *text.alpha->value);
    this->registerProperty ("origin", *text.origin->value);
    this->registerProperty ("angles", *text.groupAngles->value);
    this->registerProperty ("scale", *text.scale->value);
    this->registerProperty ("visible", *text.visible->value);
    this->registerProperty ("pointSize", *text.pointSize->value, "pointsize");
    this->registerProperty ("text", *text.text->value);
    this->registerProperty ("backgroundcolor", *text.backgroundcolor->value);
    this->registerProperty ("backgroundbrightness", *text.backgroundBrightness->value);
    this->registerProperty ("anchor", *text.anchor->value);
    this->registerProperty ("outline", *text.outline->value);
    this->registerProperty ("outlinethickness", *text.outlineThickness->value);
    this->registerProperty ("outlinecolor", *text.outlineColor->value);
    this->registerProperty ("blur", *text.blur->value);
    this->registerProperty ("blursize", *text.blurSize->value);
    this->registerProperty ("dropshadow", *text.dropShadow->value);
    this->registerProperty ("dropshadowsize", *text.dropShadowSize->value);
    this->registerProperty ("dropshadowopacity", *text.dropShadowOpacity->value);
    this->registerProperty ("dropshadowcolor", *text.dropShadowColor->value);
    this->registerProperty ("dropshadowoffset", *text.dropShadowOffset->value);
    // The rest decides where the glyphs go
    const std::pair<const char*, DynamicValue*> layout[] = {
	{ "horizontalalign", text.alignment->value.get () },
	{ "verticalalign", text.verticalalign->value.get () },
	{ "opaquebackground", text.opaquebackground->value.get () },
	{ "padding", text.padding->value.get () },
	{ "limitwidth", text.limitwidth->value.get () },
	{ "maxwidth", text.maxwidth->value.get () },
	{ "limitrows", text.limitrows->value.get () },
	{ "maxrows", text.maxrows->value.get () },
	{ "limituseellipsis", text.limituseellipsis->value.get () },
	{ "spacing", text.spacing->value.get () },
	{ "blockalign", text.blockalign->value.get () },
	{ "msdf", text.msdf->value.get () },
    };
    for (const auto& [name, value] : layout) {
	this->registerProperty (name, *value);
	m_listeners.push_back (value->listen ([this] (const auto&, auto) { m_moved = true; }));
    }
    this->registerProperty ("font", *text.font->value);
    m_listeners.push_back (text.font->value->listen ([this] (const auto&, auto) { m_fontChanged = true; }));
    if (text.layer != nullptr) {
	this->registerEffects (*text.layer);
    }
    if (text.layer != nullptr && text.layer->pathDeform != nullptr) {
	this->registerPathDeform (*text.layer->pathDeform);
	this->registerProperty ("pathdeformalign", *text.layer->pathDeform->align->value);
    }
}

CText::~CText () {
    for (const auto& forget : m_listeners) {
	forget ();
    }
    if (m_vbo != 0) {
	glDeleteBuffers (1, &m_vbo);
    }
    if (m_vao != 0) {
	glDeleteVertexArrays (1, &m_vao);
    }
    if (m_program != 0) {
	glDeleteProgram (m_program);
    }
    if (m_texture != 0) {
	glDeleteTextures (1, &m_texture);
    }
    if (m_fieldTexture != 0) {
	glDeleteTextures (1, &m_fieldTexture);
    }
    // It holds on to the face
    m_kerning.reset ();
    if (m_ftFace != nullptr) {
	FT_Done_Face (m_ftFace);
    }
    if (m_ftLibrary != nullptr) {
	FT_Done_FreeType (m_ftLibrary);
    }
}

void CText::setup () {
    const bool scripted = m_text.text->value->getScriptSource ().has_value ();
    const auto& text = m_text.text->value->getString ();

    // Nothing to render and no script to produce text later -> bail.
    if (text.empty () && !scripted) {
	return;
    }

    if (!initFreeType ()) {
	return;
    }

    if (!loadEmbeddedFont () && !loadSystemFont ()) {
	return;
    }

    m_usesLayer = wantsLayer ();
    applyPointSize ();
    m_usesFields = wantsFields ();

    buildShader ();
    // Scripted text may have an empty placeholder; use a single space so the
    // glyph texture has non-zero dimensions until the script produces a value.
    rebuildTextureFrom (text.empty () ? std::string (" ") : text);

    m_valid = m_program != 0 && m_vao != 0;

    if (m_valid && m_usesLayer) {
	fitLayer ();
    }
}

bool CText::initFreeType () {
    if (FT_Init_FreeType (&m_ftLibrary) == 0) {
	const FT_Int spread = kFieldSpread;
	FT_Property_Set (m_ftLibrary, "bsdf", "spread", &spread);
	return true;
    }
    sLog.error ("CText: FT_Init_FreeType failed for object ", m_text.name);
    return false;
}

bool CText::loadEmbeddedFont () {
    // Wallpapers packed in .pkg don't expose physical paths, so we read the font
    // into memory and use FT_New_Memory_Face. m_fontData must outlive the face.
    // `systemfont_*` references signal "use a system font"; let the fallback handle them.
    if (m_text.font->value->getString ().empty () || m_text.font->value->getString ().rfind ("systemfont_", 0) == 0) {
	return false;
    }

    try {
	m_fontData = readFont (getAssetLocator (), m_text.font->value->getString ());

	if (FT_New_Memory_Face (
		m_ftLibrary, m_fontData->data (), static_cast<FT_Long> (m_fontData->size ()), 0, &m_ftFace
	    )
	    == 0) {
	    return true;
	}

	sLog.error (
	    "CText: FT_New_Memory_Face failed for '", m_text.font->value->getString (), "', falling back to system font"
	);
    } catch (const std::exception& e) {
	sLog.error (
	    "CText: cannot read font '", m_text.font->value->getString (), "': ", e.what (),
	    ", falling back to system font"
	);
    }

    m_fontData.reset ();
    return false;
}

std::shared_ptr<const std::vector<uint8_t>>
CText::readFont (const Assets::AssetLocator& locator, const std::string& path) {
    // keyed by the locator's id, not its address: a later locator can reuse the address while text
    // objects of the old wallpaper still hold its fonts
    static std::map<std::pair<uint64_t, std::string>, std::weak_ptr<const std::vector<uint8_t>>> shared;
    const auto key = std::make_pair (locator.getId (), path);

    if (const auto found = shared.find (key); found != shared.end ()) {
	if (auto font = found->second.lock ()) {
	    return font;
	}
    }

    const auto stream = locator.read (path);
    stream->seekg (0, std::ios::end);
    const auto size = stream->tellg ();
    stream->seekg (0, std::ios::beg);
    auto font = std::make_shared<std::vector<uint8_t>> (static_cast<size_t> (size));
    stream->read (reinterpret_cast<char*> (font->data ()), size);

    std::erase_if (shared, [] (const auto& entry) { return entry.second.expired (); });
    shared[key] = font;
    return font;
}

bool CText::loadSystemFont () {
    std::string fontPath;
    for (const auto& candidate : kFontCandidates) {
	if (std::filesystem::exists (candidate)) {
	    fontPath = candidate;
	    break;
	}
    }
    if (fontPath.empty ()) {
	sLog.error ("CText: no usable system font found");
	return false;
    }
    if (FT_New_Face (m_ftLibrary, fontPath.c_str (), 0, &m_ftFace) != 0) {
	sLog.error ("CText: FT_New_Face failed for ", fontPath);
	return false;
    }
    return true;
}

bool CText::reloadFont () {
    auto* const face = std::exchange (m_ftFace, nullptr);
    const auto data = m_fontData;
    if (!loadEmbeddedFont () && !loadSystemFont ()) {
	// Better the font it had than none
	m_ftFace = face;
	m_fontData = data;
	return false;
    }
    m_kerning.reset ();
    FT_Done_Face (face);
    m_pointSize = 0.0f;
    // The distance fields are the old font's
    m_fields.clear ();
    std::ranges::fill (m_fieldPixels, 0);
    m_fieldShelf = { 0, 0 };
    m_fieldShelfHeight = 0;
    return true;
}

void CText::effectsChanged () {
    if (m_layer != nullptr) {
	m_layer->effectsChanged ();
    }
}

std::optional<glm::vec3> CText::cursorLocalPosition (const glm::vec3& position) const {
    if (!m_valid || !m_text.visible->value->getBool () || bendsAlong (m_text) != nullptr) {
	return std::nullopt;
    }
    return this->onPlane (position, m_alignOffset * glm::vec2 (1.0f, -1.0f), m_quadSize);
}

bool CText::applyPointSize () {
    // Wallpaper Engine rasterizes text at 300 DPI whatever the canvas size, and clamps the size
    // (wallpaper64.exe 2.8.52, FUN_1401ac4e0 and FUN_1401a8bc0)
    constexpr int kDpi = 300;
    const float pointSize = std::clamp (m_text.pointSize->value->getFloat (), 1.0f, 256.0f);
    if (pointSize == m_pointSize) {
	return false;
    }
    m_pointSize = pointSize;
    FT_Set_Char_Size (m_ftFace, 0, static_cast<FT_F26Dot6> (pointSize * 64.0f), kDpi, kDpi);
    if (m_kerning == nullptr) {
	m_kerning = std::make_unique<Kerning> (m_ftFace);
    } else {
	m_kerning->resized ();
    }
    return true;
}

namespace {
glm::vec2 computeTextAlignmentOffset (
    const std::string& horizontalAlign, const std::string& verticalAlign, const glm::vec4& glyphBounds,
    const float ascender, const float descender, const float lineSpacing, const size_t lineCount
) {
    const float width = glyphBounds.z - glyphBounds.x;
    const float boundsCenterY = (glyphBounds.y + glyphBounds.w) * 0.5f;
    const float followingRows = static_cast<float> (lineCount > 0 ? lineCount - 1 : 0);

    float x = 0.0f;
    if (horizontalAlign == "left") {
	x = width * 0.5f;
    } else if (horizontalAlign == "right") {
	x = width * -0.5f;
    }

    float verticalReference;
    if (verticalAlign == "top") {
	verticalReference = ascender;
    } else if (verticalAlign == "bottom") {
	verticalReference = descender - followingRows * lineSpacing;
    } else {
	verticalReference = (ascender - followingRows * lineSpacing) * 0.5f;
    }

    return { x, boundsCenterY - verticalReference };
}
} // namespace

glm::vec3 CText::backgroundColor () const {
    // Only an HDR scene can show more than full brightness (wallpaper64.exe 2.9.74, FUN_140288bf0)
    const bool hdr = this->getScene ().getScene ().camera.bloom.hdr->value->getBool ();
    return m_text.backgroundcolor->value->getVec3 () * (hdr ? m_text.backgroundBrightness->value->getFloat () : 1.0f);
}

bool CText::goesAlongPath () const {
    return bendsAlong (m_text) != nullptr && m_text.layer->pathDeform->getMode () >= PathDeformMode::Characters;
}

bool CText::wantsLayer () const {
    if (m_text.layer == nullptr || goesAlongPath ()) {
	return false;
    }
    return m_text.layer->colorBlendMode->value->getInt () > 0 || bendsAlong (m_text) != nullptr
	|| std::ranges::any_of (m_text.layer->effects, [] (const auto& effect) {
	       return effect->visible->value->getBool ();
	   });
}

bool CText::wantsFields () const {
    // Any font effect draws from the fields; bitmap fonts have no outlines to make them from
    return FT_IS_SCALABLE (m_ftFace)
	&& (m_text.msdf->value->getBool () || goesAlongPath () || m_text.outline->value->getBool ()
	    || m_text.blur->value->getBool () || m_text.dropShadow->value->getBool ());
}

void CText::rebuildTextureFrom (const std::string& text) {
    // Lays the text out in rows, then rasterizes every glyph into a single grayscale bitmap, or places a
    // quad per glyph that draws from its distance field.
    //
    // Safe to call repeatedly: GL handles (texture, VAO, VBO) are reused when
    // already allocated, so dynamic/scripted text can regenerate the glyph
    // bitmap every time the rendered string changes without leaking.
    FT_GlyphSlot slot = m_ftFace->glyph;
    const auto load = [&] (const char32_t code, const FT_Int32 flags) {
	return FT_Load_Char (m_ftFace, code == U'\t' ? U' ' : code, flags) == 0;
    };
    const auto advance
	= [&] { return static_cast<float> (slot->advance.x >> 6) + m_text.spacing->value->getVec2 ().x; };
    const auto measure = [&] (const char32_t code, const char32_t before) -> GlyphExtent {
	if (!load (code, FT_LOAD_DEFAULT)) {
	    return { 0.0f, 0.0f };
	}
	const auto& metrics = slot->metrics;
	return { advance (), static_cast<float> ((metrics.horiBearingX + metrics.width) >> 6),
		 m_kerning->between (before, code) };
    };

    const std::u32string ellipsis = FT_Get_Char_Index (m_ftFace, U'\u2026') != 0 ? U"\u2026" : U"...";
    const float maxWidth = m_text.limitwidth->value->getBool () ? m_text.maxwidth->value->getFloat () : 0.0f;
    const auto rows = layoutTextRows (
	decodeUtf8 (text),
	{ .maxWidth = maxWidth,
	  .maxRows = m_text.limitrows->value->getBool ()
	      ? static_cast<size_t> (std::max (m_text.maxrows->value->getInt (), 0))
	      : 0,
	  .ellipsis = m_text.limituseellipsis->value->getBool () ? ellipsis : U"" },
	measure
    );

    const auto& metrics = m_ftFace->size->metrics;
    const float ascender = static_cast<float> (metrics.ascender >> 6);
    const float descender = static_cast<float> (metrics.descender >> 6);
    const float lineSpacing = static_cast<float> (metrics.height >> 6) + m_text.spacing->value->getVec2 ().y;

    // Ink bounds relative to the first row's pen start, y up. Accents and swashes reach past the font's own box
    float left = 0.0f, right = 0.0f, top = ascender;
    float bottom = ascender - static_cast<float> (rows.size ()) * lineSpacing;
    std::vector<float> rowWidths, gaps;
    for (size_t row = 0; row < rows.size (); row++) {
	const float baseline = -static_cast<float> (row) * lineSpacing;
	float pen = 0.0f, rowLeft = 0.0f, rowRight = 0.0f;
	char32_t before = 0;
	for (const char32_t code : rows[row].text) {
	    pen += m_kerning->between (std::exchange (before, code), code);
	    if (!load (code, FT_LOAD_RENDER)) {
		continue;
	    }
	    const float glyphLeft = pen + static_cast<float> (slot->bitmap_left);
	    const float glyphTop = baseline + static_cast<float> (slot->bitmap_top);
	    rowLeft = std::min (rowLeft, glyphLeft);
	    rowRight = std::max (rowRight, glyphLeft + static_cast<float> (slot->bitmap.width));
	    top = std::max (top, glyphTop);
	    bottom = std::min (bottom, glyphTop - static_cast<float> (slot->bitmap.rows));
	    pen += advance ();
	}
	const float gap
	    = m_text.blockalign->value->getBool () ? justifyBlanks (rows[row], rowRight - rowLeft, maxWidth) : 0.0f;
	if (gap != 0.0f) {
	    rowRight = rowLeft + maxWidth;
	}
	gaps.push_back (gap);
	rowWidths.push_back (rowRight - rowLeft);
	left = std::min (left, rowLeft);
	right = std::max (right, rowRight);
    }
    const float widest = *std::ranges::max_element (rowWidths);

    // Padding only grows the background, and the room effects have around the text. It never moves the text
    const glm::ivec2 padding = m_text.opaquebackground->value->getBool () || m_usesLayer
	? glm::ivec2 (glm::clamp (m_text.padding->value->getVec2 (), 0.0f, 512.0f))
	: glm::ivec2 (0);
    GLint maxTextureSize = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    const glm::ivec2 size = glm::clamp (
	glm::ivec2 (glm::ceil (glm::vec2 (right - left, top - bottom))) + padding * 2, 1, maxTextureSize
    );

    const auto& alignment = m_text.alignment->value->getString ();
    std::vector<PlacedGlyph> glyphs;
    size_t word = 0;
    for (size_t row = 0; row < rows.size (); row++) {
	const float slack = widest - rowWidths[row];
	const float indent = alignment == "right" ? slack : alignment == "left" ? 0.0f : std::floor (slack / 2.0f);
	const float baseline = static_cast<float> (padding.y) + top + static_cast<float> (row) * lineSpacing;
	float pen = static_cast<float> (padding.x) - left + indent;
	char32_t before = 0;
	for (const char32_t code : rows[row].text) {
	    pen += m_kerning->between (std::exchange (before, code), code);
	    if (!load (code, FT_LOAD_DEFAULT)) {
		continue;
	    }
	    const bool blank = code == U' ' || code == U'\t';
	    if (blank) {
		word++;
	    } else {
		glyphs.push_back ({ code, { pen, baseline }, advance (), word });
	    }
	    pen += advance () + (blank ? gaps[row] : 0.0f);
	}
	word++;
    }

    m_quadSize = glm::vec2 (size);
    m_lastRenderedText = text;

    const glm::vec2 aligned = computeTextAlignmentOffset (
	alignment, m_text.verticalalign->value->getString (), { left, bottom, right, top }, ascender, descender,
	lineSpacing, rows.size ()
    );
    m_alignOffset = { aligned.x, -aligned.y };

    if (m_usesFields) {
	m_fieldVertices = fieldVertices (glyphs);
	uploadVertices (m_fieldVertices);
	m_glyphs = std::move (glyphs);
    } else {
	rasterize (glyphs, size);
	uploadVertices ({});
    }
}

void CText::rasterize (const std::vector<PlacedGlyph>& glyphs, const glm::ivec2& size) {
    FT_GlyphSlot slot = m_ftFace->glyph;
    std::vector<uint8_t> pixels (static_cast<size_t> (size.x) * size.y, 0);

    for (const auto& glyph : glyphs) {
	const auto& pen = glyph.pen;
	if (FT_Load_Char (m_ftFace, glyph.code, FT_LOAD_RENDER) != 0) {
	    continue;
	}
	const auto& bmp = slot->bitmap;
	const glm::ivec2 origin = glm::ivec2 (glm::round (pen)) + glm::ivec2 (slot->bitmap_left, -slot->bitmap_top);
	for (int y = 0; y < static_cast<int> (bmp.rows); ++y) {
	    for (int x = 0; x < static_cast<int> (bmp.width); ++x) {
		const glm::ivec2 at = origin + glm::ivec2 (x, y);
		if (at.x < 0 || at.x >= size.x || at.y < 0 || at.y >= size.y) {
		    continue;
		}
		// Slanted glyphs overlap their neighbour's box
		auto& pixel = pixels[static_cast<size_t> (at.y) * size.x + at.x];
		pixel = std::max (pixel, bmp.buffer[y * bmp.pitch + x]);
	    }
	}
    }

    const bool firstUpload = (m_texture == 0);
    if (firstUpload) {
	glGenTextures (1, &m_texture);
    }
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RED, size.x, size.y, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    // Scenes scale text down a lot, which shimmers without mipmaps
    glGenerateMipmap (GL_TEXTURE_2D);
    if (firstUpload) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}

void CText::loadFields (const std::vector<PlacedGlyph>& glyphs) {
    constexpr int kAtlasWidth = 1024;
    FT_Size textSize = m_ftFace->size;
    FT_Size fieldSize = nullptr;
    if (FT_New_Size (m_ftFace, &fieldSize) != 0) {
	return;
    }
    FT_Activate_Size (fieldSize);
    FT_Set_Pixel_Sizes (m_ftFace, 0, kFieldEmPixels);

    bool added = false;
    for (const auto& glyph : glyphs) {
	if (m_fields.contains (glyph.code)) {
	    continue;
	}
	auto& field = m_fields[glyph.code];
	FT_GlyphSlot slot = m_ftFace->glyph;
	// From the rendered glyph: FreeType is ten times slower from the outline, and wrong where contours overlap
	if (FT_Load_Char (m_ftFace, glyph.code, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_RENDER) != 0
	    || FT_Render_Glyph (slot, FT_RENDER_MODE_SDF) != 0) {
	    continue;
	}
	const auto& bmp = slot->bitmap;
	const glm::ivec2 size (bmp.width, bmp.rows);
	if (size.x == 0 || size.y == 0 || size.x > kAtlasWidth) {
	    continue;
	}
	if (m_fieldShelf.x + size.x > kAtlasWidth) {
	    m_fieldShelf = { 0, m_fieldShelf.y + m_fieldShelfHeight };
	    m_fieldShelfHeight = 0;
	}
	m_fieldShelfHeight = std::max (m_fieldShelfHeight, size.y);
	m_fieldPixels.resize (static_cast<size_t> (kAtlasWidth) * (m_fieldShelf.y + m_fieldShelfHeight), 0);
	for (int y = 0; y < size.y; y++) {
	    std::copy_n (
		bmp.buffer + y * bmp.pitch, size.x,
		m_fieldPixels.data () + static_cast<size_t> (m_fieldShelf.y + y) * kAtlasWidth + m_fieldShelf.x
	    );
	}
	field = { .cell = glm::vec4 (m_fieldShelf, m_fieldShelf + size),
		  .bearing = { slot->bitmap_left, -slot->bitmap_top } };
	m_fieldShelf.x += size.x;
	added = true;
    }

    FT_Activate_Size (textSize);
    FT_Done_Size (fieldSize);

    if (!added) {
	return;
    }
    if (m_fieldTexture == 0) {
	glGenTextures (1, &m_fieldTexture);
    }
    glBindTexture (GL_TEXTURE_2D, m_fieldTexture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (
	GL_TEXTURE_2D, 0, GL_RED, kAtlasWidth, static_cast<GLsizei> (m_fieldPixels.size () / kAtlasWidth), 0, GL_RED,
	GL_UNSIGNED_BYTE, m_fieldPixels.data ()
    );
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

std::vector<CText::Vertex> CText::fieldVertices (const std::vector<PlacedGlyph>& glyphs) {
    loadFields (glyphs);

    const float scale = static_cast<float> (m_ftFace->size->metrics.y_ppem) / kFieldEmPixels;
    const glm::vec2 corner = m_alignOffset - m_quadSize * 0.5f;
    std::vector<Vertex> vertices;
    vertices.reserve (glyphs.size () * 6);
    for (const auto& glyph : glyphs) {
	const auto& [cell, bearing] = m_fields[glyph.code];
	// Six corners for every glyph, also for one without ink, so verticesAlongPath finds a glyph's own
	const glm::vec2 size (cell.z - cell.x, cell.w - cell.y);
	for (const glm::vec2 at : { glm::vec2 (0, 0), { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } }) {
	    vertices.push_back ({ .position = corner + glyph.pen + (bearing + at * size) * scale,
				  .uv = glm::vec2 (cell) + at * size,
				  .cell = cell });
	}
    }
    return vertices;
}

std::vector<CText::Vertex> CText::verticesAlongPath () const {
    const auto* path = bendsAlong (m_text);
    if (path == nullptr || m_glyphs.empty ()) {
	return {};
    }
    const auto& bend = *m_text.layer->pathDeform;
    const auto& curve = path->getCurve ();
    const float total = curve.getLength ();
    const float corner = m_alignOffset.x - m_quadSize.x * 0.5f;
    const auto from = [&] (const PlacedGlyph& glyph) { return corner + glyph.pen.x; };
    const auto to = [&] (const PlacedGlyph& glyph) { return corner + glyph.pen.x + glyph.advance; };

    float left = from (m_glyphs.front ()), right = to (m_glyphs.front ());
    for (const auto& glyph : m_glyphs) {
	left = std::min (left, from (glyph));
	right = std::max (right, to (glyph));
    }
    const float start = curve.span (
	bend.progress->value->getFloat (), right - left, bend.stayAtStart->value->getBool (),
	bend.stayAtEnd->value->getBool ()
    ).x;
    const bool words = bend.getMode () == PathDeformMode::Words;
    const bool turns = bend.align->value->getBool ();

    // As FUN_1401c1040 of wallpaper64.exe 2.9.74 places them: the middle of each piece on the path, and none
    // that would hang over the end of an open one
    std::vector<Vertex> result;
    for (size_t first = 0, last = 0; first < m_glyphs.size (); first = last) {
	for (last = first + 1; words && last < m_glyphs.size () && m_glyphs[last].word == m_glyphs[first].word;) {
	    last++;
	}
	const float begin = from (m_glyphs[first]), end = to (m_glyphs[last - 1]);
	const float middle = (begin + end) * 0.5f;
	const float place = start + begin - left;
	if (total <= 0.0f || (!curve.isClosed () && (place < -0.01f || place + end - begin > total + 0.01f))) {
	    continue;
	}
	const auto pose = curve.at ((start + middle - left) / total);
	const glm::vec2 ahead = glm::vec2 (pose.tangent);
	const glm::vec2 up (-ahead.y, ahead.x);
	const float row = m_quadSize.y * 0.5f - m_alignOffset.y - m_glyphs[first].pen.y;
	for (size_t i = first * 6; i < last * 6; i++) {
	    auto vertex = m_fieldVertices[i];
	    // Positions count y down and the path counts it up
	    const glm::vec2 offset (vertex.position.x - middle, -vertex.position.y - row);
	    const glm::vec2 at = glm::vec2 (pose.position) + up * row
		+ (turns ? ahead * offset.x + up * offset.y : offset);
	    vertex.position = { at.x, -at.y };
	    result.push_back (vertex);
	}
    }
    return result;
}

void CText::buildShader () {
    GLuint vs = compileShader (GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compileShader (GL_FRAGMENT_SHADER, kFragmentShader);
    if (vs == 0 || fs == 0) {
	if (vs) {
	    glDeleteShader (vs);
	}
	if (fs) {
	    glDeleteShader (fs);
	}
	return;
    }

    m_program = glCreateProgram ();
    glAttachShader (m_program, vs);
    glAttachShader (m_program, fs);
    glLinkProgram (m_program);
    glDeleteShader (vs);
    glDeleteShader (fs);

    GLint status = GL_FALSE;
    glGetProgramiv (m_program, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetProgramInfoLog (m_program, sizeof (log), nullptr, log);
	sLog.error ("CText program link failed: ", log);
	glDeleteProgram (m_program);
	m_program = 0;
	return;
    }

    m_uMVP = glGetUniformLocation (m_program, "uMVP");
    m_uColor = glGetUniformLocation (m_program, "uColor");
    m_uScreenMVP = glGetUniformLocation (m_program, "uScreenMVP");
    m_uMode = glGetUniformLocation (m_program, "uMode");
    m_uEffects = glGetUniformLocation (m_program, "uEffects");
    m_uSizes = glGetUniformLocation (m_program, "uSizes");
    m_uOutlineColor = glGetUniformLocation (m_program, "uOutlineColor");
    m_uShadow = glGetUniformLocation (m_program, "uShadow");
    m_uShadowOffset = glGetUniformLocation (m_program, "uShadowOffset");

    glUseProgram (m_program);
    glUniform1i (glGetUniformLocation (m_program, "uTexture"), 0);
    glUniform1f (glGetUniformLocation (m_program, "uFieldRange"), 2.0f * kFieldSpread / kFieldScale);
    glUniform1f (glGetUniformLocation (m_program, "uFieldScale"), kFieldScale);
}

void CText::uploadVertices (const std::vector<Vertex>& fields) {
    // Quad centered at the origin, sized in pixels. Scene-space placement is
    // done via the model matrix using the object's origin/scale. VBO contents
    // are re-uploaded whenever the glyph bitmap is rebuilt so the quad always
    // matches the current texture dimensions.
    //
    // With vflip=true (Wayland/GLFW), GL y- = screen top. So the quad bottom (y=-hy,
    // lower GL y) appears at screen top. UV.v=0 here = FT glyph top -> shows at screen top
    std::vector<Vertex> vertices;
    vertices.reserve (6 + fields.size ());
    for (const glm::vec2 at : { glm::vec2 (0, 0), { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } }) {
	vertices.push_back ({ .position = m_alignOffset + (at - 0.5f) * m_quadSize, .uv = at, .cell = {} });
    }
    vertices.insert (vertices.end (), fields.begin (), fields.end ());
    m_fieldVertexCount = static_cast<GLsizei> (fields.size ());

    const bool firstUpload = (m_vao == 0);
    if (firstUpload) {
	glGenVertexArrays (1, &m_vao);
	glGenBuffers (1, &m_vbo);
    }
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (vertices.size () * sizeof (Vertex)), vertices.data (), GL_DYNAMIC_DRAW
    );
    if (firstUpload) {
	const auto attribute = [] (const GLuint index, const GLint components, const size_t offset) {
	    glEnableVertexAttribArray (index);
	    glVertexAttribPointer (
		index, components, GL_FLOAT, GL_FALSE, sizeof (Vertex), reinterpret_cast<void*> (offset)
	    );
	};
	attribute (0, 2, offsetof (Vertex, position));
	attribute (1, 2, offsetof (Vertex, uv));
	attribute (2, 4, offsetof (Vertex, cell));
    }
    glBindVertexArray (0);
}

void CText::draw (const glm::mat4& mvp) const {
    // RGB timelines produce a vec3. Its zero padding is not an alpha channel.
    const auto& tint = *m_text.color->value;
    const glm::vec4 color = tint.getType () == WallpaperEngine::Data::Model::DynamicValue::Vec3
	? glm::vec4 (tint.getVec3 (), 1.0f)
	: tint.getVec4 ();
    const float alpha = m_text.alpha->value->getFloat ();

    glUseProgram (m_program);
    glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (mvp));
    glActiveTexture (GL_TEXTURE0);
    glBindVertexArray (m_vao);

    if (m_text.opaquebackground->value->getBool () && !m_usesLayer && !goesAlongPath ()) {
	const glm::vec3 background = this->backgroundColor ();
	glUniform4f (m_uColor, background.r, background.g, background.b, alpha);
	glUniform1i (m_uMode, DrawMode_Background);
	glDrawArrays (GL_TRIANGLES, 0, 6);
    }

    glUniform4f (m_uColor, color.r, color.g, color.b, color.a * alpha);
    if (m_usesFields) {
	const bool outline = m_text.outline->value->getBool ();
	const bool blur = m_text.blur->value->getBool ();
	const bool shadow = m_text.dropShadow->value->getBool ();
	const auto sizes = fitFontEffects (
	    { .outline = outline ? std::max (m_text.outlineThickness->value->getFloat (), 1.0f) : 0.0f,
	      .blur = blur ? std::max (m_text.blurSize->value->getFloat (), 0.01f) : 0.0f,
	      .shadow = shadow ? std::max (m_text.dropShadowSize->value->getFloat (), 0.01f) : 0.0f,
	      .shadowOffset = m_text.dropShadowOffset->value->getVec2 () },
	    static_cast<float> (m_ftFace->size->metrics.y_ppem)
	);
	const glm::vec3 outlineColor = m_text.outlineColor->value->getVec3 ();
	const glm::vec4 shadowColor (
	    m_text.dropShadowColor->value->getVec3 (), m_text.dropShadowOpacity->value->getFloat ()
	);
	glUniform3i (m_uEffects, outline, blur, shadow);
	glUniform4f (m_uSizes, sizes.outline, sizes.blur, sizes.shadow, 0.0f);
	glUniform3fv (m_uOutlineColor, 1, glm::value_ptr (outlineColor));
	glUniform4fv (m_uShadow, 1, glm::value_ptr (shadowColor));
	glUniform2fv (m_uShadowOffset, 1, glm::value_ptr (sizes.shadowOffset));
	glUniform1i (m_uMode, DrawMode_Field);
	glBindTexture (GL_TEXTURE_2D, m_fieldTexture);
	glDrawArrays (GL_TRIANGLES, 6, m_fieldVertexCount);
    } else {
	glUniform1i (m_uMode, DrawMode_Coverage);
	glBindTexture (GL_TEXTURE_2D, m_texture);
	glDrawArrays (GL_TRIANGLES, 0, 6);
    }
    glBindVertexArray (0);
}

void CText::fitLayer () {
    glm::vec2 size = m_quadSize;
    if (m_layerFBO != nullptr) {
	// The text is stretched over the whole layer, so effects measured in pixels need it to be about its size.
	// Text that blinks keeps its layer, and so does one other layers read, as they hold on to its FBOs
	const glm::vec2 fill = size / glm::vec2 (m_layerFBO->getRealWidth (), m_layerFBO->getRealHeight ());
	const bool blank = m_lastRenderedText.find_first_not_of (" \t\n") == std::string::npos;
	if (blank || getScene ().isCompositeShared (getId ())
	    || (glm::compMax (fill) <= 1.0f && glm::compMin (fill) >= 0.75f)) {
	    return;
	}
	// Rebuilding the effects is slow, so text that changes gets some room to grow into
	GLint maxTextureSize = 0;
	glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);
	size = glm::min (glm::ceil (size * 1.125f), glm::vec2 (maxTextureSize));
    }

    auto& image = *m_text.layer;
    m_layer.reset ();
    m_layerFBO = getScene ().create (
	image.model->material->passes.front ()->textures.at (0),
	getScene ().isHdrBloom () ? TextureFormat_RGBA16161616f : TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f,
	size, size
    );
    image.size = size;
    image.visible->value->update (m_text.visible->value->getBool (), DynamicValue::UpdateSource::Animation);
    image.scale->value->update (m_text.scale->value->getVec3 (), DynamicValue::UpdateSource::Animation);
    m_layer = std::make_unique<CImage> (getScene (), image);
    m_layer->setup ();
}

void CText::drawLayer (const glm::mat4& mvp, const ResolvedTransform& transform) {
    fitLayer ();

    glBindFramebuffer (GL_FRAMEBUFFER, m_layerFBO->getFramebuffer ());
    glViewport (
	0, 0, static_cast<GLsizei> (m_layerFBO->getRealWidth ()), static_cast<GLsizei> (m_layerFBO->getRealHeight ())
    );
    glColorMask (true, true, true, true);

    const glm::vec2 corner = m_alignOffset - m_quadSize * 0.5f;
    const glm::mat4 toLayer
	= glm::ortho (corner.x, corner.x + m_quadSize.x, corner.y, corner.y + m_quadSize.y, -1.0f, 1.0f);

    // Like Wallpaper Engine (FUN_140253d10), start from the background, or else from what is behind the text,
    // see-through: effects that spread the text's edge mix it with that instead of black
    if (m_text.opaquebackground->value->getBool ()) {
	const glm::vec4 background (this->backgroundColor (), m_text.alpha->value->getFloat ());
	glClearBufferfv (GL_COLOR, 0, glm::value_ptr (background));
    } else {
	glDisable (GL_BLEND);
	glUseProgram (m_program);
	glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (toLayer));
	glUniformMatrix4fv (m_uScreenMVP, 1, GL_FALSE, glm::value_ptr (mvp));
	glUniform1i (m_uMode, DrawMode_Scene);
	glActiveTexture (GL_TEXTURE0);
	glBindTexture (GL_TEXTURE_2D, getScene ().getActiveRenderTarget ()->getTextureID (0));
	glBindVertexArray (m_vao);
	glDrawArrays (GL_TRIANGLES, 0, 6);
    }

    glEnable (GL_BLEND);
    // The same blending again when the image draws the layer (0x140099eb0, 0x140254660), so see-through text
    // gets fainter with an effect there too
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    draw (toLayer);

    auto& image = *m_text.layer;
    image.size = m_quadSize;
    if (bendsAlong (m_text) != nullptr) {
	// The image finds the path by itself, so it takes the text's own place on it
	image.origin->value->update (m_text.origin->value->getVec3 (), DynamicValue::UpdateSource::Animation);
	image.scale->value->update (m_text.scale->value->getVec3 (), DynamicValue::UpdateSource::Animation);
	image.angles->value->update (m_text.groupAngles->value->getVec3 (), DynamicValue::UpdateSource::Animation);
	m_layer->render ();
	return;
    }
    image.scale->value->update (transform.scale, DynamicValue::UpdateSource::Animation);
    glm::vec3 angles;
    glm::extractEulerAngleZYX (glm::mat4 (transform.rotation), angles.z, angles.y, angles.x);
    image.angles->value->update (angles, DynamicValue::UpdateSource::Animation);
    // the image is placed by its center, in canvas pixels with y up
    image.origin->value->update (
	transform.origin
	    + transform.rotation
		* glm::vec3 (m_alignOffset.x * transform.scale.x, -m_alignOffset.y * transform.scale.y, 0.0f),
	DynamicValue::UpdateSource::Animation
    );
    m_layer->render ();
}

void CText::render () {
    if (!m_valid) {
	return;
    }
    // Other layers can read the layer of a hidden text
    if (!m_text.visible->value->getBool () && !(m_usesLayer && getScene ().isCompositeShared (getId ()))) {
	return;
    }

#if !NDEBUG
    std::string str = "Text " + this->getObject ().name + " (" + std::to_string (this->getObject ().id) + ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */
    // The property module has already run this frame, just like color and alpha.
    const auto& current = m_text.text->value->getString ();
    const std::string renderedText = current.empty () ? " " : current;

    const bool changedFont = std::exchange (m_fontChanged, false) && this->reloadFont ();
    const bool resized = applyPointSize ();
    const bool usedFields = std::exchange (m_usesFields, wantsFields ());
    const bool usedLayer = std::exchange (m_usesLayer, wantsLayer ());
    if (changedFont || std::exchange (m_moved, false) || resized || usedFields != m_usesFields
	|| usedLayer != m_usesLayer || renderedText != m_lastRenderedText) {
	rebuildTextureFrom (renderedText);
    }
    const bool wasAlongPath = std::exchange (m_alongPath, m_usesFields && goesAlongPath ());
    if (m_alongPath) {
	uploadVertices (verticesAlongPath ());
    } else if (wasAlongPath && m_usesFields) {
	uploadVertices (m_fieldVertices);
    }

    const auto transform = resolveTransform (m_text);
    glm::vec3 origin = transform.origin;

    static const bool s_textDump = getenv ("LWE_LIGHTDUMP") != nullptr;
    static int s_textDumpCount = 0;
    if (s_textDump && s_textDumpCount < 8) {
	s_textDumpCount++;
	sLog.out (
	    "LWE-TEXTDUMP id=", this->getId (), " resolvedOrigin=(", origin.x, ",", origin.y, ",", origin.z,
	    ") parent=", m_text.parent.has_value () ? *m_text.parent : -1, " quadW=", m_quadSize.x,
	    " maxwidth=", m_text.maxwidth->value->getFloat (), " limitwidth=", m_text.limitwidth->value->getBool (),
	    " text='", m_lastRenderedText, "'"
	);
    }

    // The canvas, not the camera's view: zoom narrows the view, and the origin is in canvas pixels
    const float scene_w = static_cast<float> (getScene ().getWidth ());
    const float scene_h = static_cast<float> (getScene ().getHeight ());
    if (bendsAlong (m_text) == nullptr) {
	const auto uvs = getScene ().getState ().getTextureUVs ();
	const auto [vtop, vbottom] = std::minmax (uvs.vstart, uvs.vend);
	const glm::vec4 cropped = glm::max (
	    glm::vec4 { uvs.ustart * scene_w, vtop * scene_h, (1.0f - uvs.uend) * scene_w, (1.0f - vbottom) * scene_h },
	    0.0f
	);
	origin += glm::vec3 (screenAnchorOffset (m_text.anchor->value->getString (), cropped), 0.0f);
    }
    const glm::vec3 gl_origin = {
	origin.x - scene_w * 0.5f,
	scene_h * 0.5f - origin.y,
	origin.z,
    };

    glm::mat4 model = glm::translate (glm::mat4 (1.0f), gl_origin);
    model *= Effects::EngineUniforms::rotationAbout (glm::vec3 (0.0f), transform.rotation);
    model = glm::scale (model, transform.scale);
    const glm::mat4 mvp = layerProjection (m_text.perspective) * model;

    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    if (m_usesLayer) {
	drawLayer (mvp, { origin, transform.scale, transform.rotation });
#if !NDEBUG
	glPopDebugGroup ();
#endif /* DEBUG */
	return;
    }
    const auto sceneFBO = this->getScene ().getActiveRenderTarget ();
    glBindFramebuffer (GL_FRAMEBUFFER, sceneFBO->getFramebuffer ());
    glViewport (
	0, 0, static_cast<GLsizei> (sceneFBO->getRealWidth ()), static_cast<GLsizei> (sceneFBO->getRealHeight ())
    );
    glColorMask (true, true, true, this->getScene ().isRenderingToComposition ());

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    draw (mvp);
#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}
