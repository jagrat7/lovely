#include "GLPlayer.h"

#include "WallpaperEngine/Application/Config.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>
#include <thread>

using namespace WallpaperEngine::VideoPlayback::MPV;

static std::pair<int64_t, int64_t>
targetSize (const int64_t videoW, const int64_t videoH, const int64_t capW, const int64_t capH) {
    if (videoW <= 0 || videoH <= 0 || capW <= 0 || capH <= 0 || (capW >= videoW && capH >= videoH)) {
	return { videoW, videoH };
    }
    const double sx = static_cast<double> (capW) / static_cast<double> (videoW);
    const double sy = static_cast<double> (capH) / static_cast<double> (videoH);
    const double scale = std::min (1.0, std::max (sx, sy));
    return { std::max<int64_t> (1, std::lround (videoW * scale)), std::max<int64_t> (1, std::lround (videoH * scale)) };
}

static bool isGifFile (const std::filesystem::path& path) {
    std::ifstream file (path, std::ios::binary);
    char header[6] = {};
    return file.read (header, sizeof (header))
	&& (std::memcmp (header, "GIF87a", 6) == 0 || std::memcmp (header, "GIF89a", 6) == 0);
}

// LWE_MPV_REALSYNC restores mpv's real ARB_sync entry points and direct rendering
static bool useRealMpvSync () {
    const char* mode = getenv ("LWE_MPV_REALSYNC");
    return mode != nullptr && *mode != '\0';
}

// nothing in mpv's render-API backend ever reaps its per-frame fences, so real sync
// objects accumulate for the life of this GL context; the stubs allocate nothing
static GLsync stubFenceSync (GLenum, GLbitfield) { return nullptr; }
static GLenum stubClientWaitSync (GLsync, GLbitfield, GLuint64) { return GL_ALREADY_SIGNALED; }
static void stubDeleteSync (GLsync) { }

static void* get_proc_address (void* ctx, const char* name) {
    if (!useRealMpvSync ()) {
	if (strcmp (name, "glFenceSync") == 0) {
	    return reinterpret_cast<void*> (&stubFenceSync);
	}
	if (strcmp (name, "glClientWaitSync") == 0) {
	    return reinterpret_cast<void*> (&stubClientWaitSync);
	}
	if (strcmp (name, "glDeleteSync") == 0) {
	    return reinterpret_cast<void*> (&stubDeleteSync);
	}
    }
    return static_cast<GLPlayer*> (ctx)->getContext ().getDriver ().getProcAddress (name);
}

GLPlayer::GLPlayer (
    RenderContext& context, GLuint outputTexture, const std::filesystem::path& file, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) :
    ContextAware (context), m_outputTexture (outputTexture), m_width (baseWidth), m_height (baseHeight),
    m_texWidth (baseWidth), m_texHeight (baseHeight) {
    this->m_fbo = fbo;
    this->m_doWeOwnFramebuffer = this->m_fbo == GL_NONE;

    this->prepareGL ();
    this->setSource (file);
}

GLPlayer::GLPlayer (
    RenderContext& context, const GLuint outputTexture, MemoryStreamProtocolUniquePtr stream, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) :
    ContextAware (context), m_outputTexture (outputTexture), m_width (baseWidth), m_height (baseHeight),
    m_texWidth (baseWidth), m_texHeight (baseHeight) {
    this->m_fbo = fbo;
    this->m_doWeOwnFramebuffer = this->m_fbo == GL_NONE;

    this->prepareGL ();
    this->setSource (std::move (stream));
}

GLPlayer::~GLPlayer () {
    // clean up any kept resources
    this->stop ();

    // only clean up framebuffer if we own it
    if (this->m_doWeOwnFramebuffer) {
	// free gl resources too
	glDeleteFramebuffers (1, &this->m_fbo);
    }
}

void GLPlayer::incrementUsageCount () {
    this->m_usageCount++;

    if (this->m_usageCount == 1) {
	this->play ();
    }
}

void GLPlayer::decrementUsageCount () {
    if (this->m_usageCount == 0) {
	sLog.exception ("GLPlayer usage count would underflow");
    }

    this->m_usageCount--;

    if (this->m_usageCount == 0) {
	this->stop ();
    }
}

void GLPlayer::setUntimed () {
    if (this->m_handle) {
	sLog.exception ("Cannot set untimed mode after playback has started");
    }

    this->m_untimed = true;
}

void GLPlayer::clearUntimed () {
    if (this->m_handle) {
	sLog.exception ("Cannot set untimed mode after playback has started");
    }

    this->m_untimed = false;
}

void GLPlayer::setMuted () {
    this->m_muted = true;

    if (this->m_handle) {
	mpv_set_property_string (this->m_handle, "mute", "yes");
    }
}

void GLPlayer::clearMuted () {
    this->m_muted = false;

    if (this->m_handle) {
	mpv_set_property_string (this->m_handle, "mute", "no");
    }
}

void GLPlayer::setVolume (double volume) {
    this->m_volume = volume;

    if (this->m_handle) {
	mpv_set_property (this->m_handle, "volume", MPV_FORMAT_DOUBLE, &this->m_volume);
    }
}

void GLPlayer::setSpeed (const double speed) {
    // mpv's own documented range; 0 is not a valid rate - pausing is a separate fact
    this->m_speed = std::clamp (speed, 0.01, 100.0);
    if (this->m_handle != nullptr) {
	mpv_set_property (this->m_handle, "speed", MPV_FORMAT_DOUBLE, &this->m_speed);
    }
}

void GLPlayer::setPaused () {
    this->m_paused = true;
    this->applyPause ();
}

void GLPlayer::clearPaused () {
    this->m_paused = false;
    this->applyPause ();
}

void GLPlayer::setHeld (const bool held) {
    this->m_held = held;
    this->applyPause ();
}

void GLPlayer::applyPause () const {
    if (this->m_handle != nullptr) {
	mpv_set_property_string (this->m_handle, "pause", this->m_paused || this->m_held ? "yes" : "no");
    }
}

void GLPlayer::setTargetCap (const int64_t width, const int64_t height) {
    this->m_targetCapWidth = std::max<int64_t> (0, width);
    this->m_targetCapHeight = std::max<int64_t> (0, height);
    if (this->m_handle != nullptr && this->m_cuvidResizeWidth > 0
	&& (this->m_targetCapWidth == 0 || this->m_targetCapHeight == 0
	    || this->m_targetCapWidth > this->m_cuvidResizeWidth
	    || this->m_targetCapHeight > this->m_cuvidResizeHeight)) {
	// at its full size from now on: one that keeps growing would start again and again
	this->m_knownSourceWidth = this->m_knownSourceHeight = 0;
	this->stop ();
	this->play ();
    }
}

void GLPlayer::setKnownSourceSize (const int64_t width, const int64_t height) {
    this->m_knownSourceWidth = std::max<int64_t> (0, width);
    this->m_knownSourceHeight = std::max<int64_t> (0, height);
}

void GLPlayer::render () const {
    // rendering should only happen if the texture is in use
    if (this->m_handle == nullptr) {
	return;
    }

    bool resized = false;

    // read all the events available
    while (true) {
	const mpv_event* event = mpv_wait_event (this->m_handle, 0);

	if (event == nullptr || event->event_id == MPV_EVENT_NONE) {
	    break;
	}

	if (event->event_id == MPV_EVENT_LOG_MESSAGE) {
	    const auto& message = *static_cast<const mpv_event_log_message*> (event->data);
	    std::string_view text = message.text;
	    text.remove_suffix (text.ends_with ('\n') ? 1 : 0);

	    if (message.log_level <= MPV_LOG_LEVEL_WARN) {
		sLog.error ("mpv ", message.prefix, ": ", text);
	    } else {
		sLog.out ("mpv ", message.prefix, ": ", text);
	    }
	    continue;
	}

	if (event->event_id == MPV_EVENT_PROPERTY_CHANGE && event->reply_userdata == 1) {
	    const auto& property = *static_cast<const mpv_event_property*> (event->data);
	    if (property.format == MPV_FORMAT_STRING) {
		const std::string_view decoder = *static_cast<char**> (property.data);
		if (!decoder.empty () && decoder != this->m_decoder) {
		    this->m_decoder = decoder;
		    const auto status = this->decoderStatus ();
		    sLog.out ("Video decoding: ", status->usingDecoder, " (", status->why, ")");
		}
	    }
	    continue;
	}

	if (event->event_id != MPV_EVENT_VIDEO_RECONFIG) {
	    continue;
	}

	int64_t width, height;

	if (mpv_get_property (this->m_handle, "dwidth", MPV_FORMAT_INT64, &width) < 0) {
	    continue;
	}

	if (mpv_get_property (this->m_handle, "dheight", MPV_FORMAT_INT64, &height) < 0) {
	    continue;
	}

	if (width <= 0 || height <= 0) {
	    continue;
	}

	this->m_opened = true;
	if (this->m_aspect.has_value () && width > 0 && height > 0) {
	    const auto own = static_cast<float> (width) / static_cast<float> (height);
	    if (own > *this->m_aspect) {
		width = std::max<int64_t> (1, std::lround (height * *this->m_aspect));
	    } else {
		height = std::max<int64_t> (1, std::lround (width / *this->m_aspect));
	    }
	}

	this->m_width = width;
	this->m_height = height;
    }

    if (this->m_awaitingFrame) {
	if (!this->m_opened || (mpv_render_context_update (this->m_renderContext) & MPV_RENDER_UPDATE_FRAME) == 0) {
	    return;
	}
	if (this->m_cudaInteropLoaded && this->decodesOnProcessor ()) {
	    this->releaseHardwareDecode ();
	    return;
	}
	this->m_awaitingFrame = false;
	this->m_hasPicture = true;
	// or the video would loop to where it went on, not to its start
	mpv_set_property_string (this->m_handle, "start", "none");
    } else if (this->m_cudaInteropLoaded && this->m_decoder == "no" && this->decodesOnProcessor ()) {
	this->releaseHardwareDecode ();
	return;
    }

    const auto [texW, texH]
	= targetSize (this->m_width, this->m_height, this->m_targetCapWidth, this->m_targetCapHeight);
    if (texW <= 0 || texH <= 0) {
	return;
    }
    if (texW != this->m_texWidth || texH != this->m_texHeight) {
	this->m_texWidth = texW;
	this->m_texHeight = texH;
	resized = true;
	glBindTexture (GL_TEXTURE_2D, this->m_outputTexture);
	glTexImage2D (
	    GL_TEXTURE_2D, 0, GL_RGBA8, this->m_texWidth, this->m_texHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr
	);
    }

    // render the next
    glViewport (0, 0, this->m_texWidth, this->m_texHeight);

    mpv_opengl_fbo fbo { static_cast<int> (this->m_fbo), static_cast<int> (this->m_texWidth),
			 static_cast<int> (this->m_texHeight), GL_RGBA8 };

    // no need to flip as it'll be handled by the wallpaper rendering code
    int flip_y = 0;

    // mpv would sleep here until the frame is due, and every screen of the engine with it: a 30 fps video held them all
    // to 30 fps. video-timing-offset gives the frame out when it is due instead.
    int block = 0;

    mpv_render_param params[] = { { MPV_RENDER_PARAM_OPENGL_FBO, &fbo },
				  { MPV_RENDER_PARAM_FLIP_Y, &flip_y },
				  { MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block },
				  { MPV_RENDER_PARAM_INVALID, nullptr } };

    glColorMask (true, true, true, true);
    mpv_render_context_render (this->m_renderContext, params);

    // mpv compiled its shaders for the new size in that call; the driver keeps 6 MB ready for more
    if (resized && glReleaseShaderCompiler != nullptr) {
	glReleaseShaderCompiler ();
    }
}

std::optional<DecoderStatus> GLPlayer::decoderStatus () const {
    if (this->m_decoder.empty ()) {
	return std::nullopt;
    }
    const auto& hwdec = Application::Config::get ().hwdec;
    const bool software = this->m_decoder == "no";
    const bool fallback = software && hwdec.value != "no";
    const char* reason = hwdec.source == "default" ? "auto" : "explicit";
    return DecoderStatus { software ? "software" : this->m_decoder, fallback ? "fallback" : reason };
}

int GLPlayer::getWidth () const { return this->m_width; }
int GLPlayer::getHeight () const { return this->m_height; }

void GLPlayer::prepareGL () {
    if (!this->m_doWeOwnFramebuffer || this->m_fbo != GL_NONE) {
	return;
    }

    glGenFramebuffers (1, &this->m_fbo);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_fbo);
    glBindTexture (GL_TEXTURE_2D, this->m_outputTexture);
    // reset texture's contents
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, this->m_width, this->m_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    constexpr GLenum drawBuffers[1] = { GL_COLOR_ATTACHMENT0 };
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_outputTexture, 0);
    glDrawBuffers (1, drawBuffers);

    // ensure first framebuffer is okay
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	glDeleteFramebuffers (1, &this->m_fbo);
	sLog.exception ("Framebuffers are not properly set");
    }

    glColorMask (true, true, true, true);
    GLfloat previousClearColor[4] = {};
    glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT);
    glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);
}

namespace {
double readNumber (mpv_handle* handle, const char* name) {
    double value = 0.0;
    return handle != nullptr && mpv_get_property (handle, name, MPV_FORMAT_DOUBLE, &value) >= 0 ? value : 0.0;
}
bool atEnd (mpv_handle* handle) {
    int reached = 0;
    return handle != nullptr && mpv_get_property (handle, "eof-reached", MPV_FORMAT_FLAG, &reached) >= 0 && reached;
}
} // namespace

void GLPlayer::setLoop (const bool loop) {
    this->m_loop = loop;
    if (this->m_handle != nullptr) {
	mpv_set_property_string (this->m_handle, "loop", loop ? "inf" : "no");
    }
}

double GLPlayer::getDuration () const { return readNumber (this->m_handle, "duration"); }

double GLPlayer::getTime () const { return readNumber (this->m_handle, "time-pos"); }

void GLPlayer::setTime (const double seconds) {
    if (this->m_handle == nullptr) {
	return;
    }
    const std::string target = std::to_string (std::max (0.0, seconds));
    const char* command[] = { "seek", target.c_str (), "absolute+exact", nullptr };
    mpv_command_async (this->m_handle, 0, command);
    this->m_lastTime = 0.0;
    this->m_wasAtEnd = false;
}

bool GLPlayer::isPlaying () const {
    return this->m_handle != nullptr && !this->m_paused && !this->m_held && !atEnd (this->m_handle);
}

bool GLPlayer::takeEnded () {
    const double now = this->getTime ();
    const bool end = atEnd (this->m_handle);
    // A loop starts over without saying so: near the end before, and near the start now
    const bool wrapped = this->m_loop && now<this->m_lastTime&& this->m_lastTime> this->getDuration () * 0.5;
    const bool ended = wrapped || (end && !this->m_wasAtEnd);
    this->m_lastTime = now;
    this->m_wasAtEnd = end;
    return ended;
}

void GLPlayer::init () {
    this->m_handle = mpv_create ();

    if (this->m_handle == nullptr) {
	sLog.exception ("Cannot create mpv context for video texture");
    }

    // setup mpv options for playback
    // not through its "terminal" option: with that, mpv before 0.42 resets SIGTERM and SIGINT when a player ends,
    // so the engine would no longer quit cleanly after its first video
#if NDEBUG
    mpv_request_log_messages (this->m_handle, "info");
#else
    mpv_request_log_messages (this->m_handle, "v");
#endif
    mpv_set_option_string (this->m_handle, "input-cursor", "no");
    mpv_set_option_string (this->m_handle, "cursor-autohide", "no");
    mpv_set_option_string (this->m_handle, "config", "no");
    mpv_set_option_string (this->m_handle, "fbo-format", "rgba8");
    mpv_set_option_string (this->m_handle, "vo", "libmpv");
    mpv_set_option_string (this->m_handle, "profile", "fast");
    // by default frames come 50 ms early, for render to wait out; it doesn't
    mpv_set_option_string (this->m_handle, "video-timing-offset", "0");
    if (this->m_aspect.has_value ()) {
	mpv_set_option_string (this->m_handle, "panscan", "1.0");
    }
    mpv_set_option_string (this->m_handle, "untimed", this->m_untimed ? "yes" : "no");
    // looping local files need no deep read-ahead; the default ~200MB demuxer cache
    // is pure RAM cost and heap churn here. Override with LWE_MPV_DEMUX_MB.
    const char* demuxMode = getenv ("LWE_MPV_DEMUX_MB");
    int demuxMB = 48;
    if (demuxMode != nullptr && *demuxMode != '\0') {
	const int parsed = atoi (demuxMode);
	if (parsed > 0) {
	    demuxMB = parsed;
	} else {
	    sLog.error ("LWE_MPV_DEMUX_MB is not a positive number, using ", demuxMB);
	}
    }
    const std::string demuxMax = std::to_string (demuxMB) + "MiB";
    mpv_set_option_string (this->m_handle, "demuxer-max-bytes", demuxMax.c_str ());
    mpv_set_option_string (this->m_handle, "demuxer-max-back-bytes", "16MiB");
    // lavc thread pool defaults to core count; each thread holds in-flight frames.
    // Override with LWE_MPV_THREADS.
    const char* thrMode = getenv ("LWE_MPV_THREADS");
    const unsigned cores = std::thread::hardware_concurrency ();
    const unsigned defThreads = std::max (1u, std::min (4u, cores > 0 ? cores : 4u));
    const std::string threads = (thrMode && *thrMode) ? thrMode : std::to_string (defThreads);
    mpv_set_option_string (this->m_handle, "vd-lavc-threads", threads.c_str ());
    // stubbed fences cannot pace host-mapped PBO reuse, so direct rendering must stay
    // off whenever the stubs are active; both flip together on LWE_MPV_REALSYNC
    mpv_set_option_string (this->m_handle, "vd-lavc-dr", useRealMpvSync () ? "auto" : "no");

    std::string hwdec = this->m_noHardwareDecode ? "no" : Application::Config::get ().hwdec.value;

    if (hwdec == "auto") {
	// Both of FFmpeg's ways into NVDEC decode the same pictures. For "cuda" mpv doesn't allocate a set of them that
	// it never uses, 100 MB for a 4K video, but mpv 0.42 can't open it and goes on to "nvdec".
	// mpv's own auto also tries decoders that copy every frame back, which costs more than the CPU decoding it
	const auto* vendor = reinterpret_cast<const char*> (glGetString (GL_VENDOR));
	const bool nvidia = vendor != nullptr && std::string_view (vendor).starts_with ("NVIDIA");
	hwdec = this->getContext ().softwareGL () ? "no" : nvidia ? "cuda,nvdec" : "vaapi";
    }

    // By default mpv prepares for every decoder there is. That starts CUDA on any computer that has it, even to decode
    // on the CPU, and for NVDEC it starts it twice: NVIDIA's VA-API driver uses it too. Each time takes 160 MB.
    const bool nvdec = hwdec == "cuda,nvdec" || hwdec == "cuda" || hwdec == "nvdec";
    this->m_cudaInteropLoaded = nvdec;
    if (hwdec == "no" || hwdec == "vaapi" || nvdec) {
	mpv_set_option_string (this->m_handle, "gpu-hwdec-interop", nvdec ? "cuda" : hwdec.c_str ());
    }

    // every thread that feeds the graphics card's decoder keeps a frame of its own; mpv before 0.41 has one and no
    // such option
    mpv_set_option_string (this->m_handle, "hwdec-threads", "1");

    this->m_cuvidResizeWidth = 0;
    this->m_cuvidResizeHeight = 0;
    if (nvdec) {
	// mpv shows NVDEC's own output pictures, so there must be one for every frame that is decoded, and allocates
	// yet another set that it doesn't use. Without this flag FFmpeg copies each picture to that set, and NVDEC
	// needs a single output picture.
	std::string lavcOpts = "hwaccel_flags=-unsafe_output";
	// mpv < 2.4 opens FFmpeg's *_cuvid decoder, whose hardware scaler shrinks decoded output surfaces in place
	if (mpv_client_api_version () < MPV_MAKE_VERSION (2, 4) && this->m_knownSourceWidth > 0
	    && this->m_knownSourceHeight > 0 && this->m_targetCapWidth > 0 && this->m_targetCapHeight > 0) {
	    auto [rw, rh] = targetSize (
		this->m_knownSourceWidth, this->m_knownSourceHeight, this->m_targetCapWidth, this->m_targetCapHeight
	    );
	    rw = (rw + 1) & ~int64_t { 1 };
	    rh = (rh + 1) & ~int64_t { 1 };
	    if (rw >= 16 && rh >= 16 && (rw < this->m_knownSourceWidth || rh < this->m_knownSourceHeight)) {
		this->m_cuvidResizeWidth = rw;
		this->m_cuvidResizeHeight = rh;
		lavcOpts += std::format (",resize={}x{}", rw, rh);
	    }
	}
	mpv_set_option_string (this->m_handle, "vd-lavc-o", lavcOpts.c_str ());
    }

    if (mpv_initialize (this->m_handle) < 0) {
	sLog.exception ("Could not initialize mpv context");
    }
    mpv_observe_property (this->m_handle, 1, "hwdec-current", MPV_FORMAT_STRING);

    mpv_set_property_string (this->m_handle, "hwdec", hwdec.c_str ());
    // each spare frame costs graphics memory (mpv's default is 6). NVDEC's pictures are copied as soon as they are
    // decoded, so its pool only has to hold what decoding itself needs, and 1 gives it what FFmpeg would. Ignored
    // under software decode. Override with LWE_MPV_EXTRA_FRAMES.
    const char* efMode = getenv ("LWE_MPV_EXTRA_FRAMES");
    const char* spareFrames = efMode && *efMode ? efMode : nvdec ? "1" : "2";
    mpv_set_property_string (this->m_handle, "hwdec-extra-frames", spareFrames);
    // Kept open at its end, so a video that doesn't loop holds its last frame
    mpv_set_property_string (this->m_handle, "keep-open", "yes");
    mpv_set_property_string (this->m_handle, "keep-open-pause", "no");
    mpv_set_property_string (this->m_handle, "loop", this->m_loop ? "inf" : "no");
    mpv_set_property (this->m_handle, "volume", MPV_FORMAT_DOUBLE, &this->m_volume);
    // playback rate set before init (a set-speed may have landed pre-creation)
    mpv_set_property (this->m_handle, "speed", MPV_FORMAT_DOUBLE, &this->m_speed);

    // initialize gl context for mpv
    mpv_opengl_init_params gl_init_params { get_proc_address, this };
    mpv_render_param params[] = { { MPV_RENDER_PARAM_API_TYPE, const_cast<char*> (MPV_RENDER_API_TYPE_OPENGL) },
				  { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init_params },
				  this->getContext ().getDriver ().mpvDisplay (),
				  { MPV_RENDER_PARAM_INVALID, nullptr } };

    if (mpv_render_context_create (&this->m_renderContext, this->m_handle, params) < 0) {
	sLog.exception ("Failed to initialize MPV's GL context");
    }

    // mute the video if required
    mpv_set_property_string (this->m_handle, "mute", this->m_muted ? "yes" : "no");
    // ensure play/pause status is respected too
    this->applyPause ();
}

void GLPlayer::setAspect (const float aspect) { this->m_aspect = aspect; }

void GLPlayer::setSource (const std::filesystem::path& file) {
    this->m_file = file;
    this->m_noHardwareDecode = isGifFile (file);
}

void GLPlayer::setSource (MemoryStreamProtocolUniquePtr source) { this->m_stream = std::move (source); }

void GLPlayer::play () {
    if (this->m_handle != nullptr) {
	sLog.exception ("Cannot play the same GLPlayer twice");
    }

    if (!this->m_file.has_value () && !this->m_stream.has_value ()) {
	sLog.exception ("Cannot play a GLPlayer without a source");
    }

    this->init ();
    this->m_awaitingFrame = true;
    this->m_opened = false;

    if (this->m_position > 0.0) {
	mpv_set_property_string (this->m_handle, "start", std::format ("{:.6f}", this->m_position).c_str ());
    }

    if (this->m_file.has_value ()) {
	// build the path to the video file
	const char* command[] = { "loadfile", this->m_file.value ().c_str (), nullptr };

	if (mpv_command (this->m_handle, command) < 0) {
	    sLog.exception ("Cannot load video to play");
	}
    } else if (this->m_stream) {
	this->m_stream.value ()->registerReadCallback (this->m_handle);

	// start playing the video
	const char* command[] = { "loadfile", "buffer://", nullptr };

	if (mpv_command (this->m_handle, command) < 0) {
	    sLog.exception ("Cannot load video texture to play");
	}
    }
}

bool GLPlayer::decodesOnProcessor () const {
    // asked now, as the last event about it can be from before the decoder was ready
    char* active = mpv_get_property_string (this->m_handle, "hwdec-current");
    const bool software = active != nullptr && std::string_view (active) == "no";
    mpv_free (active);
    return software;
}

void GLPlayer::releaseHardwareDecode () const {
    this->m_noHardwareDecode = true;
    auto* self = const_cast<GLPlayer*> (this);
    self->stop ();
    self->play ();
}

void GLPlayer::stop () {
    // clean up mpv and get it ready to start again at some point, where it was
    if (this->m_handle && !this->m_awaitingFrame) {
	mpv_get_property (this->m_handle, "time-pos", MPV_FORMAT_DOUBLE, &this->m_position);
    }

    if (this->m_renderContext) {
	mpv_render_context_free (this->m_renderContext);
	this->m_renderContext = nullptr;
    }

    if (this->m_handle) {
	mpv_terminate_destroy (this->m_handle);
	this->m_handle = nullptr;
    }

    this->m_cudaInteropLoaded = false;
    this->m_cuvidResizeWidth = 0;
    this->m_cuvidResizeHeight = 0;
}

extern "C" GLPlayer* lweCreatePlayer (
    RenderContext& context, const GLuint outputTexture, VideoSource&& source, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) {
    return std::visit (
	[&] (auto& from) {
	    return new GLPlayer (context, outputTexture, std::move (from), baseWidth, baseHeight, fbo);
	},
	source
    );
}
