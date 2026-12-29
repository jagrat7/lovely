#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Camera.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;

namespace {
// Wallpaper Engine clamps the effective fov to this range before building a projection
// (FUN_140185270); perspectiveoverridefov replaces fov in orthographic scenes
float clampFov (const float degrees) { return std::clamp (degrees, 0.1f, 179.9f); }
} // namespace

glm::vec3 WallpaperEngine::Render::cameraShakeOffset (
    const float time, const float speed, const float amplitude, const float roughness, const bool orthographic,
    const float canvasHeight
) {
    const float exponent = std::pow (roughness, 3.0f);
    const float t = speed * speed * time;
    glm::vec3 v { std::cos (t), std::sin (t * 1.333f), orthographic ? 0.0f : std::sin (t) };
    float scale = amplitude * 0.1f;
    if (orthographic) {
	scale *= canvasHeight * 0.1f;
    }

    if (exponent > 0.001f && exponent != 1.0f) {
	const float length = glm::length (v);
	if (length > 0.0f) {
	    v *= std::pow (length, exponent) / length;
	}
    }

    return v * scale;
}

Camera::Camera (Wallpapers::CScene& scene, const SceneData::Camera& camera) :
    m_width (0), m_height (0), m_camera (camera), m_scene (scene) {
    this->m_pose = this->getScenePose ();
}

Camera::~Camera () = default;

const glm::vec3& Camera::getCenter () const { return this->m_pose.center; }

const glm::vec3& Camera::getEye () const { return this->m_pose.eye; }

const glm::vec3& Camera::getUp () const { return this->m_pose.up; }

CameraPose Camera::getScenePose () const {
    const auto& view = this->m_camera.configuration;
    const bool scripted = this->m_hasScriptedView;
    return {
	.eye = scripted ? this->m_scriptedEye : view.eye->value->getVec3 (),
	.center = scripted ? this->m_scriptedCenter : view.center->value->getVec3 (),
	.up = scripted ? this->m_scriptedUp : view.up->value->getVec3 (),
	.fov = this->m_camera.projection.fov->value->getFloat (),
	.zoom = this->m_camera.projection.zoom->value->getFloat (),
    };
}

void Camera::setLayerView (const std::optional<CameraPose>& pose) { this->m_layerPose = pose; }

glm::mat4 Camera::canvasToWorld () const {
    const glm::mat4 middle
	= glm::translate (glm::mat4 (1.0f), { this->m_canvasWidth / 2.0f, this->m_canvasHeight / 2.0f, 0.0f });
    return glm::scale (middle, { 1.0f, -1.0f, 1.0f });
}

glm::mat4 Camera::sceneToWorld () const {
    return this->m_isOrthogonal ? glm::inverse (this->canvasToWorld ()) : glm::mat4 (1.0f);
}

glm::mat4 Camera::layerToWorld () const {
    return this->m_isOrthogonal ? glm::mat4 (1.0f) : this->canvasToWorld ();
}

glm::mat4 Camera::getLayerViewProjection () const {
    return this->m_projection * this->m_lookat * this->canvasToWorld ();
}

glm::vec3 Camera::getLayerEye () const {
    return glm::inverse (this->canvasToWorld ()) * glm::vec4 (this->getEye () + this->m_shakeOffset, 1.0f);
}

const glm::vec3& Camera::getShakeOffset () const { return this->m_shakeOffset; }

const glm::mat4& Camera::getProjection () const { return this->m_projection; }

const glm::mat4& Camera::getScreenProjection () const { return this->m_screenProjection; }

const glm::mat4& Camera::getLookAt () const { return this->m_lookat; }

bool Camera::isOrthogonal () const { return this->m_isOrthogonal; }

Wallpapers::CScene& Camera::getScene () const { return this->m_scene; }

float Camera::getWidth () const { return this->m_width; }

float Camera::getHeight () const { return this->m_height; }

float Camera::getFov () const { return clampFov (this->m_pose.fov); }

glm::vec3 Camera::getPan () const {
    glm::vec2 moved (0.0f);
    if (this->m_layerPose.has_value ()) {
	moved = this->m_layerPose->eye;
    } else if (this->m_hasScriptedView) {
	// The authored eye is where the editor's view was. A script moves it from there, by the view's own pixels:
	// scenes of the Workshop that zoom in on a part of the canvas only stay on it this way
	const float zoom = this->m_pose.zoom > 0.0f ? this->m_pose.zoom : 1.0f;
	moved = glm::vec2 (this->m_scriptedEye - this->m_camera.configuration.eye->value->getVec3 ()) / zoom;
    }
    return glm::vec3 (moved, 0.0f) + this->m_shakeOffset;
}

float Camera::getOverrideFov () const { return clampFov (this->m_camera.projection.overrideFov->value->getFloat ()); }

float Camera::getNearZ () const { return this->m_camera.projection.nearz->value->getFloat (); }

float Camera::getFarZ () const { return this->m_camera.projection.farz->value->getFloat (); }

void Camera::setOrthogonalProjection (const float width, const float height) {
    this->m_isOrthogonal = true;
    this->m_canvasWidth = width;
    this->m_canvasHeight = height;
    this->updateProjection ();
    this->updateView ();
}

void Camera::setPerspectiveProjection (const float width, const float height) {
    this->m_isOrthogonal = false;
    this->m_canvasWidth = width;
    this->m_canvasHeight = height;
    this->updateProjection ();
    this->updateView ();
}

void Camera::updateProjection () {
    const float zoom = this->m_isOrthogonal && this->m_pose.zoom > 0.0f ? this->m_pose.zoom : 1.0f;
    this->m_width = this->m_canvasWidth / zoom;
    this->m_height = this->m_canvasHeight / zoom;

    if (this->m_isOrthogonal) {
	// Wallpaper Engine's depth range for 2D scenes (0x14017fb40), deep enough for a tilted 4K layer
	const float halfRange = std::max (this->getFarZ (), 2000.0f);
	this->m_projection = glm::ortho<float> (
	    -this->m_width / 2.0, this->m_width / 2.0, -this->m_height / 2.0, this->m_height / 2.0, -halfRange,
	    halfRange
	);
	// 2D content uses the same matrix here (ortho scene = screen space already)
	this->m_screenProjection = this->m_projection;
	return;
    }

    const float nearZ = std::max (this->getNearZ (), 0.01f);
    const float farZ = std::max (this->getFarZ (), nearZ + 1.0f);
    this->m_projection = glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f))
	* glm::perspective (glm::radians (this->getFov ()), this->m_width / this->m_height, nearZ, farZ);
    const float halfRange = std::max (farZ, 1000.0f);
    this->m_screenProjection = glm::ortho<float> (
	-this->m_width / 2.0f, this->m_width / 2.0f, -this->m_height / 2.0f, this->m_height / 2.0f, -halfRange,
	halfRange
    );
}

void Camera::setScriptedView (const glm::vec3& eye, const glm::vec3& center, const glm::vec3& up) {
    static const bool s_camProbe = getenv ("LWE_CAMPROBE") != nullptr;
    static int s_camProbeCount = 0;
    if (s_camProbe && s_camProbeCount < 40 && ++s_camProbeCount > 0) {
	sLog.out (
	    "LWE-CAMPROBE eye=(", eye.x, ",", eye.y, ",", eye.z, ") center=(", center.x, ",", center.y, ",",
	    center.z, ")"
	);
    }
    const glm::vec3 d = center - eye;
    if (!std::isfinite (eye.x + eye.y + eye.z + center.x + center.y + center.z)
	|| glm::dot (d, d) < 1e-12f) {
	return;
    }
    this->m_hasScriptedView = true;
    this->m_scriptedEye = eye;
    this->m_scriptedCenter = center;
    this->m_scriptedUp = up;
    this->m_pose = this->m_layerPose.value_or (this->getScenePose ());

    this->updateView ();
}

void Camera::update (const float time) {
    const auto& shake = this->m_camera.shake;
    const glm::vec3 offset = shake.enabled->value->getBool ()
	? cameraShakeOffset (
	      time, shake.speed->value->getFloat (), shake.amplitude->value->getFloat (),
	      shake.roughness->value->getFloat (), this->m_isOrthogonal, this->m_canvasHeight
	  )
	: glm::vec3 (0.0f);

    this->m_shakeOffset = offset;
    this->m_pose = this->m_layerPose.value_or (this->getScenePose ());

    const glm::vec4 from { this->m_pose.zoom, this->m_pose.fov, this->getNearZ (), this->getFarZ () };
    if (from != this->m_builtFrom) {
	this->m_builtFrom = from;
	this->updateProjection ();
    }
    this->updateView ();
}

void Camera::updateView () {
    if (this->m_isOrthogonal) {
	// Ortho layout space here is y-down (origins are flipped from the scene's y-up), so the
	// pan's y is flipped too
	const glm::vec3 offset = this->m_layerPose.has_value () ? this->m_shakeOffset : this->getPan ();
	this->m_lookat = glm::translate (glm::mat4 (1.0f), glm::vec3 (-offset.x, offset.y, -offset.z));
	if (this->m_layerPose.has_value ()) {
	    // a camera layer looks at the canvas from its own place, turned about where it looks
	    const glm::vec3& eye = this->m_layerPose->eye;
	    const glm::vec3& up = this->m_layerPose->up;
	    this->m_lookat = this->m_lookat
		* glm::rotate (glm::mat4 (1.0f), -std::atan2 (up.x, up.y), glm::vec3 (0.0f, 0.0f, 1.0f))
		* glm::translate (glm::mat4 (1.0f), glm::vec3 (-eye.x, eye.y, 0.0f));
	}
	return;
    }

    // a perspective scene's authored (or scripted) eye/center/up is the runtime view
    this->m_lookat
	= glm::lookAt (this->getEye () + this->m_shakeOffset, this->getCenter () + this->m_shakeOffset, this->getUp ());
}
