#include "CCamera.h"

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;

CCamera::CCamera (Wallpapers::CScene& scene, const CameraObject& camera) :
    CObject (scene, camera), ScriptableObject (scene, camera), m_camera (camera),
    m_sequence (
	camera.paths, { .sequential = camera.sequential, .repeat = camera.repeatSequence }, Wallpapers::CScene::randomIndex
    ) {
    this->registerProperty ("origin", *camera.origin->value);
    this->registerProperty ("angles", *camera.groupAngles->value);
    this->registerProperty ("visible", *camera.groupVisible->value);
    this->registerProperty ("fov", *camera.fov->value);
    this->registerProperty ("zoom", *camera.zoom->value);
}

bool CCamera::isVisible () const { return this->m_camera.groupVisible->value->getBool (); }

void CCamera::advance (const double seconds, const bool active) {
    if (!active && !this->m_camera.backgroundPlay) {
	return;
    }

    // it switched itself off after its last path, so something showed it again
    if (this->m_sequence.finished () && this->m_camera.disableAfterCompletion) {
	this->m_sequence.restart ();
    }
    this->m_sequence.advance (seconds);
    if (this->m_sequence.finished () && this->m_camera.disableAfterCompletion) {
	this->m_camera.groupVisible->value->update (false, DynamicValue::UpdateSource::Script);
    }
}

CameraPose CCamera::pose () const {
    const auto place = this->resolveTransform (this->m_camera);
    return this->m_sequence.pose ({
	.eye = place.origin,
	.center = place.origin + place.rotation * glm::vec3 (0.0f, 0.0f, -1.0f),
	.up = place.rotation * glm::vec3 (0.0f, 1.0f, 0.0f),
	.fov = this->m_camera.fov->value->getFloat (),
	.zoom = this->m_camera.zoom->value->getFloat (),
    });
}

CameraSequence& CCamera::getSequence () { return this->m_sequence; }
