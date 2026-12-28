#include "TransitionPass.h"

#include <glm/trigonometric.hpp>
#include <string>

#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render;

namespace {
constexpr const char* VERTEX = R"glsl(#version 330
void main () {
    gl_Position = vec4 (gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
)glsl";

constexpr const char* FRAGMENT = R"glsl(#version 330
precision highp float;
uniform sampler2D u_From;
uniform vec4 u_Viewport;
uniform bool u_VFlip;
uniform int u_Type;
uniform float u_Progress;
uniform vec2 u_Direction;
uniform vec2 u_Position;
out vec4 out_FragColor;

// Transition::Type, whose first is fade
const int WIPE = 1;
const int WAVE = 2;
const int GROW = 3;
// both sizes of a wave, in pixels, as awww has them
const float WAVES = 20.0;
// how much of the way the edge between the pictures takes up
const float EDGE = 0.04;

void main () {
    vec2 size = u_Viewport.zw;
    vec2 pixel = gl_FragCoord.xy - u_Viewport.xy;
    vec3 from = texture (u_From, pixel / size).rgb;

    if (u_VFlip) {
	pixel.y = size.y - pixel.y;
    }

    float covered = u_Progress;

    if (u_Type == GROW) {
	float reach = length (max (u_Position, 1.0 - u_Position) * size);
	covered = (u_Progress * (1.0 + EDGE) - distance (pixel, u_Position * size) / reach) / EDGE;
    } else if (u_Type == WIPE || u_Type == WAVE) {
	vec2 center = pixel - size / 2.0;
	float reach = dot (abs (u_Direction), size);
	float travelled = reach / 2.0 - dot (center, u_Direction);

	if (u_Type == WAVE) {
	    float along = dot (center, vec2 (-u_Direction.y, u_Direction.x));
	    travelled += WAVES - sin (along / WAVES) * WAVES;
	    reach += 2.0 * WAVES;
	}

	covered = (u_Progress * (1.0 + EDGE) - travelled / reach) / EDGE;
    }

    out_FragColor = vec4 (from, 1.0 - clamp (covered, 0.0, 1.0));
}
)glsl";

GLuint compile (const GLenum type, const char* source) {
    const GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);
    return shader;
}
} // namespace

TransitionPass::TransitionPass (const Application::Transition& transition) : m_transition (transition) {
    const GLuint vertex = compile (GL_VERTEX_SHADER, VERTEX);
    const GLuint fragment = compile (GL_FRAGMENT_SHADER, FRAGMENT);
    const GLuint program = glCreateProgram ();
    glAttachShader (program, vertex);
    glAttachShader (program, fragment);
    glLinkProgram (program);
    glDeleteShader (vertex);
    glDeleteShader (fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv (program, GL_LINK_STATUS, &linked);

    if (linked != GL_TRUE) {
	std::string message (1024, '\0');
	glGetProgramInfoLog (program, static_cast<GLsizei> (message.size ()), nullptr, message.data ());
	glDeleteProgram (program);
	sLog.exception ("Cannot link the transition shader: ", message.c_str ());
    }

    this->m_program = program;
    glGenVertexArrays (1, &this->m_vao);
}

TransitionPass::~TransitionPass () {
    glDeleteVertexArrays (1, &this->m_vao);
    glDeleteProgram (this->m_program);
}

void TransitionPass::draw (
    const GLuint from, const glm::ivec4& viewport, const bool vflip, const GLuint framebuffer, const float progress
) const {
    const auto uniform = [this] (const char* name) -> GLint { return glGetUniformLocation (this->m_program, name); };
    const float angle = glm::radians (this->m_transition.angle);

    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
    glViewport (viewport.x, viewport.y, viewport.z, viewport.w);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDisable (GL_SCISSOR_TEST);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable (GL_BLEND);
    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);

    glUseProgram (this->m_program);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, from);
    glUniform1i (uniform ("u_From"), 0);
    glUniform4f (
	uniform ("u_Viewport"), static_cast<float> (viewport.x), static_cast<float> (viewport.y),
	static_cast<float> (viewport.z), static_cast<float> (viewport.w)
    );
    glUniform1i (uniform ("u_VFlip"), vflip ? 1 : 0);
    glUniform1i (uniform ("u_Type"), static_cast<int> (this->m_transition.type));
    glUniform1f (uniform ("u_Progress"), progress);
    glUniform2f (uniform ("u_Direction"), glm::cos (angle), -glm::sin (angle));
    glUniform2f (uniform ("u_Position"), this->m_transition.position.x, this->m_transition.position.y);

    glBindVertexArray (this->m_vao);
    glDrawArrays (GL_TRIANGLES, 0, 3);
    glDisable (GL_BLEND);
}
