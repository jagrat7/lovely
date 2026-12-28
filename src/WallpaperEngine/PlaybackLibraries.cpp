#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

#include <dlfcn.h>
#include <filesystem>

// mpv and ffmpeg pull in some 200 libraries, about 25 MB per process. Most wallpapers play
// neither video nor sound, so each player is a library of its own, opened on first use.

namespace {
void* load (const char* library, const char* function) {
    // beside this library, by full path: a preloaded tool that wraps dlopen would lose the RUNPATH
    Dl_info self {};
    dladdr (reinterpret_cast<void*> (&load), &self);
    const auto path = std::filesystem::path (self.dli_fname).replace_filename (library);
    // never closed: some of the 200 can't be
    void* handle = dlopen (path.c_str (), RTLD_NOW | RTLD_LOCAL);
    void* symbol = handle != nullptr ? dlsym (handle, function) : nullptr;

    if (symbol == nullptr) {
	sLog.exception ("Cannot load ", library, ": ", dlerror ());
    }

    return symbol;
}
} // namespace

namespace WallpaperEngine::VideoPlayback::MPV {
GLPlayerUniquePtr createPlayer (
    RenderContext& context, const GLuint outputTexture, VideoSource source, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) {
    using Create = GLPlayer*(RenderContext&, GLuint, VideoSource&&, int64_t, int64_t, GLuint);
    static auto* create = reinterpret_cast<Create*> (load ("lwe-video.so", "lweCreatePlayer"));
    return GLPlayerUniquePtr (create (context, outputTexture, std::move (source), baseWidth, baseHeight, fbo));
}
} // namespace WallpaperEngine::VideoPlayback::MPV

namespace WallpaperEngine::Audio {
AudioStream* createAudioStream (AudioContext& context, const ReadStreamSharedPtr& buffer) {
    using Create = AudioStream*(AudioContext&, const ReadStreamSharedPtr&);
    static auto* create = reinterpret_cast<Create*> (load ("lwe-sound.so", "lweCreateAudioStream"));
    return create (context, buffer);
}
} // namespace WallpaperEngine::Audio
