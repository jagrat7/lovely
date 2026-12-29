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
	    = Audio::createAudioStream (this->getScene ().getAudioContext (), this->getAssetLocator ().read (cur));

	stream->setRepeat (this->m_sound.playbackmode.has_value () && this->m_sound.playbackmode == "loop");
	stream->setVolume (m_volume = this->gain ());

	// add the stream to the context so it can be played
	this->m_audioStreams.insert_or_assign (this->getScene ().getAudioContext ().addStream (stream), stream);
    }
}

float CSound::gain () const {
    static const bool noObjVol = getenv ("LWE_NOOBJVOL") != nullptr;
    const float authored = noObjVol ? 1.0f : std::clamp (m_sound.volume->value->getFloat (), 0.0f, 1.0f);
    return authored * static_cast<float> (this->getScene ().getAudioVolume ()) / SDL_MIX_MAXVOLUME;
}

void CSound::render () {
    // Its own script, one on another layer or the wallpaper's volume may have changed it
    if (const float volume = this->gain (); volume != m_volume) {
	m_volume = volume;
	for (const auto& [id, stream] : m_audioStreams) {
	    stream->setVolume (volume);
	}
    }
}
