#pragma once

#include <GL/glew.h>
#include <glm/vec4.hpp>

#include "WallpaperEngine/Application/Transition.h"

namespace WallpaperEngine::Render {
/** Draws what is left of the old picture over the new wallpaper. */
class TransitionPass {
public:
    explicit TransitionPass (const Application::Transition& transition);
    ~TransitionPass ();
    TransitionPass (const TransitionPass&) = delete;
    TransitionPass& operator= (const TransitionPass&) = delete;

    /** `from` is the old picture, drawn with the same vflip as the framebuffer */
    void draw (GLuint from, const glm::ivec4& viewport, bool vflip, GLuint framebuffer, float progress) const;

private:
    Application::Transition m_transition;
    GLuint m_program = GL_NONE;
    GLuint m_vao = GL_NONE;
};
} // namespace WallpaperEngine::Render
