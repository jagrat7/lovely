#include "SceneLighting.h"

#include <algorithm>
#include <string>

#include <glm/gtc/type_ptr.hpp>

#include "Camera.h"
#include "CFBO.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

using namespace WallpaperEngine::Render;

namespace {
constexpr int MAX_BEAMS = 8;

const char* const VERTEX = R"(#version 330 core
out vec2 uv;
void main () {
    uv = vec2 ((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4 (uv * 2.0 - 1.0, 0.0, 1.0);
})";

// How far the models leave the sky open around each point, looking along a few lines on the screen for what rises
// above the surface within a radius of the scene (horizon-based ambient occlusion)
const char* const AMBIENT = R"(#version 330 core
in vec2 uv;
out vec2 result;
uniform sampler2D depthMap;
uniform mat4 inverseProjection;
uniform vec2 fullSize;
uniform vec2 aoSize;
uniform int slices;
uniform float radius;
uniform float focal;
const int STEPS = 5;

vec3 viewAt (vec2 at) {
    float depth = textureLod (depthMap, at, 0.0).r;
    vec4 view = inverseProjection * vec4 (vec3 (at, depth) * 2.0 - 1.0, 1.0);
    return depth >= 1.0 ? vec3 (0.0) : view.xyz / view.w;
}
vec3 nearer (vec3 a, vec3 b, vec3 at) {
    return b.z == 0.0 || (a.z != 0.0 && abs (a.z - at.z) < abs (b.z - at.z)) ? a - at : at - b;
}
void main () {
    vec2 texel = 1.0 / fullSize;
    vec2 cell = floor (gl_FragCoord.xy);
    vec2 at = (floor (cell * fullSize / aoSize + 0.5) + 0.5) * texel;
    vec3 position = viewAt (at);
    if (position.z == 0.0) { result = vec2 (1.0, 0.0); return; }
    vec3 dx = nearer (viewAt (at + vec2 (texel.x, 0.0)), viewAt (at - vec2 (texel.x, 0.0)), position);
    vec3 dy = nearer (viewAt (at + vec2 (0.0, texel.y)), viewAt (at - vec2 (0.0, texel.y)), position);
    vec3 normal = normalize (cross (dx, dy));
    if (dot (normal, position) > 0.0) normal = -normal;
    float reach = min (radius * focal / -position.z, 0.25);
    vec2 noise = fract (52.9829189 * fract (cell * 0.06711056 + cell.yx * vec2 (0.00583715, -0.00583715)));
    float hidden = 0.0;
    for (int slice = 0; slice < slices; slice++) {
	float angle = (float (slice) + noise.x) * 6.2831853 / float (slices);
	vec2 along = vec2 (cos (angle) * fullSize.y / fullSize.x, sin (angle)) * reach;
	for (int side = -1; side <= 1; side += 2) {
	    float horizon = 0.0;
	    for (int tap = 0; tap < STEPS; tap++) {
		float share = (float (tap) + noise.y + 0.1) / float (STEPS);
		vec3 other = viewAt (at + along * float (side) * share * share);
		if (other.z == 0.0) continue;
		vec3 toward = other - position;
		float distance = length (toward);
		// a slight rise is the surface's own coarse depth
		float rise = dot (toward, normal) / max (distance, 1e-5) - 0.1;
		horizon = max (horizon, rise * clamp (1.0 - distance * distance / (radius * radius), 0.0, 1.0));
	    }
	    hidden += horizon;
	}
    }
    result = vec2 (clamp (1.0 - hidden / float (slices * 2) * 1.6, 0.0, 1.0), sqrt (-position.z));
})";

const char* const BLUR = R"(#version 330 core
in vec2 uv;
out vec2 result;
uniform sampler2D source;
uniform vec2 along;
void main () {
    vec2 center = textureLod (source, uv, 0.0).rg;
    vec2 sum = vec2 (center.r, 1.0) * 0.3;
    for (int tap = 1; tap <= 2; tap++) {
	for (int side = -1; side <= 1; side += 2) {
	    vec2 other = textureLod (source, uv + along * float (tap * side), 0.0).rg;
	    // never across an edge
	    float same = clamp (1.0 - abs (other.g - center.g) * 40.0 / max (center.g, 0.01), 0.0, 1.0);
	    float weight = (tap == 1 ? 0.23 : 0.12) * same;
	    sum += vec2 (other.r, 1.0) * weight;
	}
    }
    result = vec2 (sum.x / sum.y, center.g);
})";

// The part of each ray inside a light's reach, as assets/shaders/volumetricsfront.frag has it
const char* const AIR = R"(#version 330 core
in vec2 uv;
out vec4 result;
uniform sampler2D depthMap;
uniform sampler2DShadow atlas;
uniform mat4 toWorld;
uniform vec3 eye;
uniform int steps;
uniform int count;
uniform int shape[8];
uniform vec4 place[8];
uniform vec4 axis[8];
uniform vec4 color[8];
uniform vec4 cone[8];
uniform int shadow[8];
uniform mat4 shadowMatrix[16];
uniform vec4 shadowCell[16];
uniform mat4 pointMatrix[24];
uniform vec4 pointCell[4];

float lit (vec3 at, mat4 matrix, vec4 cell, out bool inside) {
    vec4 clip = matrix * vec4 (at, 1.0);
    vec3 ndc = clip.xyz / max (clip.w, 1e-6);
    inside = clip.w > 0.0 && all (lessThan (abs (ndc), vec3 (1.0)));
    if (!inside) return 1.0;
    return texture (atlas, vec3 (cell.xy + (ndc.xy * 0.5 + 0.5) * cell.zw, ndc.z * 0.5 + 0.5));
}
float shadowAt (int index, vec3 at) {
    bool inside;
    if (shadow[index] < 0) return 1.0;
    if (shape[index] == 0) {
	vec4 block = pointCell[shadow[index]];
	vec2 size = vec2 (block.z * 0.5, block.w / 3.0);
	for (int face = 0; face < 6; face++) {
	    vec4 cell = vec4 (block.xy + vec2 (face % 2, face / 2) * size, size);
	    float value = lit (at, pointMatrix[shadow[index] * 6 + face], cell, inside);
	    if (inside) return value;
	}
	return 1.0;
    }
    int last = shape[index] == 2 ? 2 : 0;
    for (int part = 0; part <= last; part++) {
	int feature = shadow[index] + part;
	float value = lit (at, shadowMatrix[feature], shadowCell[feature], inside);
	if (inside) return value;
    }
    return 1.0;
}
void main () {
    float depth = textureLod (depthMap, uv, 0.0).r;
    vec4 far = toWorld * vec4 (vec3 (uv, depth) * 2.0 - 1.0, 1.0);
    vec3 ray = far.xyz / far.w - eye;
    float limit = length (ray);
    ray /= limit;
    float noise = fract (52.9829189 * fract (dot (gl_FragCoord.xy, vec2 (0.06711056, 0.00583715))));
    vec3 sum = vec3 (0.0);
    for (int index = 0; index < count; index++) {
	float reach = place[index].w;
	float start = 0.0;
	float end = min (limit, reach);
	if (shape[index] != 2) {
	    // where the ray goes into the light's reach, and out of it
	    vec3 from = eye - place[index].xyz;
	    float middle = -dot (from, ray);
	    float inside = middle * middle - dot (from, from) + reach * reach;
	    if (inside <= 0.0) continue;
	    start = max (0.0, middle - sqrt (inside));
	    end = min (limit, middle + sqrt (inside));
	}
	if (end <= start) continue;
	float total = 0.0;
	for (int at = 0; at < steps; at++) {
	    vec3 point = eye + ray * mix (start, end, (float (at) + noise) / float (steps));
	    float light = 1.0;
	    if (shape[index] != 2) {
		vec3 away = point - place[index].xyz;
		float distance = length (away);
		light = pow (clamp (1.0 - distance / reach, 0.0, 1.0), color[index].w);
		if (shape[index] == 1)
		    light *= smoothstep (cone[index].y, cone[index].x, dot (away / max (distance, 1e-5), axis[index].xyz));
	    }
	    if (light > 0.0) total += light * shadowAt (index, point);
	}
	float thick = axis[index].w * (end - start) / reach * (shape[index] == 0 ? 0.5 : 1.0);
	sum += (1.0 - exp (-thick)) * 0.25 * total / float (steps) * color[index].rgb;
    }
    result = vec4 (sum, 1.0);
})";

const char* const COMBINE = R"(#version 330 core
in vec2 uv;
out vec4 result;
uniform sampler2D air;
void main () {
    // the noise of the steps along each ray is as wide as a few pixels
    vec2 texel = 1.0 / vec2 (textureSize (air, 0));
    vec3 color = vec3 (0.0);
    for (int y = -1; y <= 1; y++)
	for (int x = -1; x <= 1; x++)
	    color += texture (air, uv + vec2 (x, y) * texel).rgb / 9.0;
    float energy = max (color.r, max (color.g, color.b));
    result = vec4 (color / max (energy, 0.0001), 1.0 - exp (-energy));
})";

GLuint compile (const char* fragment) {
    const auto shader = [] (const GLenum type, const char* source) {
	const GLuint id = glCreateShader (type);
	glShaderSource (id, 1, &source, nullptr);
	glCompileShader (id);
	GLint status = GL_FALSE;
	glGetShaderiv (id, GL_COMPILE_STATUS, &status);
	if (status != GL_TRUE) {
	    char log[1024] = {};
	    glGetShaderInfoLog (id, sizeof (log), nullptr, log);
	    sLog.error ("Scene lighting shader failed to compile: ", log);
	}
	return id;
    };
    const GLuint program = glCreateProgram ();
    const GLuint vertex = shader (GL_VERTEX_SHADER, VERTEX);
    const GLuint pixel = shader (GL_FRAGMENT_SHADER, fragment);
    glAttachShader (program, vertex);
    glAttachShader (program, pixel);
    glLinkProgram (program);
    glDeleteShader (vertex);
    glDeleteShader (pixel);
    return program;
}

GLint at (const GLuint program, const char* name) { return glGetUniformLocation (program, name); }

/** Everything the passes change, put back when they are done. */
class StateGuard {
public:
    StateGuard () {
	glGetIntegerv (GL_FRAMEBUFFER_BINDING, &m_framebuffer);
	glGetIntegerv (GL_VIEWPORT, m_viewport);
	glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &m_vao);
    }
    ~StateGuard () {
	glBindFramebuffer (GL_FRAMEBUFFER, m_framebuffer);
	glViewport (m_viewport[0], m_viewport[1], m_viewport[2], m_viewport[3]);
	glBindVertexArray (m_vao);
	glActiveTexture (GL_TEXTURE0);
	glUseProgram (GL_NONE);
	glEnable (GL_BLEND);
	glDisable (GL_DEPTH_TEST);
	glDepthMask (true);
	glColorMask (true, true, true, true);
    }

private:
    GLint m_framebuffer = 0;
    GLint m_viewport[4] = {};
    GLint m_vao = 0;
};
} // namespace

LightingQuality LightingQuality::named (const std::string& name) {
    if (name == "low") {
	return { .softShadows = false, .ambientSlices = 0, .volumetricSteps = 12 };
    }
    if (name == "high") {
	return { .softShadows = true, .ambientSlices = 4, .volumetricSteps = 32 };
    }
    if (name == "ultra") {
	return { .softShadows = true, .ambientSlices = 6, .volumetricSteps = 48 };
    }
    return {};
}

SceneLighting::SceneLighting (Wallpapers::CScene& scene, const LightingQuality quality) :
    m_scene (scene), m_quality (quality) {
    glGenVertexArrays (1, &this->m_vao);
    // the shadow atlas and the depth are read as plain numbers here, whatever they compare as elsewhere
    glGenSamplers (1, &this->m_rawDepth);
    glSamplerParameteri (this->m_rawDepth, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri (this->m_rawDepth, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri (this->m_rawDepth, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri (this->m_rawDepth, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri (this->m_rawDepth, GL_TEXTURE_COMPARE_MODE, GL_NONE);
}

SceneLighting::~SceneLighting () {
    for (auto* target : { &this->m_depth, &this->m_ambient[0], &this->m_ambient[1], &this->m_air }) {
	removeTarget (*target);
    }
    for (const GLuint program :
	 { this->m_ambientProgram, this->m_blurProgram, this->m_airProgram, this->m_combineProgram }) {
	if (program != GL_NONE) {
	    glDeleteProgram (program);
	}
    }
    glDeleteSamplers (1, &this->m_rawDepth);
    glDeleteVertexArrays (1, &this->m_vao);
}

void SceneLighting::removeTarget (Target& target) {
    glDeleteFramebuffers (1, &target.framebuffer);
    glDeleteTextures (1, &target.texture);
    target = {};
}

void SceneLighting::createTarget (
    Target& target, const glm::ivec2 size, const GLint internal, const GLenum format, const GLenum type,
    const bool depth
) {
    if (target.size == size) {
	return;
    }
    removeTarget (target);
    target.size = size;
    glGenTextures (1, &target.texture);
    glBindTexture (GL_TEXTURE_2D, target.texture);
    glTexImage2D (GL_TEXTURE_2D, 0, internal, size.x, size.y, 0, format, type, nullptr);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, depth ? GL_NEAREST : GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, depth ? GL_NEAREST : GL_LINEAR);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers (1, &target.framebuffer);
    glBindFramebuffer (GL_FRAMEBUFFER, target.framebuffer);
    glFramebufferTexture2D (
	GL_FRAMEBUFFER, depth ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0
    );
    if (depth) {
	glDrawBuffer (GL_NONE);
	glReadBuffer (GL_NONE);
    }
}

void SceneLighting::resize (const bool ambient, const bool air) {
    const auto& target = this->m_scene.getFBO ();
    const glm::ivec2 size { static_cast<int> (target->getRealWidth ()), static_cast<int> (target->getRealHeight ()) };
    const glm::ivec2 half = glm::max ((size + 1) / 2, glm::ivec2 (2));
    glActiveTexture (GL_TEXTURE0);
    createTarget (this->m_depth, size, GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, true);
    if (ambient) {
	for (auto& map : this->m_ambient) {
	    createTarget (map, half, GL_RG16F, GL_RG, GL_HALF_FLOAT, false);
	}
	this->m_ambientTexel = { half, glm::vec2 (size) / glm::vec2 (half) };
    }
    if (air) {
	createTarget (this->m_air, half, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false);
    }
}

void SceneLighting::drawFullscreen () const {
    glBindVertexArray (this->m_vao);
    glDrawArrays (GL_TRIANGLES, 0, 3);
}

void SceneLighting::prepare (const std::vector<Beam>& beams) {
    const float near = std::max (this->m_scene.getCamera ().getNearZ (), 0.01f);
    const float far = std::max (this->m_scene.getCamera ().getFarZ (), near + 1.0f);
    this->m_depthParams = { near - far, far, 0.0f, near * far };
    const bool ambient = this->m_needsAmbient && this->m_quality.ambientSlices > 0;
    const bool air = !beams.empty () && this->m_quality.volumetricSteps > 0;
    if (!this->m_needsDepth && !ambient && !air) {
	return;
    }

    const StateGuard guard;
    this->resize (ambient, air);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_depth.framebuffer);
    glViewport (0, 0, this->m_depth.size.x, this->m_depth.size.y);
    glDisable (GL_BLEND);
    glDisable (GL_CULL_FACE);
    glEnable (GL_DEPTH_TEST);
    glDepthFunc (GL_LEQUAL);
    glDepthMask (true);
    glClearDepth (1.0);
    glClear (GL_DEPTH_BUFFER_BIT);

    const auto& camera = this->m_scene.getCamera ();
    const glm::mat4 view = camera.getProjection () * camera.getLookAt ();
    for (auto* object : this->m_scene.getObjectsByRenderOrder ()) {
	if (auto* model = dynamic_cast<Objects::CModel*> (object);
	    model != nullptr && this->m_scene.groupAncestorsVisible (model->getObject ())) {
	    model->renderDepth (view);
	}
    }
    if (ambient) {
	this->drawAmbient ();
    }
}

void SceneLighting::drawAmbient () {
    if (this->m_ambientProgram == GL_NONE) {
	this->m_ambientProgram = compile (AMBIENT);
	this->m_blurProgram = compile (BLUR);
    }

    const auto& camera = this->m_scene.getCamera ();
    const glm::mat4 inverse = glm::inverse (camera.getProjection ());
    const float distance = glm::length (camera.getCenter () - camera.getEye ());

    glDisable (GL_DEPTH_TEST);
    glViewport (0, 0, this->m_ambient[0].size.x, this->m_ambient[0].size.y);
    glUseProgram (this->m_ambientProgram);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->m_depth.texture);
    glUniform1i (at (this->m_ambientProgram, "depthMap"), 0);
    glUniformMatrix4fv (at (this->m_ambientProgram, "inverseProjection"), 1, GL_FALSE, glm::value_ptr (inverse));
    glUniform2f (
	at (this->m_ambientProgram, "fullSize"), static_cast<float> (this->m_depth.size.x),
	static_cast<float> (this->m_depth.size.y)
    );
    glUniform2f (at (this->m_ambientProgram, "aoSize"), this->m_ambientTexel.x, this->m_ambientTexel.y);
    glUniform1i (at (this->m_ambientProgram, "slices"), this->m_quality.ambientSlices);
    // a tenth of what is looked at, so it suits models of any unit
    glUniform1f (at (this->m_ambientProgram, "radius"), std::max (distance * 0.1f, 0.001f));
    glUniform1f (at (this->m_ambientProgram, "focal"), std::abs (camera.getProjection ()[1][1]) * 0.5f);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_ambient[0].framebuffer);
    this->drawFullscreen ();

    glUseProgram (this->m_blurProgram);
    glUniform1i (at (this->m_blurProgram, "source"), 0);
    for (int pass = 0; pass < 2; pass++) {
	const glm::vec2 step = glm::vec2 (pass == 0, pass == 1) / glm::vec2 (this->m_ambient[0].size);
	glUniform2f (at (this->m_blurProgram, "along"), step.x, step.y);
	glBindTexture (GL_TEXTURE_2D, this->m_ambient[pass].texture);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_ambient[1 - pass].framebuffer);
	this->drawFullscreen ();
    }
}

void SceneLighting::addBeams (const std::vector<Beam>& beams) {
    if (beams.empty () || this->m_quality.volumetricSteps <= 0 || this->m_depth.texture == GL_NONE) {
	return;
    }
    if (this->m_airProgram == GL_NONE) {
	this->m_airProgram = compile (AIR);
	this->m_combineProgram = compile (COMBINE);
    }

    const StateGuard guard;
    const GLuint program = this->m_airProgram;
    const auto& camera = this->m_scene.getCamera ();
    const glm::mat4 toWorld = glm::inverse (camera.getProjection () * camera.getLookAt ());
    const glm::vec3 eye = camera.getEye () + camera.getShakeOffset ();
    const auto& stage = this->m_scene.getShadowStage ();

    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glDisable (GL_BLEND);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_air.framebuffer);
    glViewport (0, 0, this->m_air.size.x, this->m_air.size.y);
    glUseProgram (program);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->m_depth.texture);
    glUniform1i (at (program, "depthMap"), 0);
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, this->m_scene.getShadowAtlas ()->getDepthTexture ());
    glUniform1i (at (program, "atlas"), 1);
    glUniformMatrix4fv (at (program, "toWorld"), 1, GL_FALSE, glm::value_ptr (toWorld));
    glUniform3fv (at (program, "eye"), 1, glm::value_ptr (eye));
    glUniform1i (at (program, "steps"), this->m_quality.volumetricSteps);

    const int count = std::min (static_cast<int> (beams.size ()), MAX_BEAMS);
    glUniform1i (at (program, "count"), count);
    for (int index = 0; index < count; index++) {
	const auto& beam = beams[index];
	const auto name = [index] (const char* field) { return std::string (field) + "[" + std::to_string (index) + "]"; };
	const auto set = [&] (const char* field, const glm::vec4& value) {
	    glUniform4fv (at (program, name (field).c_str ()), 1, glm::value_ptr (value));
	};
	glUniform1i (at (program, name ("shape").c_str ()), static_cast<int> (beam.shape));
	glUniform1i (at (program, name ("shadow").c_str ()), beam.shadow);
	set ("place", { beam.position, beam.reach });
	set ("axis", { beam.axis, beam.thickness });
	set ("color", { beam.color, beam.falloff });
	set ("cone", { beam.cosInner, beam.cosOuter, 0.0f, 0.0f });
    }
    glUniformMatrix4fv (
	at (program, "shadowMatrix"), static_cast<GLsizei> (stage.matrices.size ()), GL_FALSE,
	glm::value_ptr (stage.matrices[0])
    );
    glUniform4fv (
	at (program, "shadowCell"), static_cast<GLsizei> (stage.transforms.size ()),
	glm::value_ptr (stage.transforms[0])
    );
    glUniformMatrix4fv (
	at (program, "pointMatrix"), static_cast<GLsizei> (stage.pointMatrices.size () * 6), GL_FALSE,
	glm::value_ptr (stage.pointMatrices[0][0])
    );
    glUniform4fv (
	at (program, "pointCell"), static_cast<GLsizei> (stage.pointTransforms.size ()),
	glm::value_ptr (stage.pointTransforms[0])
    );
    this->drawFullscreen ();

    const auto& target = this->m_scene.getFBO ();
    glBindFramebuffer (GL_FRAMEBUFFER, target->getFramebuffer ());
    glViewport (0, 0, this->m_depth.size.x, this->m_depth.size.y);
    glEnable (GL_BLEND);
    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask (false);
    glUseProgram (this->m_combineProgram);
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->m_air.texture);
    glUniform1i (at (this->m_combineProgram, "air"), 0);
    this->drawFullscreen ();
}
