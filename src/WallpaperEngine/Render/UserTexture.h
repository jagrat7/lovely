#pragma once

#include <functional>
#include <memory>

#include "Helpers/ContextAware.h"
#include "TextureProvider.h"
#include "WallpaperEngine/VideoPlayback/MPV/GLPlayer.h"

namespace WallpaperEngine::Render {
/**
 * The picture or video a user picked in the wallpaper's settings. While none is picked it is not
 * ready, and the pass draws the texture the wallpaper came with instead.
 */
class UserTexture final : public TextureProvider, public Helpers::ContextAware {
public:
    UserTexture (RenderContext& context, Data::Model::PropertySharedPtr property, float aspect);
    ~UserTexture () override;
    UserTexture (const UserTexture&) = delete;
    UserTexture& operator= (const UserTexture&) = delete;

    [[nodiscard]] bool shows (const Data::Model::PropertySharedPtr& property, float aspect) const;

    [[nodiscard]] bool belongsTo (const Data::Model::Project& project) const;

    [[nodiscard]] GLuint getTextureID (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getTextureWidth (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getTextureHeight (uint32_t imageIndex) const override;
    [[nodiscard]] uint32_t getRealWidth () const override;
    [[nodiscard]] uint32_t getRealHeight () const override;
    [[nodiscard]] TextureFormat getFormat () const override;
    [[nodiscard]] uint32_t getFlags () const override;
    [[nodiscard]] const std::vector<FrameSharedPtr>& getFrames () const override;
    [[nodiscard]] const glm::vec4* getResolution () const override;
    [[nodiscard]] bool isAnimated () const override;
    [[nodiscard]] uint32_t getSpritesheetCols () const override;
    [[nodiscard]] uint32_t getSpritesheetRows () const override;
    [[nodiscard]] uint32_t getSpritesheetFrames () const override;
    [[nodiscard]] float getSpritesheetDuration () const override;
    [[nodiscard]] bool isReady () const override;

    void incrementUsageCount () const override;
    void decrementUsageCount () const override;
    void setPaused (bool paused) const override;
    /** Closes a video that isn't shown, or with false goes on where it was; its last picture stays */
    void setResting (bool resting) const;
    /** Loads another file when the user picked one, and draws a video's next frame */
    void update () const override;

private:
    void load () const;
    void setSize (uint32_t width, uint32_t height) const;

    Data::Model::PropertySharedPtr m_property;
    float m_aspect;
    std::function<void ()> m_unlisten;
    std::vector<FrameSharedPtr> m_frames;
    mutable bool m_changed = true;
    mutable glm::vec4 m_resolution { 0.0f };
    mutable bool m_paused = false;
    mutable bool m_resting = false;
    mutable VideoPlayback::MPV::GLPlayerUniquePtr m_player;
    GLuint m_textureID = GL_NONE;
};
}
