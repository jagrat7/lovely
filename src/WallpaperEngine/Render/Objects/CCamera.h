#pragma once

#include "WallpaperEngine/Render/CameraSequence.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

namespace WallpaperEngine::Render::Objects {
/** A camera layer: draws nothing, but the scene is seen through the last one that is visible. */
class CCamera final : public Scripting::ScriptableObject {
public:
    CCamera (Wallpapers::CScene& scene, const CameraObject& camera);
    ~CCamera () override = default;

    [[nodiscard]] bool isVisible () const;
    /** Plays its paths on by `seconds`. `active` tells whether the scene is seen through it. */
    void advance (double seconds, bool active);
    [[nodiscard]] CameraPose pose () const;
    [[nodiscard]] CameraSequence& getSequence ();

private:
    const CameraObject& m_camera;
    CameraSequence m_sequence;
};
} // namespace WallpaperEngine::Render::Objects
