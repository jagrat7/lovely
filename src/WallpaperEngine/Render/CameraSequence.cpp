#include "CameraSequence.h"

#include <algorithm>
#include <cmath>

using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Render;

namespace {
double lengthOf (const AnimationTimeline& clock) {
    return clock.fps > 0.0f ? static_cast<double> (clock.length) / static_cast<double> (clock.fps) : 0.0;
}

/** Seconds into the path's own keys after it played for `elapsed`. */
double sampleTime (const AnimationTimeline& clock, const double elapsed) {
    const double length = lengthOf (clock);
    if (length <= 0.0) {
	return 0.0;
    }
    if (clock.mode == AnimationMode::Loop) {
	return std::fmod (elapsed, length);
    }
    if (clock.mode == AnimationMode::Mirror) {
	return length - std::abs (std::fmod (elapsed, length * 2.0) - length);
    }
    return std::min (elapsed, length);
}

bool ends (const CameraPath& path) {
    return path.clock.mode != AnimationMode::Loop && path.clock.mode != AnimationMode::Mirror;
}
} // namespace

CameraSequence::CameraSequence (const std::vector<CameraPath>& paths, const Rules rules, Pick pick) :
    m_paths (paths), m_rules (rules), m_pick (std::move (pick)) {
    this->restart ();
}

void CameraSequence::restart () {
    this->m_current = -1;
    this->m_elapsed = 0.0;
    this->m_finished = false;
    this->m_played.assign (this->m_paths.size (), false);
    this->next ();
}

std::vector<size_t> CameraSequence::eligible () const {
    std::vector<size_t> result;
    for (size_t i = 0; i < this->m_paths.size (); i++) {
	if (this->m_paths[i].visible && (this->m_rules.repeat || !this->m_played[i])) {
	    result.push_back (i);
	}
    }
    return result;
}

void CameraSequence::next () {
    auto choices = this->eligible ();
    if (choices.empty ()) {
	this->m_finished = this->m_current >= 0;
	return;
    }

    const int previous = this->m_current;
    if (this->m_rules.sequential) {
	const auto after = std::ranges::find_if (choices, [previous] (const size_t i) {
	    return static_cast<int> (i) > previous;
	});
	this->m_current = static_cast<int> (after == choices.end () ? choices.front () : *after);
    } else {
	// the same shot twice in a row would look stuck
	if (choices.size () > 1) {
	    std::erase_if (choices, [previous] (const size_t i) { return static_cast<int> (i) == previous; });
	}
	this->m_current = static_cast<int> (choices[std::min (this->m_pick (choices.size ()), choices.size () - 1)]);
    }
    this->m_played[this->m_current] = true;
    this->m_elapsed = 0.0;
}

void CameraSequence::advance (const double seconds) {
    if (this->m_current < 0 || this->m_finished) {
	return;
    }

    this->m_elapsed += seconds * this->m_paths[this->m_current].rate;
    // a slow frame can pass several short shots, but never spins on paths without a length
    for (size_t shots = 0; shots <= this->m_paths.size () && !this->m_finished; shots++) {
	const auto& path = this->m_paths[this->m_current];
	const double length = lengthOf (path.clock);
	if (!ends (path) || this->m_elapsed < length) {
	    return;
	}
	const double left = this->m_elapsed - length;
	this->next ();
	this->m_elapsed = this->m_finished ? length : left;
    }
}

CameraPose CameraSequence::pose (const CameraPose& rest) const {
    CameraPose pose = rest;
    const auto* path = this->current ();
    if (path == nullptr) {
	return pose;
    }

    const double time = sampleTime (path->clock, this->m_elapsed);
    const auto vector = [time] (const AnimationTimeline& channel, glm::vec3& value) {
	if (!channel.channels.empty ()) {
	    value = glm::vec3 (channel.evaluate (static_cast<float> (time * channel.fps)));
	}
    };
    const auto number = [time] (const AnimationTimeline& channel, float& value) {
	if (!channel.channels.empty ()) {
	    value = channel.evaluate (static_cast<float> (time * channel.fps)).x;
	}
    };
    vector (path->eye, pose.eye);
    vector (path->center, pose.center);
    vector (path->up, pose.up);
    number (path->fov, pose.fov);
    number (path->zoom, pose.zoom);
    return pose;
}

bool CameraSequence::finished () const { return this->m_finished; }

const CameraPath* CameraSequence::current () const {
    return this->m_current < 0 ? nullptr : &this->m_paths[this->m_current];
}
