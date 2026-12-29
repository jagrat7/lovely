#pragma once

#include "PathCurve.h"

#include <GL/glew.h>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <vector>

namespace WallpaperEngine::Render::Objects {

/** A corner of the ribbon a layer is drawn on, in the path's space */
struct PathStripVertex {
    glm::vec3 position = {};
    /** v goes from 0 at the left of the path's heading, which is up on a path to the right, to 1 */
    glm::vec2 uv = {};
    /** Along the path. What lies before its start is negative and isn't drawn. */
    float distance = 0.0f;
};

/** How a layer lies along a path. Lengths are in pixels. */
struct PathStripLayout {
    enum class Mode { FixedLength, Stretch, Reveal };
    Mode mode = Mode::FixedLength;
    float progress = 0.0f;
    float width = 0.0f;
    float length = 0.0f;
    bool stayAtStart = true;
    bool stayAtEnd = true;
};

/** The ribbon as a triangle strip, two corners at a time (wallpaper64.exe 2.9.74, FUN_1402412f0) */
[[nodiscard]] std::vector<PathStripVertex> pathStrip (const PathCurve& curve, const PathStripLayout& layout);

/** How far a revealed layer shows, and over what length its end fades (FUN_140249990) */
[[nodiscard]] glm::vec2 pathReveal (float progress, float feather, float total);

/** Draws a texture along a ribbon into the bound framebuffer, with the blending that is set. */
class PathStrip {
public:
    PathStrip ();
    ~PathStrip ();
    PathStrip (const PathStrip&) = delete;
    PathStrip& operator= (const PathStrip&) = delete;

    /** @param reveal From pathReveal, or nothing hidden when negative */
    void draw (
	const std::vector<PathStripVertex>& vertices, const glm::mat4& matrix, GLuint texture, const glm::vec2& reveal
    );

private:
    GLuint m_program = GL_NONE;
    GLuint m_vao = GL_NONE;
    GLuint m_vbo = GL_NONE;
    GLint m_uMatrix = -1;
    GLint m_uReveal = -1;
};

} // namespace WallpaperEngine::Render::Objects
