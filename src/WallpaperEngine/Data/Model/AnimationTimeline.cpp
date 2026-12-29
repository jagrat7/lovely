#include "AnimationTimeline.h"

#include <algorithm>
#include <cmath>
#include <ranges>

using namespace WallpaperEngine::Data::Model;

namespace {
float cubic (const float s, const float a, const float b, const float c, const float d) {
    const float inv = 1.0f - s;
    return inv * inv * inv * a + 3.0f * inv * inv * s * b + 3.0f * inv * s * s * c + s * s * s * d;
}

/** The parameter at which a curve from 0 to 1 over `x1` and `x2` reaches `x` */
float solve (const float x, const float x1, const float x2) {
    float low = 0.0f, high = 1.0f, s = x;
    for (int i = 0; i < 24; i++) {
	const float error = cubic (s, 0.0f, x1, x2, 1.0f) - x;
	if (std::abs (error) < 1e-6f) {
	    break;
	}
	(error > 0.0f ? high : low) = s;
	const float inv = 1.0f - s;
	const float slope = 3.0f * inv * inv * x1 + 6.0f * inv * s * (x2 - x1) + 3.0f * s * s * (1.0f - x2);
	const float next = s - error / slope;
	// Newton's method, kept inside what is left of the range where it would leave it
	s = slope > 1e-6f && next > low && next < high ? next : (low + high) * 0.5f;
    }
    return s;
}

float evaluateChannel (const std::vector<AnimationKeyframe>& keyframes, const float currentFrame) {
    if (keyframes.empty ()) {
	return 0.0f;
    }
    if (keyframes.size () == 1 || currentFrame <= keyframes.front ().frame) {
	return keyframes.front ().value;
    }
    if (currentFrame >= keyframes.back ().frame) {
	return keyframes.back ().value;
    }

    for (size_t i = 0; i + 1 < keyframes.size (); i++) {
	const auto& k0 = keyframes[i];
	const auto& k1 = keyframes[i + 1];
	if (currentFrame < k0.frame || currentFrame > k1.frame) {
	    continue;
	}
	const float span = std::max (k1.frame - k0.frame, 1e-6f);
	if (k1.step) {
	    return currentFrame < k1.frame ? k0.value : k1.value;
	}
	// As wallpaper64.exe 2.9.74 does (FUN_14029da10); without handles this is a straight line
	const float x1 = std::clamp (k0.front.x * 0.5f, 0.0f, 1.0f);
	const float x2 = std::clamp (1.0f + k1.back.x * 0.5f, 0.0f, 1.0f);
	const float s = solve ((currentFrame - k0.frame) / span, x1, x2);
	return cubic (s, k0.value, k0.value + k0.front.y, k1.value + k1.back.y, k1.value);
    }

    return keyframes.back ().value;
}
} // namespace

void AnimationTimeline::follow (const AnimationTimeline& shared) {
    mode = shared.mode;
    fps = shared.fps;
    length = shared.length;
    name = shared.name;
    wrapLoop = shared.wrapLoop;
    this->closeLoop ();
}

void AnimationTimeline::closeLoop () {
    if (!wrapLoop || (mode != AnimationMode::Loop && mode != AnimationMode::TimeOfDay) || length <= 0.0f) {
	return;
    }
    for (auto& keys : channels) {
	std::erase_if (keys, [this] (const auto& key) { return key.frame >= length; });
	// Extend both ends so the ordinary segment evaluator also uses the seam's
	// outgoing/incoming tangents when the first key is later than frame zero.
	if (keys.size () > 1) {
	    auto before = keys.back ();
	    auto after = keys.front ();
	    before.frame -= length;
	    after.frame += length;
	    keys.insert (keys.begin (), before);
	    keys.push_back (after);
	}
    }
}

glm::vec4 AnimationTimeline::evaluate (const float currentFrame) const {
    glm::vec4 result (0.0f);

    for (size_t i = 0; i < this->channels.size () && i < 4; ++i) {
	result[static_cast<glm::vec4::length_type> (i)] = evaluateChannel (this->channels[i], currentFrame);
    }

    if (this->relative) {
	result += this->baseValue;
    }

    return result;
}

std::vector<const AnimationEvent*> AnimationTimeline::eventsBetween (const double from, const double to) const {
    std::vector<std::pair<double, const AnimationEvent*>> reached;
    const double first = from * this->fps;
    const double last = to * this->fps;
    const double length = this->length;
    const double cycle = this->mode == AnimationMode::Mirror ? length * 2.0 : length;

    for (const auto& event : this->events) {
	if (event.frame < 0.0f || event.frame > length || length <= 0.0) {
	    continue;
	}

	// the latest time at or before `last` that playback stands on this frame
	const auto latest = [&] (const double frame) {
	    if (this->mode == AnimationMode::Single || this->mode == AnimationMode::TimeOfDay || last < frame) {
		return frame;
	    }
	    return frame + std::floor ((last - frame) / cycle) * cycle;
	};
	double at = latest (event.frame);
	if (this->mode == AnimationMode::Mirror) {
	    const double returning = latest (cycle - event.frame);
	    if (returning <= last) {
		at = std::max (at, returning);
	    }
	}
	if (at > first && at <= last) {
	    reached.emplace_back (at, &event);
	}
    }

    // A loop's last frame and its first one share an instant: the pass ends before the next starts
    std::ranges::stable_sort (reached, [] (const auto& a, const auto& b) {
	return a.first != b.first ? a.first < b.first : a.second->frame > b.second->frame;
    });

    std::vector<const AnimationEvent*> result;
    result.reserve (reached.size ());
    for (const auto* event : reached | std::views::values) {
	result.push_back (event);
    }
    return result;
}
