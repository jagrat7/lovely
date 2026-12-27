#pragma once

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>

namespace WallpaperEngine::Render {
/** The place a camera layer shows the scene from */
struct CameraView {
    glm::vec3 eye;
    /** Of the camera, which looks along -Z */
    glm::mat3 rotation;
    float zoom;
    /** Degrees */
    float fov;

    bool operator== (const CameraView&) const = default;
};
} // namespace WallpaperEngine::Render
