#pragma once

#include "WallpaperEngine/Render/CWallpaper.h"

namespace WallpaperEngine::Render::Wallpapers {
/** A picture file drawn with OpenGL: animated ones, and still ones where StillPicture can't be used. */
class CPicture final : public CWallpaper {
public:
    CPicture (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] int getHeight () const override;
    [[nodiscard]] bool hasAlpha () const override { return this->m_file->hasAlpha (); }
    /** no larger than it takes to fill the largest screen, unless its own pixels are to be seen */
    [[nodiscard]] glm::vec2 clampToCap (glm::vec2 size) const override;

protected:
    void renderFrame (const glm::ivec4& viewport) override;

private:
    void upload ();

    std::shared_ptr<Data::Assets::PictureFile> m_file;
    /** when an animated picture's next frame is due, on the g_Time clock */
    double m_nextFrame = 0.0;
};
} // namespace WallpaperEngine::Render::Wallpapers
