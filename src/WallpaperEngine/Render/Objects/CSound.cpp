#include <algorithm>

#include <SDL.h>

#include "CSound.h"

#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Render::Objects;

extern float g_Time;

CSound::CSound (Wallpapers::CScene& scene, const Sound& sound) :
    CObject (scene, sound), ScriptableObject (scene, sound), m_sound (sound), m_random (std::random_device {}()) {
    this->registerProperty ("volume", *sound.volume->value);
}

void CSound::setup () {
    if (!this->m_sound.startsilent) {
	this->start ();
    }
}

CSound::~CSound () { this->unload (); }

void CSound::unload () {
    if (this->m_stream == nullptr) {
	return;
    }

    this->getScene ().getAudioContext ().removeStream (this->m_streamId);
    delete this->m_stream;
    this->m_stream = nullptr;
}

void CSound::start () {
    this->unload ();
    this->m_state = State::Stopped;

    if (this->m_sound.sounds.empty ()) {
	return;
    }

    // a script sees it play even when the user turned sound off
    if (!this->getContext ().getApp ().getContext ().settings.audio.enabled) {
	this->m_state = State::Playing;
	return;
    }

    std::uniform_int_distribution<size_t> pick (0, this->m_sound.sounds.size () - 1);
    const auto& file = this->m_sound.sounds[pick (this->m_random)];

    try {
	this->m_stream
	    = Audio::createAudioStream (this->getScene ().getAudioContext (), this->getAssetLocator ().read (file));
    } catch (const std::exception& ex) {
	sLog.error ("Cannot play sound ", file, ": ", ex.what ());
	return;
    }

    // a lone sound repeats in the stream itself, without a gap
    this->m_stream->setRepeat (this->m_sound.playbackmode == "loop" && this->m_sound.sounds.size () == 1);
    this->m_state = State::Playing;
    this->m_startTime = g_Time;
    this->updateStream ();
    // add the stream to the context so it can be played
    this->m_streamId = this->getScene ().getAudioContext ().addStream (this->m_stream);
}

void CSound::play () {
    if (this->m_state == State::Paused) {
	this->m_state = State::Playing;
	if (this->m_stream != nullptr) {
	    this->m_stream->setPaused (false);
	} else {
	    this->start ();
	}
    } else if (this->m_state != State::Playing) {
	this->start ();
    }
}

void CSound::pause () {
    if (this->m_state == State::Playing && this->m_stream != nullptr) {
	this->m_stream->setPaused (true);
    }

    if (this->m_state != State::Stopped) {
	this->m_state = State::Paused;
    }
}

void CSound::stop () {
    this->unload ();
    this->m_state = State::Stopped;
}

bool CSound::isPlaying () const {
    return this->m_state == State::Playing && (this->m_stream == nullptr || !this->m_stream->isFinished ());
}

glm::vec2 CSound::getPlace () const {
    const auto origin = this->resolveTransform (this->getObject ()).origin;
    const glm::vec2 half = glm::vec2 (this->getScene ().getWidth (), this->getScene ().getHeight ()) / 2.0f;

    // both axes in half widths, so a distance is the same in every direction
    return (glm::vec2 (origin) - half) / half.x;
}

float CSound::gain () const {
    static const bool noObjVol = getenv ("LWE_NOOBJVOL") != nullptr;
    const float authored = noObjVol ? 1.0f : std::clamp (m_sound.volume->value->getFloat (), 0.0f, 1.0f);
    const float volume = authored * static_cast<float> (this->getScene ().getAudioVolume ()) / SDL_MIX_MAXVOLUME;

    if (!this->m_sound.spatialization || !this->m_stream->isMono ()) {
	return volume;
    }

    const float nearest = std::max (this->m_sound.mindistance, 0.001f);
    const float distance = std::max (glm::length (this->getPlace ()), nearest);

    return volume * nearest / (nearest + std::max (this->m_sound.attenuation, 0.0f) * (distance - nearest));
}

void CSound::render () {
    if (this->m_state == State::Waiting && g_Time >= this->m_nextTime) {
	this->start ();
	return;
    }

    if (this->m_state != State::Playing || this->m_stream == nullptr) {
	return;
    }

    if (!this->m_stream->isFinished ()) {
	this->updateStream ();
	return;
    }

    // A file without any sound ends at once, and opening the next one every frame would hold up the drawing
    const float pause = g_Time - this->m_startTime < 0.2f ? 1.0f : 0.0f;
    if (this->m_sound.playbackmode == "loop" && pause == 0.0f) {
	this->start ();
    } else if (this->m_sound.playbackmode == "loop") {
	this->unload ();
	this->m_nextTime = g_Time + pause;
	this->m_state = State::Waiting;
    } else if (this->m_sound.playbackmode == "random") {
	const float least = std::max (this->m_sound.mintime, 0.0f);
	std::uniform_real_distribution<float> wait (least, std::max (this->m_sound.maxtime, least));

	this->unload ();
	this->m_nextTime = g_Time + std::max (wait (this->m_random), pause);
	this->m_state = State::Waiting;
    } else {
	this->stop ();
    }
}

void CSound::updateStream () {
    // its own script, one on another layer or the wallpaper's volume may have changed it, and it may have moved
    if (const float volume = this->gain (); volume != this->m_stream->getVolume ()) {
	this->m_stream->setVolume (volume);
    }

    if (this->m_sound.spatialization && this->m_stream->isMono ()) {
	this->m_stream->setPan (std::clamp (this->getPlace ().x, -1.0f, 1.0f));
    }
}
