#include "CRenderable.h"

#include <cmath>

#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Parsers/MaterialParser.h"

#include <algorithm>
#include <cmath>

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

double CRenderable::getTextureAnimationDuration () const {
    double duration = 0.0;
    if (this->m_texture != nullptr) {
	for (const auto& frame : this->m_texture->getFrames ()) {
	    duration += frame->frametime;
	}
    }
    return duration;
}

size_t CRenderable::getTextureAnimationFrame () const {
    const double duration = this->getTextureAnimationDuration ();
    if (duration <= 0.0) {
	return 0;
    }
    double left = std::fmod (this->m_textureAnimationPlayback.at (g_Time), duration);
    left += left < 0.0 ? duration : 0.0;
    const auto& frames = this->m_texture->getFrames ();
    for (size_t i = 0; i < frames.size (); i++) {
	left -= frames[i]->frametime;
	if (left <= 0.0) {
	    return i;
	}
    }
    return frames.size () - 1;
}

void CRenderable::setTextureAnimationFrame (const size_t frame) {
    if (this->m_texture == nullptr || this->m_texture->getFrames ().empty ()) {
	return;
    }
    const auto& frames = this->m_texture->getFrames ();
    const size_t wanted = std::min (frame, frames.size () - 1);
    double start = 0.0;
    for (size_t i = 0; i < wanted; i++) {
	start += frames[i]->frametime;
    }
    auto& playback = this->m_textureAnimationPlayback;
    playback.take (g_Time);
    // Just inside the frame, as one ends where the next begins
    playback.position = start + std::min (frames[wanted]->frametime * 0.01, 1e-3);
}
