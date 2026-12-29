#include <iostream>

#include <GL/glew.h>

#include "CWallpaper.h"
#include "OverlayLabel.h"
#include "RenderContext.h"
#include "Shaders/GLSLContext.h"

#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Profiling.h"

namespace WallpaperEngine::Render {
RenderContext::RenderContext (
    Drivers::VideoDriver& driver, WallpaperApplication& app, Media::MediaSource& mediaSource
) : m_driver (driver), m_app (app), m_mediaSource (mediaSource) { }

void RenderContext::render (Drivers::Output::OutputViewport* viewport) {
    ZoneScopedN ("screen");
    viewport->makeCurrent ();
    this->startGL ();

#if !NDEBUG
    const std::string str = "Rendering to output " + viewport->name;

    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */

    const bool picture = this->m_app.getScreens ().draw (
	*viewport, this->getOutput ().renderVFlip (), this->m_app.getDestinationFramebuffer ()
    );

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */

    if (!picture && viewport->waitsForPicture ()) {
	return;
    }

    {
	ZoneScopedN ("swap");
	viewport->swapOutput ();
    }

    FrameMark;
}

size_t RenderContext::evictUnusedTextures () {
    return this->m_textureCache != nullptr ? this->m_textureCache->evictUnused () : 0;
}

void RenderContext::releaseShaderCompilers () {
    Shaders::GLSLContext::releaseBuiltIns ();

    if (this->usesGL () && glReleaseShaderCompiler != nullptr) {
	glReleaseShaderCompiler ();
    }
}

void RenderContext::startGL () {
    if (this->m_textureCache == nullptr) {
	this->m_textureCache = std::make_unique<TextureCache> (*this);
	const auto* name = reinterpret_cast<const char*> (glGetString (GL_RENDERER));
	this->m_renderer = name ? name : "unknown";
	if (this->softwareGL ()) {
	    sLog.out ("No graphics card to draw with, using the CPU: ", this->m_renderer);
	}
    }
}

bool RenderContext::softwareGL () const {
    return this->m_renderer.contains ("llvmpipe") || this->m_renderer.contains ("softpipe");
}

nlohmann::json RenderContext::graphics () const {
    if (!this->usesGL ()) {
	return nullptr;
    }

    const bool software = this->softwareGL ();
    const char* why = software ? "fallback" : getenv ("DRI_PRIME") ? "DRI_PRIME" : "auto";
    return { { "using", software ? "software-gl" : "gpu" }, { "why", why }, { "renderer", this->m_renderer } };
}

void RenderContext::releaseGL () {
    this->m_textureCache.reset ();
    this->m_renderer.clear ();
    OverlayLabel::contextLost ();
}

Input::InputContext& RenderContext::getInputContext () const { return this->m_driver.getInputContext (); }

const WallpaperApplication& RenderContext::getApp () const { return this->m_app; }

const Drivers::VideoDriver& RenderContext::getDriver () const { return this->m_driver; }

const Drivers::Output::Output& RenderContext::getOutput () const { return this->m_driver.getOutput (); }

std::shared_ptr<const TextureProvider>
RenderContext::resolveTexture (const Data::Model::Project& project, const std::string& name) const {
    return this->m_textureCache->resolve (project, name);
}

TextureCache& RenderContext::getTextureCache () const { return *this->m_textureCache; }

Media::MediaSource& RenderContext::getMediaSource () const { return this->m_mediaSource; }

} // namespace WallpaperEngine::Render
