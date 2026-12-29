#include "CSprite.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Render/Camera.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;

CSprite::CSprite (Wallpapers::CScene& scene, const SpriteObject& sprite) :
    CObject (scene, sprite), CRenderable (scene, sprite, *sprite.material), ScriptableObject (scene, sprite),
    m_sprite (sprite) {
    this->registerProperty ("origin", *sprite.origin->value);
    this->registerProperty ("angles", *sprite.groupAngles->value);
    this->registerProperty ("scale", *sprite.groupScale->value);
    this->registerProperty ("visible", *sprite.groupVisible->value);
    this->registerProperty ("size", *sprite.size->value);
    this->registerProperty ("color", *sprite.color->value);
    this->registerProperty ("alpha", *sprite.alpha->value);
    this->registerProperty ("brightness", *sprite.brightness->value);
    this->registerProperty ("orientation", *sprite.orientation->value);
    this->registerProperty ("axis", *sprite.axis->value);
    this->registerProperty ("pivot", *sprite.pivot->value);
    this->registerProperty ("rotation", *sprite.rotation->value);
    this->registerProperty ("occlusiontestscale", *sprite.occlusionScale->value);
    this->detectTexture ();
}

CSprite::~CSprite () {
    if (m_vao != GL_NONE) {
	glDeleteVertexArrays (1, &m_vao);
	glDeleteBuffers (1, &m_vbo);
	glDeleteQueries (2, m_queries);
    }
    if (m_testProgram != GL_NONE) {
	glDeleteProgram (m_testProgram);
    }
}

void CSprite::setup () {
    CRenderable::setup ();

    // a sprite is only drawn in a 3D scene, as in Wallpaper Engine
    if (m_vao != GL_NONE || m_sprite.material->passes.empty () || this->getScene ().getCamera ().isOrthogonal ()) {
	return;
    }

    m_fboProvider = std::make_shared<FBOProvider> (this);
    m_override.combos["SPRITE"] = 1;
    m_pass = std::make_unique<Effects::CPass> (
	*this, m_fboProvider, **m_sprite.material->passes.begin (), m_override, std::nullopt, std::nullopt
    );
    m_pass->setDestination (this->getScene ().getFBO ());
    m_pass->setInput (this->getTexture ());
    m_pass->setModelMatrix (&m_quad);
    m_pass->setViewProjectionMatrix (&m_viewProjection);
    m_pass->setModelViewProjectionMatrix (&m_mvp);
    m_pass->addUniform ("g_AltModelMatrix", &m_quad);
    m_pass->addUniform ("g_EyePosition", &m_eye);
    m_pass->addUniform ("g_Color4", &m_color4);
    m_pass->addUniform ("g_RenderVar0", &m_lighting);

    // the corners as billboard4.vert places them, by their place in the picture
    constexpr GLfloat corners[] = {
	-0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 1.0f, 0.0f, -0.5f, -0.5f, 0.0f, 0.0f, 1.0f,
	0.5f, -0.5f, 0.0f, 1.0f, 1.0f,
    };
    GLint previous = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previous);
    glGenVertexArrays (1, &m_vao);
    glGenBuffers (1, &m_vbo);
    glGenQueries (2, m_queries);
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (GL_ARRAY_BUFFER, sizeof (corners), corners, GL_STATIC_DRAW);
    const auto attribute = [this] (const char* name, const GLint size, const uintptr_t offset) {
	const GLint location = glGetAttribLocation (m_pass->getProgramID (), name);
	if (location >= 0) {
	    glEnableVertexAttribArray (location);
	    glVertexAttribPointer (
		location, size, GL_FLOAT, GL_FALSE, 5 * sizeof (GLfloat), reinterpret_cast<void*> (offset)
	    );
	}
    };
    attribute ("a_Position", 3, 0);
    attribute ("a_TexCoord", 2, 3 * sizeof (GLfloat));
    glBindVertexArray (previous);

    m_pass->setGeometryCallback (
	[this] {
	    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &m_previousVao);
	    glBindVertexArray (m_vao);
	},
	[] { glDrawArrays (GL_TRIANGLE_STRIP, 0, 4); }, [this] { glBindVertexArray (m_previousVao); }
    );
    if (m_sprite.occlusion && this->getScene ().getLighting () != nullptr) {
	this->getScene ().getLighting ()->needDepth ();
    }
}

glm::mat4 CSprite::placeQuad (const float scale) const {
    const auto& camera = this->getScene ().getCamera ();
    const auto place = this->resolveTransform (m_sprite);
    const glm::vec3 eye = camera.getEye () + camera.getShakeOffset ();
    const glm::vec3 position = m_sprite.cameraRelative ? eye + place.origin : place.origin;

    const glm::mat3 view = glm::transpose (glm::mat3 (camera.getLookAt ()));
    glm::vec3 right = view[0], up = view[1], back = view[2];
    const auto unit = [] (const glm::vec3& way, const glm::vec3& otherwise) {
	const float length = glm::length (way);
	return length > 1e-6f ? way / length : otherwise;
    };
    glm::vec3 axis = m_sprite.axis->value->getVec3 ();
    if (!m_sprite.worldSpace) {
	axis = place.rotation * axis;
    }
    axis = unit (axis, { 0.0f, 1.0f, 0.0f });
    const int orientation = m_sprite.orientation->value->getInt ();
    if (orientation == 1) {
	up = axis;
	const glm::vec3 toward = eye - position;
	back = unit (toward - up * glm::dot (toward, up), view[2]);
	right = unit (glm::cross (up, back), view[0]);
    } else if (orientation == 2) {
	back = axis;
	const glm::vec3 above = std::abs (axis.y) < 0.999f ? glm::vec3 (0.0f, 1.0f, 0.0f) : glm::vec3 (0.0f, 0.0f, -1.0f);
	right = unit (glm::cross (above, back), view[0]);
	up = glm::cross (back, right);
    } else if (m_sprite.towardsCenter) {
	const glm::vec3 ahead = -view[2];
	const glm::vec3 center = eye + ahead * glm::dot (position - eye, ahead);
	const glm::vec3 way = center - position;
	up = unit (way - back * glm::dot (way, back), view[1]);
	right = glm::cross (up, back);
    }
    if (orientation != 1) {
	const float angle = glm::radians (m_sprite.rotation->value->getFloat ());
	const glm::vec3 turned = right * std::cos (angle) + up * std::sin (angle);
	up = up * std::cos (angle) - right * std::sin (angle);
	right = turned;
    }

    const auto texture = this->getTexture ();
    const float aspect = texture != nullptr && texture->getRealWidth () > 0
	? static_cast<float> (texture->getRealHeight ()) / static_cast<float> (texture->getRealWidth ())
	: 1.0f;
    const float width = m_sprite.size->value->getFloat () * scale;
    const glm::vec3 across = right * (width * place.scale.x);
    const glm::vec3 along = up * (width * aspect * place.scale.y);
    const glm::vec2 pivot = m_sprite.pivot->value->getVec2 ();
    const glm::vec3 middle = position + across * (0.5f - pivot.x) + along * (pivot.y - 0.5f);
    return { glm::vec4 (across, 0.0f), glm::vec4 (along, 0.0f), glm::vec4 (-back, 0.0f), glm::vec4 (middle, 1.0f) };
}

void CSprite::testOcclusion () {
    const auto* lighting = this->getScene ().getLighting ();
    if (!m_sprite.occlusion || lighting == nullptr || lighting->getDepthFramebuffer () == GL_NONE) {
	m_shown = 1.0f;
	return;
    }

    if (m_asked) {
	GLuint ready = GL_FALSE;
	glGetQueryObjectuiv (m_queries[1], GL_QUERY_RESULT_AVAILABLE, &ready);
	if (ready != GL_TRUE) {
	    return;
	}
	GLuint shown = 0, all = 0;
	glGetQueryObjectuiv (m_queries[0], GL_QUERY_RESULT, &shown);
	glGetQueryObjectuiv (m_queries[1], GL_QUERY_RESULT, &all);
	m_shown = all > 0 ? static_cast<float> (shown) / static_cast<float> (all) : 1.0f;
    }

    if (m_testProgram == GL_NONE) {
	const char* vertex = "#version 330 core\n"
			     "uniform mat4 place;\n"
			     "void main() {\n"
			     "    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1) - 0.5;\n"
			     "    gl_Position = place * vec4(corner, 0.0, 1.0);\n"
			     "}\n";
	const char* fragment = "#version 330 core\nvoid main() { }\n";
	m_testProgram = glCreateProgram ();
	for (const auto& [type, source] : { std::pair { GL_VERTEX_SHADER, vertex }, { GL_FRAGMENT_SHADER, fragment } }) {
	    const GLuint shader = glCreateShader (type);
	    glShaderSource (shader, 1, &source, nullptr);
	    glCompileShader (shader);
	    glAttachShader (m_testProgram, shader);
	    glDeleteShader (shader);
	}
	glLinkProgram (m_testProgram);
    }

    GLint framebuffer = 0, viewport[4] = {}, vao = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &framebuffer);
    glGetIntegerv (GL_VIEWPORT, viewport);
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &vao);
    glBindFramebuffer (GL_FRAMEBUFFER, lighting->getDepthFramebuffer ());
    glViewport (0, 0, lighting->getDepthSize ().x, lighting->getDepthSize ().y);
    glBindVertexArray (m_vao);
    glUseProgram (m_testProgram);
    const glm::mat4 place = m_viewProjection * this->placeQuad (m_sprite.occlusionScale->value->getFloat ());
    glUniformMatrix4fv (glGetUniformLocation (m_testProgram, "place"), 1, GL_FALSE, glm::value_ptr (place));
    glColorMask (false, false, false, false);
    glDepthMask (false);
    glDisable (GL_CULL_FACE);
    for (int index = 0; index < 2; index++) {
	if (index == 0) {
	    glEnable (GL_DEPTH_TEST);
	    glDepthFunc (GL_LEQUAL);
	} else {
	    glDisable (GL_DEPTH_TEST);
	}
	glBeginQuery (GL_SAMPLES_PASSED, m_queries[index]);
	glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
	glEndQuery (GL_SAMPLES_PASSED);
    }
    m_asked = true;
    glDisable (GL_DEPTH_TEST);
    glColorMask (true, true, true, true);
    glDepthMask (true);
    glUseProgram (GL_NONE);
    glBindVertexArray (vao);
    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
    glViewport (viewport[0], viewport[1], viewport[2], viewport[3]);
}

void CSprite::render () {
    if (m_pass == nullptr || !m_sprite.groupVisible->value->getBool ()) {
	return;
    }

    const auto& camera = this->getScene ().getCamera ();
    m_viewProjection = camera.getProjection () * camera.getLookAt ();
    m_eye = camera.getEye () + camera.getShakeOffset ();
    this->testOcclusion ();
    if (m_shown <= 0.0f) {
	return;
    }

    m_quad = this->placeQuad (m_shown);
    m_mvp = m_viewProjection * m_quad;
    m_color4 = this->getColor4 ();
    m_pass->render ();
}

const float& CSprite::getBrightness () const { return m_sprite.brightness->value->getFloat (); }

const float& CSprite::getUserAlpha () const { return m_sprite.alpha->value->getFloat (); }

const float& CSprite::getAlpha () const { return m_sprite.alpha->value->getFloat (); }

const glm::vec3& CSprite::getColor () const { return m_sprite.color->value->getVec3 (); }

glm::vec4 CSprite::getColor4 () const {
    return { this->getColor () * this->getBrightness (), this->getAlpha () * m_shown };
}

const glm::vec3& CSprite::getCompositeColor () const { return this->getColor (); }
