#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <optional>

#include "WallpaperEngine/Audio/AudioContext.h"

#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Media/MediaSource.h"

#include "FBOProvider.h"
#include "WallpaperState.h"

namespace WallpaperEngine::Application {
class WallpaperApplication;
}

namespace WallpaperEngine::WebHelper {
class HelperClient;
}

namespace WallpaperEngine::Render {
namespace Helpers {
    class ContextAware;
}

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Audio;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::FileSystem;

class CWallpaper : public Helpers::ContextAware, public FBOProvider, public TypeCaster {
    friend class WallpaperEngine::Application::WallpaperApplication;

public:
    /** Information for span-mode rendering: one wallpaper across multiple viewports */
    struct SpanInfo {
	/** Bounding box of the entire span group (x, y, width, height) in global desktop coordinates */
	glm::ivec4 totalBounds;
    };

    virtual ~CWallpaper () override;

    /**
     * Performs a render pass of the wallpaper
     */
    void render (
	const glm::ivec4& viewport, const bool vflip, const glm::ivec2& globalPosition = { 0, 0 },
	const glm::ivec2& logicalSize = { 0, 0 }, const std::string& screenName = ""
    );

    /** Moves this wallpaper's own clock on; g_Time reads it while the wallpaper draws */
    void tick (float seconds);

    /**
     * Pause the renderer
     */
    virtual void setPause (bool newState);
    /**
     * A pause this long gives back what only playing needs. The picture stays, and playing again takes a moment;
     * after a shorter pause it goes on at once.
     */
    static constexpr float LONG_PAUSE_S = 10.0f;
    [[nodiscard]] bool isPaused () const { return this->m_paused; }

    virtual void setPlaybackSpeed (float speed);
    [[nodiscard]] float getPlaybackSpeed () const { return this->m_playbackSpeed; }

    /** The live audio volume (0..128 scale) */
    virtual void setAudioVolume (int volume);
    [[nodiscard]] int getAudioVolume () const { return this->m_audioVolume; }

    /** How many frames it drew, however many screens presented them */
    [[nodiscard]] uint32_t getFramesDrawn () const { return this->m_framesDrawn; }

    /** Whether the last render drew the wallpaper itself rather than the blank before it is ready */
    [[nodiscard]] virtual bool hasPicture () const { return true; }

    /** Whether the wallpaper texture carries premultiplied alpha to blend over the padding colour */
    [[nodiscard]] virtual bool hasAlpha () const { return false; }

    /**
     * @return The container to resolve files for this wallpaper
     */
    [[nodiscard]] const AssetLocator& getAssetLocator () const;

    /**
     * @return The current audio context for this wallpaper
     */
    AudioContext& getAudioContext () const;

    /**
     * @return The wallpaper state
     */
    [[nodiscard]] const WallpaperState& getState () const;

    /**
     * Sets the composed fit window; the next present pass recomputes the UVs
     */
    void setFit (const WallpaperState::Fit& fit);

    /** Brightness, contrast, saturation and hue (radians) of the next present pass */
    void setColorCorrection (const glm::vec4& cc);

    /** The color, 0xRRGGBB, around the wallpaper with a border clamp and behind see-through pixels */
    void setPadding (uint32_t color);

    /**
     * @return The scene's framebuffer
     */
    [[nodiscard]] virtual GLuint getWallpaperFramebuffer () const;
    /**
     * @return The scene's texture
     */
    [[nodiscard]] virtual GLuint getWallpaperTexture () const;
    /**
     * Searches the FBO list for the given FBO
     *
     * @param name
     * @return
     */
    [[nodiscard]] std::shared_ptr<const CFBO> findFBO (const std::string& name) const;

    /**
     * @return The main FBO of this wallpaper
     */
    [[nodiscard]] std::shared_ptr<const CFBO> getFBO () const;

    /**
     * Updates the UVs coordinates if window/screen/vflip/projection has changed
     */
    void updateUVs (const glm::ivec4& viewport, const bool vflip);

    /**
     * Updates the destination framebuffer for this wallpaper
     *
     * @param framebuffer
     */
    void setDestinationFramebuffer (GLuint framebuffer);

    /**
     * Sets span info for this wallpaper, enabling span-mode rendering
     */
    void setSpanInfo (const SpanInfo& spanInfo);

    /**
     * @return The span info if set, or nullptr
     */
    [[nodiscard]] const SpanInfo* getSpanInfo () const;

    /**
     * Marks this wallpaper as shared across a mirror group. The named screen becomes the
     * sole decode owner: only its viewport drives renderFrame(), while the other mirrored
     * viewports simply present the shared texture. This keeps independent per-monitor
     * vblanks from advancing/compositing the shared video multiple times per frame.
     */
    void setMirrorOwner (const std::string& screen);

    /**
     * @return The mirror-group decode owner screen, or empty if this is not a mirror group
     */
    [[nodiscard]] const std::string& getMirrorOwner () const;

    /**
     * @return Whether rendering for the given screen would run renderFrame() right now
     */
    [[nodiscard]] bool sceneRenderPending (const std::string& screenName) const;

    /**
     * @return The width of this wallpaper
     */
    [[nodiscard]] virtual glm::vec2 clampToCap (glm::vec2 size) const { return size; }

    [[nodiscard]] virtual int getWidth () const = 0;

    /**
     * @return The height of this wallpaper
     */
    [[nodiscard]] virtual int getHeight () const = 0;

    /**
     * Creates a new instance of CWallpaper based on the information provided by the read backgrounds
     *
     * @param wallpaper
     * @param context
     * @param audioContext
     * @param scalingMode
     *
     * @return
     */
    static std::unique_ptr<CWallpaper> fromWallpaper (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	WebHelper::HelperClient* webHelper, const WallpaperState::TextureUVsScaling& scalingMode,
	const uint32_t& clampMode
    );

protected:
    /** Gives back what only playing needs, or with false gets it again; for a long pause and its end */
    virtual void setResting (bool) { }
    /** The size the whole wallpaper has on a screen, for each time one shows it */
    virtual void notePresentedSize (const glm::ivec2&) { }

    CWallpaper (
	const Wallpaper& wallpaperData, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    /**
     * Renders a frame of the wallpaper
     */
    virtual void renderFrame (const glm::ivec4& viewport) = 0;

    /**
     * Setups OpenGL's framebuffers for ping-pong and scene rendering
     */
    void setupFramebuffers ();

    const Wallpaper& m_wallpaperData;

    [[nodiscard]] const Wallpaper& getWallpaperData () const;

    /** The FBO used for scene output */
    std::shared_ptr<const CFBO> m_sceneFBO = nullptr;
    TextureFormat m_sceneFormat = TextureFormat_ARGB8888;

    GLuint m_vaoBuffer = GL_NONE;

private:
    /** The texture used for the scene output */
    GLuint m_texCoordBuffer = GL_NONE;
    GLuint m_positionBuffer = GL_NONE;
    GLuint m_shader = GL_NONE;
    // shader variables
    GLint g_Texture0 = GL_NONE;
    GLint a_Position = GL_NONE;
    GLint a_TexCoord = GL_NONE;
    GLint g_CC = GL_NONE;
    GLint g_SrgbOut = GL_NONE;
    GLint g_Padding = GL_NONE;
    /** The framebuffer to draw the background to */
    GLuint m_destFramebuffer = GL_NONE;
    /** Sets up the shader that puts the wallpaper on a screen, for the first picture, when hasAlpha is known */
    void setupShaders ();
    /** List of FBOs registered for this wallpaper */
    std::map<std::string, std::shared_ptr<const CFBO>> m_fbos = {};
    /** Audio context that is using this wallpaper */
    AudioContext& m_audioContext;
    /** Current Wallpaper state */
    WallpaperState m_state;
    /** Span info for multi-monitor spanning (optional) */
    std::optional<SpanInfo> m_spanInfo = std::nullopt;
    /** Non-empty when this wallpaper is shared as a mirror group; holds the decode-owner screen */
    std::string m_mirrorOwner = "";
    /** Frame counter to avoid redundant renderFrame calls when shared across viewports */
    uint32_t m_lastRenderedFrame = UINT32_MAX;
    uint32_t m_framesDrawn = 0;
    glm::vec4 m_colorCorrection = { 1.0f, 1.0f, 1.0f, 0.0f };
    uint32_t m_padding = 0;
    bool m_paused = false;
    bool m_resting = false;
    /** Seconds since it was paused */
    float m_pausedFor = 0.0f;
    float m_playbackSpeed = 1.0f;
    int m_audioVolume;
    /** Seconds this wallpaper has played for, and where it was when it last drew */
    float m_time = 0.0f;
    float m_timeDrawn = 0.0f;
};
} // namespace WallpaperEngine::Render
