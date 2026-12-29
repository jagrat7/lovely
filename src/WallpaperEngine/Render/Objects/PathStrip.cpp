#include "PathStrip.h"

#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cstddef>

#include <glm/gtc/type_ptr.hpp>

using namespace WallpaperEngine::Render::Objects;

namespace {
const char* kVertexShader = R"glsl(
#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aUV;
layout(location = 2) in float aDistance;
uniform mat4 uMatrix;
out vec2 vUV;
out float vDistance;
void main() {
    vUV = aUV;
    vDistance = aDistance;
    gl_Position = uMatrix * vec4(aPosition, 1.0);
}
)glsl";

// The reveal follows genericimage4.frag, which Wallpaper Engine draws bent layers with
const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
in float vDistance;
uniform sampler2D uTexture;
uniform vec2 uReveal;
out vec4 FragColor;
void main() {
    if (vDistance < 0.0) discard;
    FragColor = texture(uTexture, vUV);
    if (uReveal.x >= 0.0) {
        float remaining = uReveal.x - vDistance;
        if (remaining < 0.0) discard;
        if (uReveal.y > 0.0) FragColor.a *= smoothstep(0.0, uReveal.y, remaining);
    }
}
)glsl";

GLuint compile (const GLenum type, const char* source) {
    const GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);
    GLint status = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("PathStrip shader compile failed: ", log);
    }
    return shader;
}
} // namespace

std::vector<PathStripVertex>
WallpaperEngine::Render::Objects::pathStrip (const PathCurve& curve, const PathStripLayout& layout) {
    const float total = curve.getLength ();
    const bool fixed = layout.mode == PathStripLayout::Mode::FixedLength;
    // Only a layer that keeps its length goes on around the point where a closed curve meets itself
    const bool around = fixed && curve.isClosed () && total > 0.0f;
    const float length = around ? std::min (layout.length, total) : layout.length;
    if (layout.width <= 0.0f || length <= 0.0f || curve.getSamples ().empty ()) {
	return {};
    }

    const glm::vec2 span = fixed ? curve.span (layout.progress, length, layout.stayAtStart, layout.stayAtEnd)
	: layout.mode == PathStripLayout::Mode::Reveal
	? glm::vec2 (0.0f, total)
	: glm::vec2 (0.0f, std::clamp (layout.progress, 0.0f, 1.0f) * total);
    const float extent = span.y - span.x;
    if (extent <= 0.0f) {
	return {};
    }

    std::vector<PathStripVertex> result;
    const auto add = [&] (const PathPose& pose, const float distance) {
	const glm::vec3 side = glm::vec3 (-pose.tangent.y, pose.tangent.x, 0.0f) * (layout.width * 0.5f);
	const float u = (distance - span.x) / extent;
	const float along = around ? distance - span.x : distance;
	result.push_back ({ pose.position + side, { u, 0.0f }, along });
	result.push_back ({ pose.position - side, { u, 1.0f }, along });
    };
    const auto at = [&] (const float distance) { return curve.at (total > 0.0f ? distance / total : 0.0f, around); };
    const auto between = [&] (const float shift, const float from) {
	for (const auto& sample : curve.getSamples ()) {
	    const float distance = sample.distance + shift;
	    if (distance > from && distance < span.y) {
		add ({ sample.position, sample.tangent }, distance);
	    }
	}
    };

    add (at (span.x), span.x);
    if (around) {
	if (span.x < 0.0f) {
	    between (-total, span.x);
	}
    } else if (span.x < 0.0f && span.y > 0.0f) {
	add (at (0.0f), 0.0f);
    }
    between (0.0f, around ? span.x : std::max (span.x, 0.0f));
    add (at (span.y), span.y);
    return result;
}

glm::vec2
WallpaperEngine::Render::Objects::pathReveal (const float progress, const float feather, const float total) {
    const float amount = std::clamp (progress, 0.0f, 1.0f);
    const float fade = std::max (feather, 0.0f);
    return { std::min (amount * (fade + total), total), std::min ((1.0f - amount) * (fade + total), fade) };
}

PathStrip::PathStrip () {
    const GLuint vertex = compile (GL_VERTEX_SHADER, kVertexShader);
    const GLuint fragment = compile (GL_FRAGMENT_SHADER, kFragmentShader);
    m_program = glCreateProgram ();
    glAttachShader (m_program, vertex);
    glAttachShader (m_program, fragment);
    glLinkProgram (m_program);
    glDeleteShader (vertex);
    glDeleteShader (fragment);
    m_uMatrix = glGetUniformLocation (m_program, "uMatrix");
    m_uReveal = glGetUniformLocation (m_program, "uReveal");

    GLint previous = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previous);
    glGenVertexArrays (1, &m_vao);
    glGenBuffers (1, &m_vbo);
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    const auto attribute = [] (const GLuint index, const GLint components, const size_t offset) {
	glEnableVertexAttribArray (index);
	glVertexAttribPointer (
	    index, components, GL_FLOAT, GL_FALSE, sizeof (PathStripVertex), reinterpret_cast<void*> (offset)
	);
    };
    attribute (0, 3, offsetof (PathStripVertex, position));
    attribute (1, 2, offsetof (PathStripVertex, uv));
    attribute (2, 1, offsetof (PathStripVertex, distance));
    glBindVertexArray (previous);
}

PathStrip::~PathStrip () {
    glDeleteProgram (m_program);
    glDeleteVertexArrays (1, &m_vao);
    glDeleteBuffers (1, &m_vbo);
}

void PathStrip::draw (
    const std::vector<PathStripVertex>& vertices, const glm::mat4& matrix, const GLuint texture, const glm::vec2& reveal
) {
    if (vertices.empty ()) {
	return;
    }
    GLint previous = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previous);
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (vertices.size () * sizeof (PathStripVertex)), vertices.data (),
	GL_DYNAMIC_DRAW
    );
    glUseProgram (m_program);
    glUniformMatrix4fv (m_uMatrix, 1, GL_FALSE, glm::value_ptr (matrix));
    glUniform2fv (m_uReveal, 1, glm::value_ptr (reveal));
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, texture);
    glDrawArrays (GL_TRIANGLE_STRIP, 0, static_cast<GLsizei> (vertices.size ()));
    glBindVertexArray (previous);
}
