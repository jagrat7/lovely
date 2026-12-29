#include "CRenderable.h"

#include <cmath>

#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Parsers/MaterialParser.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Objects::Effects;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Builders;

CRenderable::CRenderable (Wallpapers::CScene& scene, const Object& object, const Material& material) :
    CObject (scene, object), Render::FBOProvider (&scene), m_material (material) { }

void CRenderable::detectTexture () {
    if (this->m_material.passes.empty ()) {
	return;
    }
    if (TextureMap* textures = &(*this->m_material.passes.begin ())->textures; !textures->empty ()) {
	std::string textureName = textures->begin ()->second;

	if (textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0) {
	    this->m_texture = this->find (textureName);
	} else {
	    this->m_texture = this->getContext ().resolveTexture (this->getScene ().getScene ().project, textureName);
	}
    }
}

void CRenderable::setup () {
    CObject::setup ();

    // calculate full animation time (if any)
    this->m_animationTime = 0.0f;

    const auto texture = this->getTexture ();
    if (texture == nullptr) {
	return;
    }

    for (const auto& cur : texture->getFrames ()) {
	this->m_animationTime += cur->frametime;
    }
}

std::shared_ptr<const TextureProvider> CRenderable::getTexture () const { return this->m_texture; }

double CRenderable::getAnimationTime () const { return this->m_animationTime; }
extern float g_Time;

bool CRenderable::hasTextureAnimation () const { return this->m_texture != nullptr && this->m_texture->isAnimated (); }

size_t CRenderable::getTextureAnimationFrameCount () const {
    return this->m_texture != nullptr ? this->m_texture->getFrames ().size () : 0;
}

double CRenderable::getTextureAnimationClock () const {
    const auto& playback = this->m_textureAnimationPlayback;

    if (!playback.controlled) {
	return static_cast<double> (g_Time);
    }

    return playback.position
	+ (playback.playing ? (static_cast<double> (g_Time) - playback.since) * playback.rate : 0.0);
}

void CRenderable::rebaseTextureAnimation () {
    this->m_textureAnimationPlayback.position = this->getTextureAnimationClock ();
    this->m_textureAnimationPlayback.since = static_cast<double> (g_Time);
    this->m_textureAnimationPlayback.controlled = true;
}

void CRenderable::pauseTextureAnimation () {
    this->rebaseTextureAnimation ();
    this->m_textureAnimationPlayback.playing = false;
}

void CRenderable::playTextureAnimation () {
    this->rebaseTextureAnimation ();
    this->m_textureAnimationPlayback.playing = true;
}

void CRenderable::stopTextureAnimation () {
    this->pauseTextureAnimation ();
    this->m_textureAnimationPlayback.position = 0.0;
}

void CRenderable::setTextureAnimationRate (const double rate) {
    this->rebaseTextureAnimation ();
    this->m_textureAnimationPlayback.rate = rate;
}

void CRenderable::joinTextureAnimation () { this->m_textureAnimationPlayback = {}; }

bool CRenderable::isTextureAnimationPlaying () const { return this->m_textureAnimationPlayback.playing; }

void CRenderable::setTextureAnimationFrame (const size_t frame) {
    if (this->m_texture == nullptr) {
	return;
    }

    this->rebaseTextureAnimation ();
    double start = 0.0;
    size_t index = 0;

    for (const auto& cur : this->m_texture->getFrames ()) {
	if (index++ == frame) {
	    // the middle of the frame, clear of rounding on either side
	    this->m_textureAnimationPlayback.position = start + cur->frametime / 2.0;
	    return;
	}
	start += cur->frametime;
    }
}

size_t CRenderable::getTextureAnimationFrame () const {
    if (this->m_texture == nullptr) {
	return 0;
    }

    double length = 0.0;
    for (const auto& cur : this->m_texture->getFrames ()) {
	length += cur->frametime;
    }

    if (length <= 0.0) {
	return 0;
    }

    double left = std::fmod (this->getTextureAnimationClock (), length);
    left += left < 0.0 ? length : 0.0;
    size_t index = 0;

    for (const auto& cur : this->m_texture->getFrames ()) {
	left -= cur->frametime;
	if (left <= 0.0) {
	    return index;
	}
	index++;
    }

    return index - 1;
}
