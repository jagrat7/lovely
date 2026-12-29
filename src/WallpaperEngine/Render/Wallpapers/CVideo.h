#pragma once

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

#include <chrono>

namespace WallpaperEngine::Render::Wallpapers {
using namespace WallpaperEngine::VideoPlayback::MPV;

class CVideo final : public CWallpaper {
public:
    CVideo (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    ~CVideo () override;

    const Data::Model::Video& getVideo () const;

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] int getHeight () const override;
    [[nodiscard]] std::optional<DecoderStatus> decoderStatus () const;

    void setPause (bool newState) override;
    void setPlaybackSpeed (float speed) override;
    void setAudioVolume (int volume) override;
    [[nodiscard]] bool hasPicture () const override;

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    void setResting (bool resting) override;
    void notePresentedSize (const glm::ivec2& size) override;

    friend class CWallpaper;

private:
    GLPlayerUniquePtr m_player;

    bool m_muted = false;
    /** the largest size a screen shows it at, and the largest since a while ago */
    glm::ivec2 m_shownSize { 0, 0 };
    glm::ivec2 m_recentSize { 0, 0 };
    std::chrono::steady_clock::time_point m_recentSince = std::chrono::steady_clock::now ();
};
} // namespace WallpaperEngine::Render::Wallpapers
