#include "ClipPlayer.h"

#include "WallpaperEngine/Data/Builders/UserSettingBuilder.h"

#include <algorithm>
#include <cmath>

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Data::Builders::UserSettingBuilder;

PuppetModel::ActiveLayer ClipPlayer::Layer::active () const {
    return {
	.clip = clip,
	.rate = settings->rate->value->getFloat (),
	.blend = settings->blend->value->getFloat (),
	.additive = settings->additive,
	.blendIn = settings->blendIn,
	.blendOut = settings->blendOut,
	.blendTime = settings->blendTime,
	.frame = settings->frame->value->getFloat (),
	.position = position,
    };
}

void ClipPlayer::Layer::setFrame (const float frame) {
    if (clip == nullptr) {
	return;
    }
    position = std::clamp (frame, 0.0f, static_cast<float> (clip->frameCount)) / clip->fps;
}

void ClipPlayer::Layer::play () {
    // Once it has run to its end it plays again from the start
    if (!playing && clip != nullptr && clip->mode == PuppetModel::PlaybackMode::Single && position * clip->fps >= clip->frameCount) {
	position = 0.0;
    }
    playing = true;
}

void ClipPlayer::Layer::stop () {
    playing = false;
    position = 0.0;
}

bool ClipPlayer::add (ImageAnimationLayer& settings) {
    // One that isn't there now may be picked later
    const int id = settings.animation->value->getInt ();
    const auto* clip = m_model.findClip (static_cast<uint32_t> (id));
    m_layers.push_back (
	{ m_nextHandle++, settings.name.empty () && clip != nullptr ? clip->name : settings.name, clip, &settings }
    );
    m_layers.back ().clipId = id;
    return clip != nullptr;
}

void ClipPlayer::add (ImageAnimationLayer& settings, std::unique_ptr<Motion> motion) {
    m_layers.push_back ({ .handle = m_nextHandle++,
			  .name = settings.name,
			  .clip = nullptr,
			  .settings = &settings,
			  .motion = std::move (motion) });
}

ClipPlayer::Layer* ClipPlayer::add (const Data::JSON::JSON& settings, const bool once) {
    const auto wanted = settings.find ("animation");
    if (wanted == settings.end ()) {
	return nullptr;
    }
    const auto clip = std::ranges::find_if (m_model.clips, [&wanted] (const auto& candidate) {
	return wanted->is_string () ? candidate.name == wanted->template get<std::string> ()
				    : wanted->is_number () && candidate.id == wanted->template get<uint64_t> ();
    });
    if (clip == m_model.clips.end () || clip->fps <= 0.0f) {
	return nullptr;
    }
    auto own = std::make_unique<ImageAnimationLayer> (ImageAnimationLayer {
	.id = 0,
	.rate = UserSettingBuilder::fromValue (settings.optional ("rate", 1.0f)),
	.visible = UserSettingBuilder::fromValue (settings.optional ("visible", true)),
	.blend = UserSettingBuilder::fromValue (settings.optional ("blend", 1.0f)),
	.animation = UserSettingBuilder::fromValue (static_cast<int> (clip->id)),
	.additive = settings.optional ("additive", true),
	.blendIn = settings.optional ("blendin", false),
	.blendOut = settings.optional ("blendout", false),
	.blendTime = settings.optional ("blendtime", 0.5f),
	.frame = UserSettingBuilder::fromValue (-1.0f),
	.target = UserSettingBuilder::fromValue (-1),
    });
    auto* const values = own.get ();
    m_layers.push_back (
	{ m_nextHandle++, settings.optional ("name", clip->name), &*clip, values, std::move (own), once }
    );
    return &m_layers.back ();
}

bool ClipPlayer::remove (const int handle) {
    return std::erase_if (m_layers, [handle] (const auto& layer) { return layer.handle == handle; }) > 0;
}

ClipPlayer::Layer* ClipPlayer::find (const int handle) {
    const auto found = std::ranges::find (m_layers, handle, &Layer::handle);
    return found == m_layers.end () ? nullptr : &*found;
}

std::vector<int> ClipPlayer::advance (const double time) {
    // What the scene starts with has run since the scene's clock did
    const double delta = m_time < 0.0 ? time : std::max (0.0, time - m_time);
    m_time = time;
    std::vector<int> ended;
    for (auto& layer : m_layers) {
	// A setting may pick another clip
	const int id = layer.settings->animation->value->getInt ();
	if (layer.motion == nullptr && layer.own == nullptr && layer.clipId != id) {
	    layer.clipId = id;
	    layer.clip = m_model.findClip (static_cast<uint32_t> (id));
	    layer.position = 0.0;
	}
	if (!layer.playing || layer.clip == nullptr) {
	    continue;
	}
	const double from = std::abs (layer.position);
	layer.position += delta * layer.settings->rate->value->getFloat ();
	const double length = layer.clip->frameCount / static_cast<double> (layer.clip->fps);
	if (!(length > 0.0)) {
	    continue;
	}
	const double to = std::abs (layer.position);
	const bool single = layer.once || layer.clip->mode == PuppetModel::PlaybackMode::Single;
	if (single ? to >= length : std::floor (to / length) > std::floor (from / length)) {
	    ended.push_back (layer.handle);
	    if (single) {
		layer.playing = false;
	    }
	}
    }
    return ended;
}

void ClipPlayer::collect (std::vector<PuppetModel::ActiveLayer>& result) const {
    for (const auto& layer : m_layers) {
	if (layer.clip != nullptr && layer.settings->visible->value->getBool ()) {
	    result.push_back (layer.active ());
	}
    }
}
