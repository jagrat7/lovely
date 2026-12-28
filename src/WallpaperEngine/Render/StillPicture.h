#pragma once

#include <cstdint>
#include <glm/vec4.hpp>
#include <span>

#include "WallpaperEngine/Data/Assets/PictureFile.h"
#include "WallpaperState.h"

namespace WallpaperEngine::Render {
/**
 * Draws the picture on the CPU as CWallpaper's present pass draws one on the GPU: `window` is the
 * part of the picture on screen, `clamp` fills what lies outside it, `colorCorrection` comes last.
 *
 * @param out width x height pixels, one 0xFFRRGGBB each
 */
void drawStillPicture (
    Data::Assets::PictureFile& picture, const WallpaperState::TextureUVs& window, uint32_t clamp,
    const glm::vec4& colorCorrection, std::span<uint32_t> out, int width, int height
);
} // namespace WallpaperEngine::Render
