#include "CText.h"

#include "TextLayout.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <ranges>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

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
uniform mat4 uMVP;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)glsl";

const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
uniform sampler2D uTexture;
uniform vec4 uColor;
uniform bool uBackground;
out vec4 FragColor;
void main() {
    float coverage = uBackground ? 1.0 : texture(uTexture, vUV).r;
    FragColor = vec4(uColor.rgb, uColor.a * coverage);
}
)glsl";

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
    this->registerProperty ("scale", *text.scale->value);
    this->registerProperty ("visible", *text.visible->value);
    this->registerProperty ("pointSize", *text.pointSize->value);
    this->registerProperty ("text", *text.text->value);
    this->registerProperty ("pointSize", *text.pointSize->value);
}

CText::~CText () {
    if (m_layerHandle != Scripting::kInvalidLayerHandle) {
	this->getScene ().getScriptEngine ().destroyLayer (m_layerHandle);
	m_layerHandle = Scripting::kInvalidLayerHandle;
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

    applyPointSize ();

    buildShader ();
    // Scripted text may have an empty placeholder; use a single space so the
    // glyph texture has non-zero dimensions until the script produces a value.
    rebuildTextureFrom (text.empty () ? std::string (" ") : text);

    if (scripted) {
	initScriptLayer ();
    }

    m_valid = m_texture != 0 && m_program != 0 && m_vao != 0;
}

bool CText::initFreeType () {
    if (FT_Init_FreeType (&m_ftLibrary) == 0) {
	return true;
    }
    sLog.error ("CText: FT_Init_FreeType failed for object ", m_text.name);
    return false;
}

bool CText::loadEmbeddedFont () {
    // Wallpapers packed in .pkg don't expose physical paths, so we read the font
    // into memory and use FT_New_Memory_Face. m_fontData must outlive the face.
    // `systemfont_*` references signal "use a system font"; let the fallback handle them.
    if (m_text.font.empty () || m_text.font.rfind ("systemfont_", 0) == 0) {
	return false;
    }

    try {
	m_fontData = readFont (getAssetLocator (), m_text.font);

	if (FT_New_Memory_Face (
		m_ftLibrary, m_fontData->data (), static_cast<FT_Long> (m_fontData->size ()), 0, &m_ftFace
	    )
	    == 0) {
	    return true;
	}

	sLog.error ("CText: FT_New_Memory_Face failed for '", m_text.font, "', falling back to system font");
    } catch (const std::exception& e) {
	sLog.error ("CText: cannot read font '", m_text.font, "': ", e.what (), ", falling back to system font");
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
    return true;
}

void CText::initScriptLayer () {
    const auto& script = m_text.text->value->getScriptSource ();

    if (!script.has_value ()) {
	return;
    }

    m_layerHandle = this->getScene ().getScriptEngine ().createLayerScript (
	*script, m_text.text->value->getProperties (), m_text.text->value->getString ()
    );

    if (m_layerHandle == Scripting::kInvalidLayerHandle) {
	sLog.error ("CText: createLayerScript failed for '", m_text.name, "'");
    }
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

void CText::rebuildTextureFrom (const std::string& text) {
    // Lays the text out in rows, then rasterizes every glyph into a single grayscale bitmap.
    //
    // Safe to call repeatedly: GL handles (texture, VAO, VBO) are reused when
    // already allocated, so dynamic/scripted text can regenerate the glyph
    // bitmap every time the rendered string changes without leaking.
    FT_GlyphSlot slot = m_ftFace->glyph;
    const auto load = [&] (const char32_t code, const FT_Int32 flags) {
	return FT_Load_Char (m_ftFace, code == U'\t' ? U' ' : code, flags) == 0;
    };
    const auto measure = [&] (const char32_t code) -> GlyphExtent {
	if (!load (code, FT_LOAD_DEFAULT)) {
	    return { 0.0f, 0.0f };
	}
	const auto& metrics = slot->metrics;
	return { static_cast<float> (slot->advance.x >> 6),
		 static_cast<float> ((metrics.horiBearingX + metrics.width) >> 6) };
    };

    const std::u32string ellipsis = FT_Get_Char_Index (m_ftFace, U'\u2026') != 0 ? U"\u2026" : U"...";
    const auto rows = layoutTextRows (
	decodeUtf8 (text),
	{ .maxWidth = m_text.limitwidth ? m_text.maxwidth : 0.0f,
	  .maxRows = m_text.limitrows ? static_cast<size_t> (std::max (m_text.maxrows, 0)) : 0,
	  .ellipsis = m_text.limituseellipsis ? ellipsis : U"" },
	measure
    );

    const int ascender = static_cast<int> (m_ftFace->size->metrics.ascender >> 6);
    const int descender = static_cast<int> (m_ftFace->size->metrics.descender >> 6);
    const int lineSpacing = static_cast<int> (m_ftFace->size->metrics.height >> 6);

    // Ink bounds relative to the first row's pen start, y up. Accents and swashes reach past the font's own box
    int left = 0, right = 0, top = ascender;
    int bottom = ascender - static_cast<int> (rows.size ()) * lineSpacing;
    std::vector<int> rowWidths;
    for (size_t row = 0; row < rows.size (); row++) {
	const int baseline = -static_cast<int> (row) * lineSpacing;
	int pen = 0, rowLeft = 0, rowRight = 0;
	for (const char32_t code : rows[row]) {
	    if (!load (code, FT_LOAD_RENDER)) {
		continue;
	    }
	    rowLeft = std::min (rowLeft, pen + slot->bitmap_left);
	    rowRight = std::max (rowRight, pen + slot->bitmap_left + static_cast<int> (slot->bitmap.width));
	    top = std::max (top, baseline + slot->bitmap_top);
	    bottom = std::min (bottom, baseline + slot->bitmap_top - static_cast<int> (slot->bitmap.rows));
	    pen += static_cast<int> (slot->advance.x >> 6);
	}
	rowWidths.push_back (rowRight - rowLeft);
	left = std::min (left, rowLeft);
	right = std::max (right, rowRight);
    }
    const int widest = *std::ranges::max_element (rowWidths);

    // Padding only grows the background, it never moves the text
    const glm::ivec2 padding
	= m_text.opaquebackground ? glm::ivec2 (glm::clamp (m_text.padding, 0.0f, 512.0f)) : glm::ivec2 (0);
    GLint maxTextureSize = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    const int width = std::clamp (right - left + padding.x * 2, 1, maxTextureSize);
    const int height = std::clamp (top - bottom + padding.y * 2, 1, maxTextureSize);
    std::vector<uint8_t> pixels (static_cast<size_t> (width) * height, 0);

    for (size_t row = 0; row < rows.size (); row++) {
	const int slack = widest - rowWidths[row];
	const int indent = m_text.alignment == "right" ? slack : m_text.alignment == "left" ? 0 : slack / 2;
	const int baseline = padding.y + top + static_cast<int> (row) * lineSpacing;
	int pen = padding.x - left + indent;
	for (const char32_t code : rows[row]) {
	    if (!load (code, FT_LOAD_RENDER)) {
		continue;
	    }
	    const auto& bmp = slot->bitmap;
	    for (int y = 0; y < static_cast<int> (bmp.rows); ++y) {
		for (int x = 0; x < static_cast<int> (bmp.width); ++x) {
		    const int dstX = pen + slot->bitmap_left + x;
		    const int dstY = baseline - slot->bitmap_top + y;
		    if (dstX < 0 || dstX >= width || dstY < 0 || dstY >= height) {
			continue;
		    }
		    // Slanted glyphs overlap their neighbour's box
		    auto& pixel = pixels[static_cast<size_t> (dstY) * width + dstX];
		    pixel = std::max (pixel, bmp.buffer[y * bmp.pitch + x]);
		}
	    }
	    pen += static_cast<int> (slot->advance.x >> 6);
	}
    }

    const bool firstUpload = (m_texture == 0);
    if (firstUpload) {
	glGenTextures (1, &m_texture);
    }
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RED, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    // Scenes scale text down a lot, which shimmers without mipmaps
    glGenerateMipmap (GL_TEXTURE_2D);
    if (firstUpload) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    m_quadSize = { static_cast<float> (width), static_cast<float> (height) };
    m_lastRenderedText = text;

    const glm::vec2 aligned = computeTextAlignmentOffset (
	m_text.alignment, m_text.verticalalign, { left, bottom, right, top }, static_cast<float> (ascender),
	static_cast<float> (descender), static_cast<float> (lineSpacing), rows.size ()
    );
    m_alignOffset = { aligned.x, -aligned.y };

    uploadQuadVertices ();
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
    m_uTexture = glGetUniformLocation (m_program, "uTexture");
    m_uBackground = glGetUniformLocation (m_program, "uBackground");
}

void CText::uploadQuadVertices () {
    // Quad centered at the origin, sized in pixels. Scene-space placement is
    // done via the model matrix using the object's origin/scale. VBO contents
    // are re-uploaded whenever the glyph bitmap is rebuilt so the quad always
    // matches the current texture dimensions.
    const float hx = m_quadSize.x * 0.5f;
    const float hy = m_quadSize.y * 0.5f;
    const float ox = m_alignOffset.x;
    const float oy = m_alignOffset.y;
    // With vflip=true (Wayland/GLFW), GL y- = screen top. So the quad bottom (y=-hy,
    // lower GL y) appears at screen top. UV.v=0 here = FT glyph top -> shows at screen top
    const float verts[] = {
	// pos        // uv
	-hx + ox, -hy + oy, 0.0f, 0.0f, hx + ox, -hy + oy, 1.0f, 0.0f, hx + ox,  hy + oy, 1.0f, 1.0f,
	-hx + ox, -hy + oy, 0.0f, 0.0f, hx + ox, hy + oy,  1.0f, 1.0f, -hx + ox, hy + oy, 0.0f, 1.0f,
    };

    const bool firstUpload = (m_vao == 0);
    if (firstUpload) {
	glGenVertexArrays (1, &m_vao);
	glGenBuffers (1, &m_vbo);
    }
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (GL_ARRAY_BUFFER, sizeof (verts), verts, GL_DYNAMIC_DRAW);
    if (firstUpload) {
	glEnableVertexAttribArray (0);
	glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (0));
	glEnableVertexAttribArray (1);
	glVertexAttribPointer (
	    1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (2 * sizeof (float))
	);
    }
    glBindVertexArray (0);
}

void CText::render () {
    if (!m_valid) {
	return;
    }
    if (!m_text.visible->value->getBool ()) {
	return;
    }

#if !NDEBUG
    std::string str = "Text " + this->getObject ().name + " (" + std::to_string (this->getObject ().id) + ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */
    std::string renderedText = m_lastRenderedText;
    if (m_layerHandle != Scripting::kInvalidLayerHandle) {
	auto& se = this->getScene ().getScriptEngine ();
	se.tickLayer (
	    m_layerHandle, static_cast<double> (getScene ().getTime ()),
	    static_cast<double> (getScene ().getDeltaTime ()), static_cast<double> (getScene ().getFps ())
	);
	const std::string current = se.layerText (m_layerHandle);
	renderedText = current.empty () ? std::string (" ") : current;
    }

    if (applyPointSize () || renderedText != m_lastRenderedText) {
	rebuildTextureFrom (renderedText);
    }

    const glm::vec4 color = m_text.color->value->getVec4 ();
    const float alpha = m_text.alpha->value->getFloat ();
    glm::vec3 scale = m_text.scale->value->getVec3 ();

    glm::vec3 origin = m_text.origin->value->getVec3 ();
    {
	std::optional<int> parentId = m_text.parent;
	for (int depth = 0; parentId.has_value () && depth < 8; depth++) {
	    const auto parent = std::ranges::find_if (this->getScene ().getScene ().objects, [&] (const auto& o) {
		return o->id == *parentId;
	    });
	    if (parent == this->getScene ().getScene ().objects.end ()) {
		break;
	    }
	    const glm::vec3 pOrigin = (*parent)->origin->value->getVec3 ();
	    const glm::vec3 pScale = (*parent)->groupScale->value->getVec3 ();
	    scale *= pScale;
	    const float pAngle = (*parent)->groupAngles->value->getVec3 ().z;
	    const float c = std::cos (pAngle), sn = std::sin (pAngle);
	    const glm::vec2 scaled = { origin.x * pScale.x, origin.y * pScale.y };
	    origin = { pOrigin.x + scaled.x * c - scaled.y * sn, pOrigin.y + scaled.x * sn + scaled.y * c,
		       pOrigin.z + origin.z };
	    parentId = (*parent)->parent;
	}
    }

    static const bool s_textDump = getenv ("LWE_LIGHTDUMP") != nullptr;
    static int s_textDumpCount = 0;
    if (s_textDump && s_textDumpCount < 8) {
	s_textDumpCount++;
	sLog.out (
	    "LWE-TEXTDUMP id=", this->getId (), " resolvedOrigin=(", origin.x, ",", origin.y, ",", origin.z,
	    ") parent=", m_text.parent.has_value () ? *m_text.parent : -1, " quadW=", m_quadSize.x,
	    " maxwidth=", m_text.maxwidth, " limitwidth=", m_text.limitwidth, " text='", m_lastRenderedText, "'"
	);
    }

    // The canvas, not the camera's view: zoom narrows the view, and the origin is in canvas pixels
    const float scene_w = static_cast<float> (getScene ().getWidth ());
    const float scene_h = static_cast<float> (getScene ().getHeight ());
    {
	const auto uvs = getScene ().getState ().getTextureUVs ();
	const auto [vtop, vbottom] = std::minmax (uvs.vstart, uvs.vend);
	const glm::vec4 cropped = glm::max (
	    glm::vec4 { uvs.ustart * scene_w, vtop * scene_h, (1.0f - uvs.uend) * scene_w, (1.0f - vbottom) * scene_h },
	    0.0f
	);
	origin += glm::vec3 (screenAnchorOffset (m_text.anchor, cropped), 0.0f);
    }
    const glm::vec3 gl_origin = {
	origin.x - scene_w * 0.5f,
	scene_h * 0.5f - origin.y,
	origin.z,
    };

    glm::mat4 model = glm::translate (glm::mat4 (1.0f), gl_origin);
    model = glm::scale (model, scale);

    const auto& cam = getScene ().getCamera ();
    const glm::mat4 view = cam.isOrthogonal () ? cam.getLookAt () : glm::mat4 (1.0f);
    const glm::mat4 mvp = cam.getScreenProjection () * view * model;

    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    const auto& sceneFBO = *this->getScene ().getFBO ();
    glBindFramebuffer (GL_FRAMEBUFFER, sceneFBO.getFramebuffer ());
    glViewport (
	0, 0, static_cast<GLsizei> (sceneFBO.getRealWidth ()), static_cast<GLsizei> (sceneFBO.getRealHeight ())
    );
    glColorMask (true, true, true, false);

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glUseProgram (m_program);
    glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (mvp));

    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glUniform1i (m_uTexture, 0);

    glBindVertexArray (m_vao);
    if (m_text.opaquebackground) {
	const glm::vec3 background = m_text.backgroundcolor->value->getVec3 ();
	glUniform4f (m_uColor, background.r, background.g, background.b, alpha);
	glUniform1i (m_uBackground, GL_TRUE);
	glDrawArrays (GL_TRIANGLES, 0, 6);
    }
    glUniform4f (m_uColor, color.r, color.g, color.b, color.a * alpha);
    glUniform1i (m_uBackground, GL_FALSE);
    glDrawArrays (GL_TRIANGLES, 0, 6);
    glBindVertexArray (0);
#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}
