#include "PuppetCanvas.h"

#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cfloat>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;

namespace {
/** Pixels along each side of the picture of a mask. */
constexpr uint32_t MASK_SIDE = 1024;

struct CanvasVertex {
    glm::vec2 place, uv;
    float alpha;
};

constexpr auto VERTEX = R"(#version 330
layout (location = 0) in vec2 place;
layout (location = 1) in vec2 uv;
layout (location = 2) in float alpha;
uniform vec4 box;
uniform int mode;
out vec2 texcoord;
out vec2 over;
out float shown;
void main () {
    over = (place - box.xy) / box.zw;
    texcoord = uv;
    shown = alpha;
    gl_Position = vec4 ((mode == 0 ? over : uv) * 2.0 - 1.0, 0.0, 1.0);
})";

// Mode 0 draws a mask as clippingmaskimage4.frag does, 1 fades a part and 2 also clips it
constexpr auto FRAGMENT = R"(#version 330
in vec2 texcoord;
in vec2 over;
in float shown;
uniform int mode;
uniform float invert;
uniform sampler2D picture;
uniform sampler2D paint;
out vec4 color;
void main () {
    if (mode == 0) {
	float alpha = texture (picture, texcoord).a;
	float mask = texture (paint, texcoord).r;
	float cover = mix (pow (alpha, 4.0), alpha, mask) * shown;
	color = vec4 (mask * cover, 0.0, 0.0, cover);
	return;
    }
    float kept = shown;
    if (mode == 2) {
	kept *= mix (texture (paint, over).r, 1.0 - texture (paint, over).r, invert);
    }
    color = vec4 (0.0, 0.0, 0.0, kept);
})";

GLuint compile (const GLenum type, const char* source) {
    const GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
	char log[1024] = {};
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("Puppet shader did not compile: ", log);
    }
    return shader;
}

/** Puts back what the passes around this expect. */
struct SavedState {
    GLint program = 0, vao = 0, framebuffer = 0, viewport[4] = {}, texture = 0;
    GLint textures[2] = {}, blend[4] = {}, buffer = 0;
    GLboolean blending = glIsEnabled (GL_BLEND), depth = glIsEnabled (GL_DEPTH_TEST);
    GLboolean cull = glIsEnabled (GL_CULL_FACE), scissor = glIsEnabled (GL_SCISSOR_TEST), color[4] = {};

    SavedState () {
	glGetIntegerv (GL_CURRENT_PROGRAM, &program);
	glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &vao);
	glGetIntegerv (GL_ARRAY_BUFFER_BINDING, &buffer);
	glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
	glGetIntegerv (GL_VIEWPORT, viewport);
	glGetIntegerv (GL_ACTIVE_TEXTURE, &texture);
	glGetIntegerv (GL_BLEND_SRC_RGB, &blend[0]);
	glGetIntegerv (GL_BLEND_DST_RGB, &blend[1]);
	glGetIntegerv (GL_BLEND_SRC_ALPHA, &blend[2]);
	glGetIntegerv (GL_BLEND_DST_ALPHA, &blend[3]);
	glGetBooleanv (GL_COLOR_WRITEMASK, color);
	for (int unit = 0; unit < 2; ++unit) {
	    glActiveTexture (GL_TEXTURE0 + unit);
	    glGetIntegerv (GL_TEXTURE_BINDING_2D, &textures[unit]);
	}
    }
    ~SavedState () {
	const auto toggle
	    = [] (const GLenum what, const GLboolean on) { on ? glEnable (what) : glDisable (what); };
	for (int unit = 0; unit < 2; ++unit) {
	    glActiveTexture (GL_TEXTURE0 + unit);
	    glBindTexture (GL_TEXTURE_2D, textures[unit]);
	}
	glActiveTexture (texture);
	glUseProgram (program);
	glBindVertexArray (vao);
	glBindBuffer (GL_ARRAY_BUFFER, buffer);
	glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
	glViewport (viewport[0], viewport[1], viewport[2], viewport[3]);
	glBlendFuncSeparate (blend[0], blend[1], blend[2], blend[3]);
	glColorMask (color[0], color[1], color[2], color[3]);
	toggle (GL_BLEND, blending);
	toggle (GL_DEPTH_TEST, depth);
	toggle (GL_CULL_FACE, cull);
	toggle (GL_SCISSOR_TEST, scissor);
    }
};

void drawPart (const PuppetModel::Part& part) {
    glDrawElements (
	GL_TRIANGLES, static_cast<GLsizei> (part.count), GL_UNSIGNED_SHORT,
	reinterpret_cast<const void*> (static_cast<uintptr_t> (part.first) * sizeof (GLushort))
    );
}
} // namespace

PuppetCanvas::PuppetCanvas (const PuppetModel& model, const FindTexture& findTexture) : m_model (model) {
    for (const auto& mask : model.masks) {
	try {
	    m_paint.push_back (findTexture (mask.texture));
	} catch (const std::exception& error) {
	    sLog.error ("Clipping mask ", mask.texture, " could not be loaded: ", error.what ());
	    m_paint.push_back (nullptr);
	}
    }
    // A mask made of parts that are clipped themselves comes after what clips them
    std::vector<std::vector<bool>> waitsFor (model.masks.size (), std::vector<bool> (model.masks.size (), false));
    for (size_t other = 0; other < model.masks.size (); ++other) {
	std::vector<bool> clipped (model.parts.size (), false);
	for (const auto part : model.masks[other].clipped) {
	    clipped[part] = true;
	}
	for (size_t mask = 0; mask < model.masks.size (); ++mask) {
	    waitsFor[mask][other] = mask != other
		&& std::ranges::any_of (model.masks[mask].by, [&] (const uint32_t part) { return clipped[part]; });
	}
    }
    std::vector<size_t> waiting;
    for (size_t mask = 0; mask < model.masks.size (); ++mask) {
	waiting.push_back (mask);
    }
    while (!waiting.empty ()) {
	const auto ready = std::ranges::find_if (waiting, [&] (const size_t mask) {
	    return std::ranges::none_of (waiting, [&] (const size_t other) { return waitsFor[mask][other]; });
	});
	const auto next = ready == waiting.end () ? waiting.begin () : ready;
	m_order.push_back (*next);
	waiting.erase (next);
    }

    const GLuint vertex = compile (GL_VERTEX_SHADER, VERTEX), fragment = compile (GL_FRAGMENT_SHADER, FRAGMENT);
    m_program = glCreateProgram ();
    glAttachShader (m_program, vertex);
    glAttachShader (m_program, fragment);
    glLinkProgram (m_program);
    glDeleteShader (vertex);
    glDeleteShader (fragment);
    m_box = glGetUniformLocation (m_program, "box");
    m_mode = glGetUniformLocation (m_program, "mode");
    m_invert = glGetUniformLocation (m_program, "invert");

    const SavedState saved;
    glUseProgram (m_program);
    glUniform1i (glGetUniformLocation (m_program, "picture"), 0);
    glUniform1i (glGetUniformLocation (m_program, "paint"), 1);
    glGenVertexArrays (1, &m_vao);
    glGenBuffers (1, &m_vertices);
    glGenBuffers (1, &m_indices);
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vertices);
    const auto attribute = [] (const GLuint index, const GLint size, const size_t offset) {
	glEnableVertexAttribArray (index);
	glVertexAttribPointer (
	    index, size, GL_FLOAT, GL_FALSE, sizeof (CanvasVertex), reinterpret_cast<const void*> (offset)
	);
    };
    attribute (0, 2, offsetof (CanvasVertex, place));
    attribute (1, 2, offsetof (CanvasVertex, uv));
    attribute (2, 1, offsetof (CanvasVertex, alpha));
    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, m_indices);
    glBufferData (
	GL_ELEMENT_ARRAY_BUFFER, model.indices.size () * sizeof (GLushort), model.indices.data (), GL_STATIC_DRAW
    );
}

PuppetCanvas::~PuppetCanvas () {
    glDeleteProgram (m_program);
    glDeleteVertexArrays (1, &m_vao);
    glDeleteBuffers (1, &m_vertices);
    glDeleteBuffers (1, &m_indices);
}

void PuppetCanvas::apply (
    const CFBO& target, const std::vector<glm::vec3>& places, const std::vector<float>& alphas
) {
    const bool fades = std::ranges::any_of (alphas, [] (const float alpha) { return alpha < 0.999f; });
    if ((!fades && m_model.masks.empty ()) || places.size () != m_model.uvs.size ()) {
	return;
    }
    const SavedState saved;
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDisable (GL_SCISSOR_TEST);
    glEnable (GL_BLEND);
    glUseProgram (m_program);
    glBindVertexArray (m_vao);

    std::vector<CanvasVertex> vertices;
    vertices.reserve (places.size ());
    for (size_t i = 0; i < places.size (); ++i) {
	vertices.push_back ({ places[i], m_model.uvs[i], i < alphas.size () ? alphas[i] : 1.0f });
    }
    glBindBuffer (GL_ARRAY_BUFFER, m_vertices);
    glBufferData (
	GL_ARRAY_BUFFER, vertices.size () * sizeof (CanvasVertex), vertices.data (), GL_DYNAMIC_DRAW
    );

    // Leaves the colors, and multiplies how opaque they are
    const auto intoPicture = [&] (const int mode) {
	glBindFramebuffer (GL_FRAMEBUFFER, target.getFramebuffer ());
	glViewport (0, 0, target.getRealWidth (), target.getRealHeight ());
	glColorMask (false, false, false, true);
	glBlendFuncSeparate (GL_ZERO, GL_ONE, GL_ZERO, GL_SRC_ALPHA);
	glUniform1i (m_mode, mode);
    };

    std::vector<bool> clipped (m_model.parts.size (), false);
    for (const auto& mask : m_model.masks) {
	for (const auto part : mask.clipped) {
	    clipped[part] = true;
	}
    }
    if (fades) {
	intoPicture (1);
	if (m_model.parts.empty ()) {
	    drawPart ({ 0, 0, static_cast<uint32_t> (m_model.indices.size ()) });
	}
	for (size_t part = 0; part < m_model.parts.size (); ++part) {
	    if (!clipped[part]) {
		drawPart (m_model.parts[part]);
	    }
	}
    }
    for (const size_t index : m_order) {
	const auto& mask = m_model.masks[index];
	// Only where the clipped parts are
	glm::vec2 low (FLT_MAX), high (-FLT_MAX);
	for (const auto part : mask.clipped) {
	    const auto& [bone, first, count] = m_model.parts[part];
	    for (uint32_t at = first; at < first + count; ++at) {
		low = glm::min (low, glm::vec2 (places[m_model.indices[at]]));
		high = glm::max (high, glm::vec2 (places[m_model.indices[at]]));
	    }
	}
	if (low.x > high.x) {
	    continue;
	}
	drawMask (target, index, low, high);
	intoPicture (2);
	glUniform1f (m_invert, mask.invert ? 1.0f : 0.0f);
	glActiveTexture (GL_TEXTURE0);
	glBindTexture (GL_TEXTURE_2D, 0);
	glActiveTexture (GL_TEXTURE1);
	glBindTexture (GL_TEXTURE_2D, m_mask->getTextureID (0));
	for (const auto part : mask.clipped) {
	    drawPart (m_model.parts[part]);
	}
    }
}

void PuppetCanvas::drawMask (const CFBO& picture, const size_t mask, const glm::vec2 low, const glm::vec2 high) {
    if (!m_mask) {
	m_mask = std::make_unique<CFBO> (
	    "_rt_puppetMask", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, MASK_SIDE, MASK_SIDE, MASK_SIDE,
	    MASK_SIDE
	);
    }
    glBindFramebuffer (GL_FRAMEBUFFER, m_mask->getFramebuffer ());
    glViewport (0, 0, MASK_SIDE, MASK_SIDE);
    glColorMask (true, true, true, true);
    GLfloat before[4] = {};
    glGetFloatv (GL_COLOR_CLEAR_VALUE, before);
    glClearColor (0, 0, 0, 0);
    glClear (GL_COLOR_BUFFER_BIT);
    glClearColor (before[0], before[1], before[2], before[3]);
    if (!m_paint[mask] || !m_paint[mask]->isReady ()) {
	return;
    }
    glBlendFuncSeparate (GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUniform1i (m_mode, 0);
    const auto size = glm::max (high - low, glm::vec2 (1e-3f));
    glUniform4f (m_box, low.x, low.y, size.x, size.y);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, picture.getTextureID (0));
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, m_paint[mask]->getTextureID (0));
    for (const auto part : m_model.masks[mask].by) {
	drawPart (m_model.parts[part]);
    }
}

void PuppetCanvas::drawParts (const PuppetModel& model, const PuppetModel::Surface& surface) {
    if (model.parts.empty ()) {
	drawPart ({ 0, 0, static_cast<uint32_t> (model.indices.size ()) });
	return;
    }
    GLint blend[4] = {};
    glGetIntegerv (GL_BLEND_SRC_RGB, &blend[0]);
    glGetIntegerv (GL_BLEND_DST_RGB, &blend[1]);
    glGetIntegerv (GL_BLEND_SRC_ALPHA, &blend[2]);
    glGetIntegerv (GL_BLEND_DST_ALPHA, &blend[3]);
    const auto count = static_cast<uint32_t> (model.parts.size ());
    for (uint32_t at = 0; at < count; ++at) {
	const uint32_t part = at < surface.order.size () ? surface.order[at] : at;
	const auto has = [part] (const std::vector<uint32_t>& list) {
	    return std::ranges::find (list, part) != list.end ();
	};
	if (std::ranges::any_of (model.masks, [&] (const auto& mask) { return mask.hide && has (mask.by); })) {
	    continue;
	}
	const bool adds
	    = std::ranges::any_of (model.masks, [&] (const auto& mask) { return mask.additive && has (mask.clipped); });
	if (adds) {
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
	}
	drawPart (model.parts[part]);
	if (adds) {
	    glBlendFuncSeparate (blend[0], blend[1], blend[2], blend[3]);
	}
    }
}
