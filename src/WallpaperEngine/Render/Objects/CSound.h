#pragma once

#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

using namespace WallpaperEngine;

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
using namespace WallpaperEngine::Data::Model;

class CSound final : public Scripting::ScriptableObject {
public:
    CSound (Wallpapers::CScene& scene, const Sound& sound);
    ~CSound () override;

    void setup () override;
    void render () override;

    /** Goes on where pause left off, or starts from the beginning */
    void play ();
    void pause ();
    void stop ();
    /** Whether it plays, even when the user turned sound off */
    [[nodiscard]] bool isPlaying () const;

protected:
    void load ();
    void unload ();
    /** The object's own volume times the wallpaper's */
    [[nodiscard]] float gain () const;

private:
    std::map<int, Audio::AudioStream*> m_audioStreams = {};
    enum class State { Stopped, Playing, Paused };
    State m_state = State::Stopped;
    /** The volume the streams play at */
    float m_volume = 1.0f;

    const Sound& m_sound;
};
} // namespace WallpaperEngine::Render::Objects
