#pragma once

#include "MemoryStreamProtocol.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include <GL/glew.h>
#include <mpv/client.h>
#include <mpv/render.h>
#include <optional>
#include <string>
#include <variant>

namespace WallpaperEngine::VideoPlayback::MPV {
/** What decodes a video, for `status` */
struct DecoderStatus {
    /** "software", or mpv's name for the graphics card's decoder */
    std::string usingDecoder;
    /** "auto", "explicit" or "fallback" */
    std::string why;
};

/**
 * Lives in lwe-video.so, the only part linked to mpv. Everything outside it creates one with
 * createPlayer and calls it through virtual functions, so mpv is not in memory until a video plays
 */
class GLPlayer : public Helpers::ContextAware {
    friend struct MemoryStreamProtocol;

public:
    GLPlayer (
	RenderContext& context, GLuint outputTexture, const std::filesystem::path& file, int64_t baseWidth,
	int64_t baseHeight, GLuint fbo = GL_NONE
    );
    GLPlayer (
	RenderContext& context, GLuint outputTexture, MemoryStreamProtocolUniquePtr stream, int64_t baseWidth,
	int64_t baseHeight, GLuint fbo = GL_NONE
    );
    ~GLPlayer () override;

    /**
     * Increments the usage count of the player
     *
     * Directly controls playback, only started when at least one thing is using it
     * Initializes mpv if needed and starts playback
     */
    virtual void incrementUsageCount ();
    /**
     * Decrements the usage count of the player
     *
     * Directly controls playback, only stopped when nothing is using it
     * De-initializes mpv if needed; the last picture stays, and the video goes on from there
     */
    virtual void decrementUsageCount ();

    virtual void setUntimed ();
    virtual void clearUntimed ();
    virtual void setMuted ();
    virtual void clearMuted ();
    virtual void setVolume (double volume);
    /** mpv playback rate; clamped to mpv's own 0.01..100 range */
    virtual void setSpeed (double speed);
    /** Crops the video to this width over height, in place of keeping its own; set before it plays */
    virtual void setAspect (float aspect);
    virtual void setPaused ();
    virtual void clearPaused ();
    /** Paused by the wallpaper's own script, which lasts when the wallpaper itself pauses and goes on */
    virtual void setHeld (bool held);
    /** The size it is shown at, which its picture needs no more than; 0 for its own size */
    virtual void setTargetCap (int64_t width, int64_t height);
    /** Lets the decoder shrink the video, which it can only do when the size is known before it starts */
    virtual void setKnownSourceSize (int64_t width, int64_t height);

    /** Whether the video starts over at its end, as it does unless told otherwise */
    virtual void setLoop (bool loop);
    [[nodiscard]] virtual bool isLooping () const { return m_loop; }
    [[nodiscard]] virtual double getSpeed () const { return m_speed; }
    [[nodiscard]] virtual double getDuration () const;
    [[nodiscard]] virtual double getTime () const;
    virtual void setTime (double seconds);
    /** Whether it plays now: it is not paused and has not stopped at its end */
    [[nodiscard]] virtual bool isPlaying () const;
    /** Whether it reached its end since the last call */
    virtual bool takeEnded ();

    virtual void render () const;

    /** None until the video opened */
    [[nodiscard]] virtual std::optional<DecoderStatus> decoderStatus () const;
    virtual int getWidth () const;
    virtual int getHeight () const;
    /** Whether a frame of the video was drawn */
    virtual bool hasPicture () const { return this->m_hasPicture; }

private:
    void prepareGL ();
    void init ();
    void play ();
    void setSource (MemoryStreamProtocolUniquePtr source);
    void setSource (const std::filesystem::path& file);
    void stop ();
    void applyPause () const;
    [[nodiscard]] bool decodesOnProcessor () const;
    /** Starts again without CUDA, which takes 160 MB and can't decode this video */
    void releaseHardwareDecode () const;

protected:
    bool m_doWeOwnFramebuffer;
    GLuint m_outputTexture;
    GLuint m_fbo = GL_NONE;
    mutable int64_t m_width;
    mutable int64_t m_height;
    mutable int64_t m_texWidth = 0;
    mutable int64_t m_texHeight = 0;
    int64_t m_targetCapWidth = 0;
    int64_t m_targetCapHeight = 0;
    int64_t m_knownSourceWidth = 0;
    int64_t m_knownSourceHeight = 0;
    mutable int64_t m_cuvidResizeWidth = 0;
    mutable int64_t m_cuvidResizeHeight = 0;
    mutable bool m_hasPicture = false;
    mutable mpv_handle* m_handle = nullptr;
    mutable mpv_render_context* m_renderContext = nullptr;
    double m_volume = 0.0f;
    double m_speed = 1.0;
    bool m_muted = false;
    bool m_untimed = false;
    bool m_paused = false;
    bool m_held = false;
    bool m_loop = true;
    double m_lastTime = 0.0;
    bool m_wasAtEnd = false;
    std::optional<float> m_aspect;
    std::optional<std::filesystem::path> m_file;
    std::optional<MemoryStreamProtocolUniquePtr> m_stream;
    uint32_t m_usageCount = 0;
    mutable std::string m_decoder;
    /** Where the video goes on when it plays again, in seconds */
    mutable double m_position = 0.0;
    /** Whether it started and has no frame yet: drawing now would replace the last picture with black */
    mutable bool m_awaitingFrame = false;
    /** Whether its size is known since it started */
    mutable bool m_opened = false;
    mutable bool m_cudaInteropLoaded = false;
    mutable bool m_noHardwareDecode = false;
};

using GLPlayerUniquePtr = std::unique_ptr<GLPlayer>;
using GLPlayerSharedPtr = std::shared_ptr<GLPlayer>;
using VideoSource = std::variant<std::filesystem::path, MemoryStreamProtocolUniquePtr>;

/** Loads lwe-video.so on the first call */
GLPlayerUniquePtr createPlayer (
    RenderContext& context, GLuint outputTexture, VideoSource source, int64_t baseWidth, int64_t baseHeight,
    GLuint fbo = GL_NONE
);
};
