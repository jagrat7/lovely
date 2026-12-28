#include "WallpaperEngine/FreezeProbe.h"
#include "CPicture.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cmath>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;

extern float g_Time;

CPicture::CPicture (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) :
    CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode),
    m_file (wallpaper.as<PictureWallpaper> ()->file) {
    if (this->m_file->animated ()) {
	// one of its own: another screen can show the same file at another frame
	auto opened = PictureFile::open (this->m_file->path ());

	if (!opened.has_value () || *opened == nullptr || !(*opened)->animated ()) {
	    sLog.exception ("Cannot play ", this->m_file->path (), ": ", opened.error_or ("the file changed"));
	}

	this->m_file->dropPixels ();
	this->m_file = std::move (*opened);
	this->m_nextFrame = g_Time + this->m_file->frameTime ();
    }

    this->setupFramebuffers ();
    this->upload ();

    if (!this->m_file->animated ()) {
	this->m_file->dropPixels ();
    }
}

int CPicture::getWidth () const { return this->m_file->width (); }

int CPicture::getHeight () const { return this->m_file->height (); }

glm::vec2 CPicture::clampToCap (const glm::vec2 size) const {
    const glm::vec2 screen (this->getContext ().getOutput ().largestScreenSize ());
    GLint largest = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &largest);
    const bool sharp
	= (this->getState ().getClampingMode () & TextureFlags_NoInterpolation) != 0 && !this->m_file->scalable ();
    const float fill = sharp ? 1.0f : std::min (1.0f, std::max (screen.x / size.x, screen.y / size.y));
    // a hair less, or the rounding of an SVG's shape would add a line
    return glm::clamp (glm::ceil (size * fill - 0.01f), 1.0f, static_cast<float> (largest));
}

void CPicture::upload () {
    const auto width = static_cast<int> (this->getFBO ()->getRealWidth ());
    const auto height = static_cast<int> (this->getFBO ()->getRealHeight ());
    const auto pixels = this->m_file->draw (
	{ .x = 0, .y = 0, .width = this->m_file->width (), .height = this->m_file->height () }, width, height
    );

    glPixelStorei (GL_UNPACK_ALIGNMENT, 4);
    freeze::Span probe {"upload"};
    glBindTexture (GL_TEXTURE_2D, this->getWallpaperTexture ());
    glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, pixels.data ());
}

void CPicture::renderFrame (const glm::ivec4&) {
    if (!this->m_file->animated () || g_Time < this->m_nextFrame) {
	return;
    }

    // after a long stop, a pause for one, it goes on from where it was
    if (g_Time - this->m_nextFrame > 1.0) {
	this->m_nextFrame = g_Time;
    }

    while (g_Time >= this->m_nextFrame) {
	this->m_file->advance ();
	this->m_nextFrame += this->m_file->frameTime ();
    }

    this->upload ();
}
