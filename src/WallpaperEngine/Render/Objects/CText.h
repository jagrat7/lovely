#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

// Forward-declare FreeType types to avoid leaking the header into users.
struct FT_LibraryRec_;
struct FT_FaceRec_;
typedef struct FT_LibraryRec_* FT_Library;
typedef struct FT_FaceRec_* FT_Face;

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render {
class CFBO;
}

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

class CImage;
class Kerning;

/**
 * Draws a text object with its own small GLSL shader: its rows rasterized by FreeType into one texture
 * on a quad, or a quad per glyph from distance fields when it has an outline, blur or shadow. A text with
 * effects or a blend mode is drawn into a layer of its own, and an image draws that layer into the scene.
 */
class CText final : virtual public CObject, public Scripting::ScriptableObject {
public:
    CText (Wallpapers::CScene& scene, const Text& text);
    ~CText () override;

    void setup () override;
    void render () override;

    [[nodiscard]] std::optional<glm::vec3> cursorLocalPosition (const glm::vec3& position) const override;
    [[nodiscard]] glm::vec2 getLayerSize () const override { return m_quadSize; }
    void effectsChanged () override;

    /**
     * Reads a font the wallpaper ships. Text objects that name the same font share one copy of
     * its bytes for as long as any of them holds it, instead of each reading the whole file
     */
    static std::shared_ptr<const std::vector<uint8_t>>
    readFont (const Assets::AssetLocator& locator, const std::string& path);

private:
    /** A glyph and where its pen starts, in pixels right and down from the corner of the text's box */
    struct PlacedGlyph {
	char32_t code;
	glm::vec2 pen;
	float advance;
	/** Counts the words of the text, for the ones that go along a path in one piece */
	size_t word;
    };
    /** Where a glyph's distance field sits in the atlas, and its corner relative to the pen, in atlas pixels */
    struct GlyphField {
	glm::vec4 cell = {};
	glm::vec2 bearing = {};
    };
    struct Vertex {
	glm::vec2 position;
	glm::vec2 uv;
	glm::vec4 cell;
    };

    // Rebuilds the glyph texture (and matching quad VBO) from the given string.
    // Reuses existing GL handles if already allocated, so this is safe to call
    // every time the rendered text changes.
    void rebuildTextureFrom (const std::string& text);
    void buildShader ();
    // Fills the texture a plain text draws as one quad
    void rasterize (const std::vector<PlacedGlyph>& glyphs, const glm::ivec2& size);
    // Whether the text draws from distance fields, which the font effects need
    [[nodiscard]] bool wantsFields () const;
    // Adds the glyphs' distance fields to the atlas; they fit every point size, so they are kept
    void loadFields (const std::vector<PlacedGlyph>& glyphs);
    std::vector<Vertex> fieldVertices (const std::vector<PlacedGlyph>& glyphs);
    [[nodiscard]] glm::vec3 backgroundColor () const;
    // Whether every character or word finds its own place on the path the text bends along
    [[nodiscard]] bool goesAlongPath () const;
    // Whether the text is drawn into a layer: for its effects, its blend mode, or to bend as a whole
    [[nodiscard]] bool wantsLayer () const;
    // The glyphs' quads moved from their rows to the path, in the path's space
    [[nodiscard]] std::vector<Vertex> verticesAlongPath () const;
    // Uploads the text's box, then the quads that draw from distance fields
    void uploadVertices (const std::vector<Vertex>& fields);
    // Draws the background and the glyphs into the bound framebuffer
    void draw (const glm::mat4& mvp) const;
    // Makes the layer, or another once the text no longer fits it well
    void fitLayer ();
    // Draws the text into its layer, and the layer with its effects where the text would be
    void drawLayer (const glm::mat4& mvp, const ResolvedTransform& transform);

    // setup() helpers (kept small to keep the setup flow linear).
    bool initFreeType ();
    bool loadEmbeddedFont ();
    bool loadSystemFont ();
    // Sets the font to the layer's point size; true when that changed it
    bool applyPointSize ();
    // Reads the font again after a script picked another; false when there is none to use
    bool reloadFont ();

    const Text& m_text;
    std::string m_lastRenderedText;
    float m_pointSize = 0.0f;

    FT_Library m_ftLibrary = nullptr;
    FT_Face m_ftFace = nullptr;
    std::unique_ptr<Kerning> m_kerning;
    std::shared_ptr<const std::vector<uint8_t>> m_fontData;

    GLuint m_texture = 0;
    GLuint m_program = 0;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;

    GLint m_uMVP = -1;
    GLint m_uColor = -1;
    GLint m_uScreenMVP = -1;
    GLint m_uMode = -1;
    GLint m_uEffects = -1;
    GLint m_uSizes = -1;
    GLint m_uOutlineColor = -1;
    GLint m_uShadow = -1;
    GLint m_uShadowOffset = -1;

    bool m_usesLayer = false;
    std::shared_ptr<const CFBO> m_layerFBO;
    std::unique_ptr<CImage> m_layer;

    bool m_usesFields = false;
    std::map<char32_t, GlyphField> m_fields;
    std::vector<uint8_t> m_fieldPixels;
    glm::ivec2 m_fieldShelf = { 0, 0 };
    int m_fieldShelfHeight = 0;
    GLuint m_fieldTexture = 0;
    GLsizei m_fieldVertexCount = 0;
    bool m_alongPath = false;
    std::vector<PlacedGlyph> m_glyphs;
    std::vector<Vertex> m_fieldVertices;

    glm::vec2 m_quadSize = { 0.0f, 0.0f };
    glm::vec2 m_alignOffset = { 0.0f, 0.0f };

    bool m_valid = false;
    /** A setting that decides where glyphs go has changed since the last layout */
    bool m_moved = false;
    bool m_fontChanged = false;
    std::vector<std::function<void ()>> m_listeners;
};
} // namespace WallpaperEngine::Render::Objects
