#include "AnimationPlayer.h"

#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <set>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

AnimationClock::AnimationClock (const AnimationTimeline& timeline) :
    rate (timeline.rate), m_name (timeline.name), m_mode (timeline.mode), m_fps (timeline.fps),
    m_length (timeline.length), m_playing (!timeline.startPaused || timeline.mode == AnimationMode::TimeOfDay) {
    if (timeline.random && m_length > 0.0f) {
	static std::mt19937 generator { std::random_device {}() };
	this->setFrame (std::uniform_real_distribution<double> (0.0, m_length) (generator));
    }
}

void AnimationClock::advance (const double delta, const double timeOfDay) {
    const double seconds = m_fps > 0.0f ? m_length / m_fps : 0.0;
    if (m_mode == AnimationMode::TimeOfDay) {
	const double now = timeOfDay * seconds;
	// A step back is midnight, or the user setting the clock. Neither passes the events in between
	m_from = m_started && m_elapsed <= now ? m_elapsed : now;
	m_elapsed = now;
	m_started = true;
	return;
    }
    if (!m_playing) {
	m_from = m_elapsed;
	return;
    }
    // The first frame passes frame 0 as well as what comes after it
    m_from = m_started ? m_elapsed : -1.0;
    m_started = true;
    m_elapsed = std::max (0.0, m_elapsed + delta * rate);
    if (m_mode == AnimationMode::Single && m_elapsed >= seconds) {
	m_elapsed = seconds;
	m_playing = false;
    }
}

void AnimationClock::play () {
    if (m_playing) {
	return;
    }
    m_playing = true;
    // Once it has run to its end it plays again from the start
    if (m_mode == AnimationMode::Single && this->getFrame () >= m_length) {
	m_elapsed = 0.0;
	m_started = false;
    }
}

void AnimationClock::stop () {
    m_playing = m_mode == AnimationMode::TimeOfDay;
    this->setFrame (0.0);
}

double AnimationClock::getFrame () const {
    const double frame = m_elapsed * m_fps;
    if (m_length <= 0.0f || m_mode == AnimationMode::Single || m_mode == AnimationMode::TimeOfDay) {
	return std::min (frame, static_cast<double> (m_length));
    }
    if (m_mode == AnimationMode::Mirror) {
	return m_length - std::abs (std::fmod (frame, 2.0 * m_length) - m_length);
    }
    return std::fmod (frame, m_length);
}

void AnimationClock::setFrame (const double frame) {
    m_elapsed = m_fps > 0.0f ? std::clamp (frame, 0.0, static_cast<double> (m_length)) / m_fps : 0.0;
    m_from = m_elapsed;
    m_started = m_elapsed > 0.0;
}

AnimationPlayer::AnimationPlayer (const std::map<int, AnimationTimeline>& shared) {
    for (const auto& [id, timeline] : shared) {
	m_shared.emplace (id, Shared { timeline, std::make_shared<AnimationClock> (timeline) });
    }
}

void AnimationPlayer::add (DynamicValue& value, const CObject* object, const std::string& property) {
    const auto& timeline = value.getAnimation ();
    if (!timeline.has_value ()
	|| std::ranges::any_of (m_animations, [&value] (const auto& known) { return known.value == &value; })) {
	return;
    }
    std::shared_ptr<AnimationClock> clock;
    if (timeline->global.has_value ()) {
	const auto shared = m_shared.find (*timeline->global);
	if (shared == m_shared.end ()) {
	    sLog.error ("Unresolved global animation ", *timeline->global, " on property ", property);
	    return;
	}
	clock = shared->second.clock;
	auto own = *timeline;
	own.follow (shared->second.timeline);
	value.setAnimation (std::move (own));
    } else if (timeline->mode == AnimationMode::Unknown) {
	return;
    } else {
	clock = std::make_shared<AnimationClock> (*timeline);
    }
    m_animations.push_back ({ m_nextHandle++, property, &value, object, std::move (clock) });
    m_grown = true;
}

void AnimationPlayer::remove (const CObject& object) {
    std::erase_if (m_animations, [&object] (const auto& animation) { return animation.object == &object; });
}

void AnimationPlayer::share () {
    m_grown = false;
    for (auto& animation : m_animations) {
	const auto& timeline = *animation.value->getAnimation ();
	if (timeline.parent.empty () || timeline.global.has_value ()) {
	    continue;
	}
	// A linked property names the other one as it is on the same effect or layer
	const std::string scope = animation.property.substr (0, animation.property.rfind (':') + 1);
	const auto lead = std::ranges::find_if (m_animations, [&] (const auto& other) {
	    return &other != &animation && other.object == animation.object
		&& other.property == scope + timeline.parent;
	});
	if (lead != m_animations.end ()) {
	    animation.clock = lead->clock;
	}
    }
}

std::vector<AnimationPlayer::Reached> AnimationPlayer::tick (const double delta, const double timeOfDay) {
    if (m_grown) {
	this->share ();
    }
    std::set<AnimationClock*> clocks;
    for (const auto& animation : m_animations) {
	if (clocks.insert (animation.clock.get ()).second) {
	    animation.clock->advance (delta, timeOfDay);
	}
    }

    std::vector<Reached> reached;
    for (auto& animation : m_animations) {
	const auto& timeline = *animation.value->getAnimation ();
	if (const auto [from, to] = animation.clock->getPassed (); from != to) {
	    for (const auto* event : timeline.eventsBetween (from, to)) {
		reached.push_back ({ animation.object, *event });
	    }
	}

	const double frame = animation.clock->getFrame ();
	if (frame == animation.shown) {
	    continue;
	}
	animation.shown = frame;
	const glm::vec4 value = timeline.evaluate (static_cast<float> (frame));
	constexpr auto source = DynamicValue::UpdateSource::Animation;
	switch (timeline.channels.size ()) {
	    case 0:
		break;
	    case 1:
		animation.value->update (value.x, source);
		break;
	    case 2:
		animation.value->update (glm::vec2 (value), source);
		break;
	    case 3:
		animation.value->update (glm::vec3 (value), source);
		break;
	    default:
		animation.value->update (value, source);
		break;
	}
    }
    return reached;
}

AnimationClock* AnimationPlayer::getClock (const int handle) const {
    const auto found = std::ranges::find (m_animations, handle, &Animation::handle);
    return found == m_animations.end () ? nullptr : found->clock.get ();
}
