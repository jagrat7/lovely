#include "WallpaperEngine/Audio/AudioStream.h"
#include "WallpaperEngine/Data/Assets/PictureDecoder.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Media/Cover.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

#include <dlfcn.h>
#include <filesystem>

// mpv and FFmpeg pull in some 200 libraries, about 25 MB per process. Most wallpapers need
// neither, so what does is in libraries of its own, opened on first use.

namespace {
void* open (const char* library) {
    // beside this library, by full path: a preloaded tool that wraps dlopen would lose the RUNPATH
    Dl_info self {};
    dladdr (reinterpret_cast<void*> (&open), &self);
    const auto path = std::filesystem::path (self.dli_fname).replace_filename (library);
    void* handle = dlopen (path.c_str (), RTLD_NOW | RTLD_LOCAL);

    if (handle == nullptr) {
	sLog.exception ("Cannot load ", library, ": ", dlerror ());
    }

    return handle;
}

template <typename Function> Function* find (void* library, const char* function) {
    void* symbol = dlsym (library, function);

    if (symbol == nullptr) {
	sLog.exception ("Cannot find ", function, ": ", dlerror ());
    }

    return reinterpret_cast<Function*> (symbol);
}
} // namespace

namespace WallpaperEngine::VideoPlayback::MPV {
GLPlayerUniquePtr createPlayer (
    RenderContext& context, const GLuint outputTexture, VideoSource source, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) {
    using Create = GLPlayer*(RenderContext&, GLuint, VideoSource&&, int64_t, int64_t, GLuint);
    // never closed: mpv's libraries start threads and can't all be unloaded
    static auto* create = find<Create> (open ("lwe-video.so"), "lweCreatePlayer");
    return GLPlayerUniquePtr (create (context, outputTexture, std::move (source), baseWidth, baseHeight, fbo));
}
} // namespace WallpaperEngine::VideoPlayback::MPV

namespace WallpaperEngine::Audio {
AudioStream* createAudioStream (AudioContext& context, const ReadStreamSharedPtr& buffer) {
    using Create = AudioStream*(AudioContext&, const ReadStreamSharedPtr&);
    static auto* create = find<Create> (open ("lwe-sound.so"), "lweCreateAudioStream");
    return create (context, buffer);
}
} // namespace WallpaperEngine::Audio

namespace WallpaperEngine::Data::Assets {
std::shared_ptr<PictureDecoder> createPictureDecoder () {
    const std::shared_ptr<void> library (open ("lwe-picture.so"), dlclose);
    auto* create = find<PictureDecoder*()> (library.get (), "lweCreatePictureDecoder");
    // the deleter holds the library, so it closes once the decoder is gone
    return { create (), [library] (PictureDecoder* decoder) { delete decoder; } };
}
} // namespace WallpaperEngine::Data::Assets

namespace WallpaperEngine::Media {
void fetch (const std::string& url, const std::filesystem::path& to, const std::stop_token& stop) {
    const std::shared_ptr<void> library (open ("lwe-picture.so"), dlclose);
    using Fetch = void (const std::string&, const std::filesystem::path&, const std::stop_token&);
    find<Fetch> (library.get (), "lweFetch") (url, to, stop);
}
} // namespace WallpaperEngine::Media
