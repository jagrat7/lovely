#pragma once

#include "PuppetModel.h"
#include "WallpaperEngine/Render/CFBO.h"

#include <functional>
#include <memory>

namespace WallpaperEngine::Render::Objects {

/**
 * Makes parts of a puppet's picture see-through before its mesh is drawn with it: parts that fade,
 * and parts a clipping mask only shows over others. It works on the picture itself, where each part
 * has a place of its own, so effects and blend modes after it need to know nothing about parts.
 */
class PuppetCanvas {
public:
    using FindTexture = std::function<std::shared_ptr<const TextureProvider> (const std::string&)>;

    PuppetCanvas (const PuppetModel& model, const FindTexture& findTexture);
    ~PuppetCanvas ();
    PuppetCanvas (const PuppetCanvas&) = delete;
    PuppetCanvas& operator= (const PuppetCanvas&) = delete;

    /**
     * Fades the picture in `target`. `places` is where the mesh's vertices are in the puppet, and
     * `alphas` how opaque each one is.
     */
    void apply (const CFBO& target, const std::vector<glm::vec3>& places, const std::vector<float>& alphas);

    /** Draws the bound indices part by part, from back to front, with the program in use. */
    static void drawParts (const PuppetModel& model, const PuppetModel::Surface& surface);

private:
    void drawMask (const CFBO& picture, size_t mask, glm::vec2 low, glm::vec2 high);

    const PuppetModel& m_model;
    std::vector<std::shared_ptr<const TextureProvider>> m_paint;
    /** The masks, each after those that clip what it is made of. */
    std::vector<size_t> m_order;
    std::unique_ptr<CFBO> m_mask;
    GLuint m_program = GL_NONE;
    GLuint m_vao = GL_NONE, m_vertices = GL_NONE, m_indices = GL_NONE;
    GLint m_box = -1, m_mode = -1, m_invert = -1;
};

} // namespace WallpaperEngine::Render::Objects
