#pragma once

#include <random>

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

using namespace WallpaperEngine;

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

/**
 * A sound layer: plays one of its files at a time, picked at random. Looping it plays another as one
 * ends, random mode waits between two, and single mode plays once.
 */
class CSound final : public Scripting::ScriptableObject {
public:
    CSound (Wallpapers::CScene& scene, const Sound& sound);
    ~CSound () override;

    void render () override;

    /** Goes on where pause() left off, or starts another sound */
    void play ();
    void pause ();
    void stop ();
    [[nodiscard]] bool isPlaying () const;

private:
    enum State { Stopped, Paused, Playing, Waiting };

    /** Plays one of the files from its start */
    void start ();
    void removeStream ();
    void updateStream ();
    [[nodiscard]] float getGain () const;
    /** Where the layer is, with the middle of the canvas at 0 and its sides at -1 and 1 */
    [[nodiscard]] glm::vec2 getPlace () const;

    const Sound& m_sound;
    State m_state = Stopped;
    Audio::AudioStream* m_stream = nullptr;
    int m_streamId = 0;
    /** When random mode plays the next sound, on the scene's clock */
    float m_nextTime = 0.0f;
    std::mt19937 m_random;
};
} // namespace WallpaperEngine::Render::Objects
