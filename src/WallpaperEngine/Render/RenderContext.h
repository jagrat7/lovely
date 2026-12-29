#pragma once

#include <glm/vec4.hpp>
#include <memory>
#include <vector>

#include "TextureCache.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"
#include "WallpaperEngine/Render/Drivers/Output/Output.h"
#include "WallpaperEngine/Render/Drivers/Output/OutputViewport.h"
#include "WallpaperEngine/Render/Drivers/VideoDriver.h"

namespace WallpaperEngine {
namespace Application {
    class WallpaperApplication;
}
namespace Media {
    class MediaSource;
}

namespace Render {
    namespace Drivers {
	class VideoDriver;

	namespace Output {
	    class Output;
	    class OutputViewport;
	} // namespace Output
    } // namespace Drivers

    class CWallpaper;
    class TextureCache;

    class RenderContext {
    public:
	RenderContext (Drivers::VideoDriver& driver, WallpaperApplication& app, Media::MediaSource& mediaSource);

	void render (Drivers::Output::OutputViewport* viewport);
	/** drop sole-owner texture cache entries; see TextureCache::evictUnused. Needs a current GL context */
	size_t evictUnusedTextures ();
	/** frees what compiling shaders left behind, for once a wallpaper is built. Needs a current GL context */
	void releaseShaderCompilers ();
	/** makes the texture cache, once an output is current */
	void startGL ();
	/** frees what is left of OpenGL once no wallpaper uses it, for a context that is about to go */
	void releaseGL ();
	/** what draws, for `status`; null while nothing uses OpenGL */
	[[nodiscard]] nlohmann::json graphics () const;
	/** whether OpenGL runs on the CPU, for want of a graphics card or its driver */
	[[nodiscard]] bool softwareGL () const;
	[[nodiscard]] bool usesGL () const { return this->m_textureCache != nullptr; }
	[[nodiscard]] Input::InputContext& getInputContext () const;
	[[nodiscard]] const WallpaperApplication& getApp () const;
	[[nodiscard]] const Drivers::VideoDriver& getDriver () const;
	[[nodiscard]] const Drivers::Output::Output& getOutput () const;
	/** A texture of the given wallpaper; two wallpapers may use one name for different files */
	[[nodiscard]] std::shared_ptr<const TextureProvider>
	resolveTexture (const Data::Model::Project& project, const std::string& name) const;
	[[nodiscard]] TextureCache& getTextureCache () const;
	[[nodiscard]] Media::MediaSource& getMediaSource () const;

    private:
	/** Video driver in use */
	Drivers::VideoDriver& m_driver;
	/** App that holds the render context */
	WallpaperApplication& m_app;
	/** Source for the media playback information */
	Media::MediaSource& m_mediaSource;
	/** Texture cache for the render; none while nothing uses OpenGL */
	std::unique_ptr<TextureCache> m_textureCache = nullptr;
	/** The name OpenGL gives what it draws with */
	std::string m_renderer;
    };
} // namespace Render
} // namespace WallpaperEngine
