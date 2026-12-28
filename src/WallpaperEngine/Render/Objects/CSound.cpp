#include <algorithm>

#include <SDL.h>

#include "CSound.h"

#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Render::Objects;

CSound::CSound (Wallpapers::CScene& scene, const Sound& sound) :
    CObject (scene, sound), ScriptableObject (scene, sound), m_sound (sound) {
    this->registerProperty ("volume", *sound.volume->value);
}

void CSound::setup () {
    if (this->getContext ().getApp ().getContext ().settings.audio.enabled) {
	this->load ();
    }
}

CSound::~CSound () {
    // free all the sound buffers and streams
    for (const auto& stream : this->m_audioStreams) {
	this->getScene ().getAudioContext ().removeStream (stream.first);
	delete stream.second;
    }

    this->m_audioStreams.clear ();
}

void CSound::load () {
    for (const auto& cur : this->m_sound.sounds) {
	auto stream
	    = new Audio::AudioStream (this->getScene ().getAudioContext (), this->getAssetLocator ().read (cur));

	stream->setRepeat (this->m_sound.playbackmode.has_value () && this->m_sound.playbackmode == "loop");
	static const bool noObjVol = getenv ("LWE_NOOBJVOL") != nullptr;
	const float authoredVol = m_volume = std::clamp (this->m_sound.volume->value->getFloat (), 0.0f, 1.0f);
	stream->setVolume (noObjVol ? 1.0f : authoredVol);

	// add the stream to the context so it can be played
	this->m_audioStreams.insert_or_assign (this->getScene ().getAudioContext ().addStream (stream), stream);
    }
}

void CSound::render () {
    static const bool disabled = getenv ("LWE_NOOBJVOL") != nullptr;
    const float volume = std::clamp (m_sound.volume->value->getFloat (), 0.0f, 1.0f);
    // Its own script or one on another layer may have changed it
    if (!disabled && volume != m_volume) {
	m_volume = volume;
	for (const auto& [id, stream] : m_audioStreams) {
	    stream->setVolume (volume);
	}
    }
}
