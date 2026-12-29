#pragma once

#include <memory>
#include <vector>

#include <GL/glew.h>
#include <glm/glm.hpp>

namespace WallpaperEngine::Render {
class CFBO;
class TextureProvider;
namespace Wallpapers {
    class CScene;
}

/** How much work a 3D scene's lighting may take: `--lighting-quality`. */
struct LightingQuality {
    /** Shadows that blur with the distance to what casts them (PCSS) */
    bool softShadows = true;
    /** Darker corners and gaps (SSAO): directions looked in per pixel, or none */
    int ambientSlices = 3;
    /** Steps along each ray through lit air, or none */
    int volumetricSteps = 24;

    /** "low", "medium", "high" or "ultra"; anything else is medium. */
    static LightingQuality named (const std::string& name);
};

/**
 * What a 3D scene's lights need beyond the materials: the depth of its models, how much of the ambient light
 * reaches each point (read by the materials' own SCENESSAO code), and the light seen in the air.
 */
class SceneLighting {
public:
    /** A light that shows in the air, in world space. */
    struct Beam {
	enum class Shape { Point, Spot, Directional };
	Shape shape = Shape::Point;
	glm::vec3 position {};
	/** The way it shines */
	glm::vec3 axis {};
	glm::vec3 color {};
	/** Its reach, or for sunlight how far off it is still seen */
	float reach = 1.0f;
	float falloff = 1.0f;
	float thickness = 1.0f;
	float cosInner = 1.0f;
	float cosOuter = 0.0f;
	/** Index of its first shadow in the atlas: a feature, or for a point light its slot. -1 without */
	int shadow = -1;
    };

    SceneLighting (Wallpapers::CScene& scene, LightingQuality quality);
    ~SceneLighting ();

    /** Before the layers: draws the models' depth, and works out the ambient light from it. */
    void prepare (const std::vector<Beam>& beams);
    /** After the layers, before bloom: adds the light in the air. */
    void addBeams (const std::vector<Beam>& beams);

    /** Has the models' depth drawn from now on, for what fades near them */
    void needDepth () { m_needsDepth = true; }
    /** Has corners shaded from now on, for the materials that read it */
    void needAmbient () { m_needsAmbient = true; }
    [[nodiscard]] GLuint getDepthTexture () const { return m_depth.texture; }
    [[nodiscard]] GLuint getDepthFramebuffer () const { return m_depth.framebuffer; }
    [[nodiscard]] glm::ivec2 getDepthSize () const { return m_depth.size; }
    /** For LinearizeSceneDepth in assets/shaders/common_depth.h */
    [[nodiscard]] const glm::vec4& getDepthParams () const { return m_depthParams; }

    [[nodiscard]] const LightingQuality& getQuality () const { return m_quality; }
    /** Visibility in red and the square root of the view depth in green; none when it is off */
    [[nodiscard]] GLuint getAmbientTexture () const { return m_ambient[0].texture; }
    /** Its size, and how many depth pixels lie between two of its own */
    [[nodiscard]] const glm::vec4& getAmbientTexel () const { return m_ambientTexel; }

private:
    struct Target {
	GLuint framebuffer = GL_NONE;
	GLuint texture = GL_NONE;
	glm::ivec2 size {};
    };

    void resize (bool ambient, bool air);
    void drawAmbient ();
    static void createTarget (Target& target, glm::ivec2 size, GLint internal, GLenum format, GLenum type, bool depth);
    static void removeTarget (Target& target);
    void drawFullscreen () const;

    Wallpapers::CScene& m_scene;
    LightingQuality m_quality;
    Target m_depth;
    /** The result, and what its blur goes through */
    Target m_ambient[2];
    Target m_air;
    glm::vec4 m_ambientTexel {};
    glm::vec4 m_depthParams {};
    bool m_needsDepth = false;
    bool m_needsAmbient = false;
    GLuint m_vao = GL_NONE;
    GLuint m_ambientProgram = GL_NONE;
    GLuint m_blurProgram = GL_NONE;
    GLuint m_airProgram = GL_NONE;
    GLuint m_combineProgram = GL_NONE;
    GLuint m_rawDepth = GL_NONE;
};
} // namespace WallpaperEngine::Render
