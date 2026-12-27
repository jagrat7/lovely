#pragma once

#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Objects {
/** A camera layer: while it is the active one, the scene is seen from where it is. It draws nothing */
class CCamera final : public Scripting::ScriptableObject {
public:
    CCamera (Wallpapers::CScene& scene, const Data::Model::CameraLayer& camera);

    [[nodiscard]] bool isVisible () const { return m_camera.groupVisible->value->getBool (); }
    [[nodiscard]] float getZoom () const { return m_camera.zoom->value->getFloat (); }
    /** Degrees, for 3D scenes */
    [[nodiscard]] float getFov () const { return m_camera.fov->value->getFloat (); }

private:
    const Data::Model::CameraLayer& m_camera;
};
} // namespace WallpaperEngine::Render::Objects
