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

protected:
    void load ();
    /** The object's own volume times the wallpaper's */
    [[nodiscard]] float gain () const;

private:
    std::map<int, Audio::AudioStream*> m_audioStreams = {};
    /** The volume the streams play at */
    float m_volume = 1.0f;

    const Sound& m_sound;
};
} // namespace WallpaperEngine::Render::Objects
