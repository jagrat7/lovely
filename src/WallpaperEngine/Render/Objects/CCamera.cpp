#include "CCamera.h"

using namespace WallpaperEngine::Render::Objects;

CCamera::CCamera (Wallpapers::CScene& scene, const Data::Model::CameraLayer& camera) :
    CObject (scene, camera), ScriptableObject (scene, camera), m_camera (camera) {
    this->registerProperty ("origin", *camera.origin->value);
    this->registerProperty ("angles", *camera.groupAngles->value);
    this->registerProperty ("visible", *camera.groupVisible->value);
    this->registerProperty ("zoom", *camera.zoom->value);
    this->registerProperty ("fov", *camera.fov->value);
}
