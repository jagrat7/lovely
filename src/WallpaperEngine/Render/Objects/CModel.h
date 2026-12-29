#pragma once

#include "PuppetModel.h"
#include "WallpaperEngine/Render/MotionPlayer.h"
#include "CRenderable.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

namespace WallpaperEngine::Render::Objects {
class CModel final : public CRenderable, public Scripting::ScriptableObject {
    friend CObject;

public:
    CModel (Wallpapers::CScene& scene, const ModelObject& model);
    ~CModel () override;

    void setup () override;
    void render () override;
    /** The blend or state machine an animation layer plays, by its place or its name; null for a clip */
    [[nodiscard]] MotionPlayer* getMotion (size_t layer) const;
    [[nodiscard]] size_t getAnimationLayerCount () const { return m_players.size (); }
    [[nodiscard]] std::optional<size_t> findAnimationLayer (const std::string& name) const;

    void renderShadow (const glm::mat4& lightViewProjection);
    /** Its depth seen through any view, without what light goes through */
    void renderDepth (const glm::mat4& viewProjection);

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] glm::vec4 getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

private:
    struct Submesh {
	size_t meshIndex = 0;
	GLuint vao = GL_NONE;
	GLuint vbo = GL_NONE;
	GLuint ebo = GL_NONE;
	GLint prevVAO = 0;
	GLsizei indexCount = 0;
	GLsizei stride = 48;
	GLuint uvOffset = 40;
	const Material* material = nullptr;
	Effects::CPass* pass = nullptr;
	std::unique_ptr<ImageEffectPassOverride> passOverride;
	std::shared_ptr<FBOProvider> fboProvider;
    };

    /** Uploads decoded meshes (48-byte vertices: pos3+normal3+tangent4+uv2, u16 indices) */
    bool loadMesh ();
    void setupPass (Submesh& submesh);
    void updateMatrices ();
    void updatePose ();
    /** The clips that show now, with the root bone's way taken out of them */
    std::vector<PuppetModel::ActiveLayer> playLayers (float seconds);
    /** Where a clip jumps back to its beginning, when what played last is further on than what plays now */
    enum class Wrap { Never, AtEnd, AtStart };
    void moveRoot (const PuppetModel::Clip& clip, float from, float to, float weight, Wrap wrap);
    std::optional<float> m_poseTime;
    /** One per animation layer; null where it plays a clip */
    std::vector<std::unique_ptr<MotionPlayer>> m_players;
    /** What the preview or a user property last set on each, so scripts' own values stay */
    std::vector<int> m_lastTargets;
    std::vector<std::map<std::string, float>> m_lastParameters;
    /** How far the root bone took the model, in its own units and radians */
    glm::vec3 m_rootOffset {};
    float m_rootYaw = 0.0f;
    DynamicValue m_rootDelta { glm::vec3 (0.0f) };
    DynamicValue m_rootDeltaYaw { 0.0f };
    PuppetModel::Simulation m_simulation;

    const ModelObject& m_model;

    std::vector<Submesh> m_submeshes;

    glm::mat4 m_modelMatrix = glm::mat4 (1.0f);
    GLuint m_shadowProgram = GL_NONE;
    GLuint m_shadowVao = GL_NONE;
    bool m_shadowFailed = false;
    GLint m_shadowLightViewProjection = -1;
    GLint m_shadowModel = -1;
    glm::mat4 m_viewProjectionMatrix = glm::mat4 (1.0f);
    glm::mat4 m_mvpMatrix = glm::mat4 (1.0f);
    glm::mat4 m_mvpMatrixInverse = glm::mat4 (1.0f);
    glm::mat3 m_normalMatrix = glm::mat3 (1.0f);
    glm::vec3 m_eyePosition = glm::vec3 (0.0f);

    float m_brightness = 1.0f;
    bool m_initialized = false;
};
} // namespace WallpaperEngine::Render::Objects
