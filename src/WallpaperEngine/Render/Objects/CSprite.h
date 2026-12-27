#pragma once

#include "CRenderable.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Objects {
/** A sprite layer: a picture in a 3D scene that turns towards the viewer. */
class CSprite final : public CRenderable, public Scripting::ScriptableObject {
public:
    CSprite (Wallpapers::CScene& scene, const SpriteObject& sprite);
    ~CSprite () override;

    void setup () override;
    void render () override;

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] glm::vec4 getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

private:
    /** The picture's own square, a unit wide, in the world: turned, and `scale` times its size */
    [[nodiscard]] glm::mat4 placeQuad (float scale) const;
    /** How much of it no model covers, as of the last frame */
    void testOcclusion ();

    const SpriteObject& m_sprite;
    std::shared_ptr<FBOProvider> m_fboProvider;
    ImageEffectPassOverride m_override;
    std::unique_ptr<Effects::CPass> m_pass;
    GLuint m_vao = GL_NONE;
    GLuint m_vbo = GL_NONE;
    GLint m_previousVao = 0;
    GLuint m_testProgram = GL_NONE;
    /** Pixels that show, and all of them */
    GLuint m_queries[2] = {};
    bool m_asked = false;
    float m_shown = 1.0f;

    glm::mat4 m_quad { 1.0f };
    glm::mat4 m_viewProjection { 1.0f };
    glm::mat4 m_mvp { 1.0f };
    glm::vec3 m_eye {};
    glm::vec4 m_color4 { 1.0f };
    glm::vec4 m_lighting {};
};
} // namespace WallpaperEngine::Render::Objects
