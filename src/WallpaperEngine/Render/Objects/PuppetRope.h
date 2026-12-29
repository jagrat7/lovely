#pragma once

#include "PuppetModel.h"

namespace WallpaperEngine::Render::Objects {

/**
 * One frame of a chain that hangs as a rope: wallpaper64.exe FUN_14026ac00 and FUN_14026a3e0, in the
 * puppet's plane. Its bones fall, keep most of their speed and are pulled back to their distances
 * ten times. The first bone stays, and so does the last unless its end is loose. `world` holds the
 * bones in the puppet, and `object` the puppet in the scene.
 */
void swingRope (
    const PuppetModel::Chain& chain, const PuppetModel::Dynamics& end, const glm::mat4* target,
    const PuppetModel::Weather& weather, const glm::mat4& object, float dt, PuppetModel::Simulation& state,
    std::vector<glm::mat4>& world
);

/**
 * One frame of a 3D model's bone that swings, slides or springs back: what `swing` does to a
 * puppet's, about any axis. Returns how far the bone ends up from `world`, in the bone's own space.
 */
glm::mat4 swingInSpace (
    const PuppetModel::Dynamics& dynamics, PuppetModel::SpatialMotion& motion, const glm::mat4& world, float scale,
    float dt
);

/** Turns `matrix` so what pointed along `from` points along `to`, and puts it at `place`. */
glm::mat4 aimBone (glm::mat4 matrix, glm::vec2 from, glm::vec2 to, glm::vec2 place);

} // namespace WallpaperEngine::Render::Objects
