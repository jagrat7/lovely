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

    if (!sound.startsilent) {
	this->start ();
    }
}

CSound::~CSound () { this->removeStream (); }

void CSound::removeStream () {
    if (this->m_stream == nullptr) {
	return;
    }

    this->getScene ().getAudioContext ().removeStream (this->m_streamId);
    delete this->m_stream;
    this->m_stream = nullptr;
}

void CSound::start () {
    this->removeStream ();
    this->m_state = Stopped;

    if (!this->getContext ().getApp ().getContext ().settings.audio.enabled || this->m_sound.sounds.empty ()) {
	return;
    }

    std::uniform_int_distribution<size_t> pick (0, this->m_sound.sounds.size () - 1);

    const auto& file = this->m_sound.sounds[pick (this->m_random)];

    try {
	this->m_stream
	    = new Audio::AudioStream (this->getScene ().getAudioContext (), this->getAssetLocator ().read (file));
    } catch (const std::exception& ex) {
	sLog.error ("Cannot play sound ", file, ": ", ex.what ());
	return;
    }

    // a lone sound repeats in the stream itself, without a gap
    this->m_stream->setRepeat (this->m_sound.playbackmode == "loop" && this->m_sound.sounds.size () == 1);
    this->m_state = Playing;
    this->updateStream ();
    this->m_streamId = this->getScene ().getAudioContext ().addStream (this->m_stream);
}

void CSound::play () {
    if (this->m_state == Paused && this->m_stream != nullptr) {
	this->m_stream->setPaused (false);
	this->m_state = Playing;
    } else if (this->m_state != Playing) {
	this->start ();
    }
}

void CSound::pause () {
    if (this->m_state == Playing) {
	this->m_stream->setPaused (true);
	this->m_state = Paused;
    } else if (this->m_state == Waiting) {
	this->m_state = Paused;
    }
}

void CSound::stop () {
    this->removeStream ();
    this->m_state = Stopped;
}

bool CSound::isPlaying () const { return this->m_state == Playing; }

glm::vec2 CSound::getPlace () const {
    const auto origin = this->resolveTransform (this->getObject ()).origin;
    const glm::vec2 half = glm::vec2 (this->getScene ().getWidth (), this->getScene ().getHeight ()) / 2.0f;

    // both axes in half widths, so a distance is the same in every direction
    return (glm::vec2 (origin) - half) / half.x;
}

float CSound::getGain () const {
    static const bool ignoreVolume = getenv ("LWE_NOOBJVOL") != nullptr;
    const float volume = ignoreVolume ? 1.0f : std::clamp (this->m_sound.volume->value->getFloat (), 0.0f, 1.0f);

    if (!this->m_sound.spatialization || !this->m_stream->isMono ()) {
	return volume;
    }

    const float nearest = std::max (this->m_sound.mindistance, 0.001f);
    const float distance = std::max (glm::length (this->getPlace ()), nearest);

    return volume * nearest / (nearest + std::max (this->m_sound.attenuation, 0.0f) * (distance - nearest));
}

void CSound::render () {
    if (this->m_state == Waiting && g_Time >= this->m_nextTime) {
	this->start ();
	return;
    }

    if (this->m_state != Playing) {
	return;
    }

    if (this->m_stream->isFinished ()) {
	if (this->m_sound.playbackmode == "loop") {
	    this->start ();
	} else if (this->m_sound.playbackmode == "random") {
	    const float least = std::max (this->m_sound.mintime, 0.0f);
	    std::uniform_real_distribution<float> wait (least, std::max (this->m_sound.maxtime, least));

	    this->removeStream ();
	    this->m_nextTime = g_Time + wait (this->m_random);
	    this->m_state = Waiting;
	} else {
	    this->stop ();
	}
	return;
    }

    this->updateStream ();
}

void CSound::updateStream () {
    // its own script, or one on another layer, may have changed the volume or moved it
    this->m_stream->setVolume (this->getGain ());

    if (this->m_sound.spatialization && this->m_stream->isMono ()) {
	this->m_stream->setPan (std::clamp (this->getPlace ().x, -1.0f, 1.0f));
    }
}
