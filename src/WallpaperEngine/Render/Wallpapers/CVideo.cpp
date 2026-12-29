#include "CVideo.h"

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;
using namespace WallpaperEngine::VideoPlayback::MPV;

CVideo::CVideo (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) : CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode) {
    // setup framebuffers
    this->setupFramebuffers ();

    const std::filesystem::path videopath
	= this->getVideo ().project.assetLocator->physicalPath (this->getVideo ().filename);

    // create a player with a small framebuffer
    // this will be changed after mpv starts playback and sees the video resolution
    this->m_player = createPlayer (
	this->getContext (), this->CWallpaper::getWallpaperTexture (), videopath, 64, 64,
	this->CWallpaper::getWallpaperFramebuffer ()
    );
    if ((clampMode & TextureFlags_NoInterpolation) == 0) {
	const glm::ivec2 screen = this->getContext ().getOutput ().largestScreenSize ();
	if (screen.x > 0 && screen.y > 0) {
	    this->m_player->setTargetCap (screen.x, screen.y);
	}
    }
    // --silent disables audio (audio.enabled = false) and must mute video wallpapers too;
    // a volume of 0 mutes the mpv backend (matching what --volume 0 already does).
    const auto& audioSettings = this->getContext ().getApp ().getContext ().settings.audio;
    this->m_player->setVolume (audioSettings.enabled ? audioSettings.volume * 100.0 / 128.0 : 0.0);
    // make sure the video has at least one usage marked, this ensures the video plays
    this->m_player->incrementUsageCount ();
}

CVideo::~CVideo () = default;

void CVideo::setResting (const bool resting) {
    if (resting) {
	this->m_player->decrementUsageCount ();
    } else {
	this->m_player->incrementUsageCount ();
    }
}

void CVideo::renderFrame (const glm::ivec4& viewport) {
    // ensure the video's audio follows audio detection rules
    if (this->getContext ().getApp ().getContext ().settings.audio.enabled
	&& this->m_muted != this->getAudioContext ().getDriver ().getAudioDetector ().anythingPlaying ()) {
	this->m_muted = !this->m_muted;

	if (this->m_muted) {
	    this->m_player->setMuted ();
	} else {
	    this->m_player->clearMuted ();
	}
    }

    this->m_player->render ();
}

void CVideo::notePresentedSize (const glm::ivec2& size) {
    if (!this->hasPicture () || (this->getState ().getClampingMode () & TextureFlags_NoInterpolation) != 0) {
	return;
    }

    // Screens draw at their own rates, so one that shows it larger can be missing for a few frames. It grows at once
    // and only shrinks when no screen needed the size for a while.
    constexpr std::chrono::seconds SHRINKS_AFTER { 2 };
    const auto now = std::chrono::steady_clock::now ();
    const auto before = this->m_shownSize;
    this->m_recentSize = glm::max (this->m_recentSize, size);
    this->m_shownSize = glm::max (this->m_shownSize, size);

    if (now - this->m_recentSince >= SHRINKS_AFTER) {
	this->m_shownSize = this->m_recentSize;
	this->m_recentSize = size;
	this->m_recentSince = now;
    }

    if (this->m_shownSize != before) {
	this->m_player->setTargetCap (this->m_shownSize.x, this->m_shownSize.y);
    }
}

const Data::Model::Video& CVideo::getVideo () const { return *this->getWallpaperData ().as<Data::Model::Video> (); }

void CVideo::setPause (bool newState) {
    if (newState) {
	this->m_player->setPaused ();
    } else {
	this->m_player->clearPaused ();
    }

    CWallpaper::setPause (newState);
}

void CVideo::setPlaybackSpeed (const float speed) {
    CWallpaper::setPlaybackSpeed (speed);
    this->m_player->setSpeed (speed);
}

void CVideo::setAudioVolume (const int volume) {
    CWallpaper::setAudioVolume (volume);
    const auto& audioSettings = this->getContext ().getApp ().getContext ().settings.audio;
    this->m_player->setVolume (audioSettings.enabled ? volume * 100.0 / 128.0 : 0.0);
}

bool CVideo::hasPicture () const { return this->m_player->hasPicture (); }

int CVideo::getWidth () const { return this->m_player ? this->m_player->getWidth () : 16; }

int CVideo::getHeight () const { return this->m_player ? this->m_player->getHeight () : 16; }

std::optional<DecoderStatus> CVideo::decoderStatus () const {
    return this->m_player ? this->m_player->decoderStatus () : std::nullopt;
}
