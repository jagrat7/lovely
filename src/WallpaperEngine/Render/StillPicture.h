#pragma once

#include <cstdint>
#include <glm/vec4.hpp>
#include <span>

#include "WallpaperEngine/Data/Assets/PictureFile.h"
#include "WallpaperState.h"

namespace WallpaperEngine::Render {
/**
 * Draws the picture on the CPU as CWallpaper's present pass draws one on the GPU: `window` is the
 * part of the picture on screen, `clamp` fills what lies outside it, with the color `padding` where
 * that is a border and behind see-through pixels, and `colorCorrection` comes last. With
 * TextureFlags_NoInterpolation in `clamp` the picture's pixels stay sharp.
 *
 * @param out width x height pixels, one 0xFFRRGGBB each
 */
void drawStillPicture (
    Data::Assets::PictureFile& picture, const WallpaperState::TextureUVs& window, uint32_t clamp, uint32_t padding,
    const glm::vec4& colorCorrection, std::span<uint32_t> out, int width, int height
);

/** The color, 0xRRGGBB, after the correction, as 0xFFRRGGBB */
uint32_t corrected (uint32_t color, const glm::vec4& colorCorrection);
} // namespace WallpaperEngine::Render
