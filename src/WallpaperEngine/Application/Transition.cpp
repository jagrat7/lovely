#include "Transition.h"

#include <algorithm>
#include <numeric>

using namespace WallpaperEngine::Application;

namespace {
/** One coordinate of a curve from 0 to 1 with these two control points */
float bezier (const float t, const float first, const float second) {
    const float rest = 1.0f - t;
    return 3.0f * rest * rest * t * first + 3.0f * rest * t * t * second + t * t * t;
}

/** cubic-bezier (.54, 0, .34, .99), awww's default */
float ease (const float x) {
    float low = 0.0f;
    float high = 1.0f;

    for (int i = 0; i < 24; i++) {
	const float middle = std::midpoint (low, high);
	(bezier (middle, 0.54f, 0.34f) < x ? low : high) = middle;
    }

    return bezier (low, 0.0f, 0.99f);
}
} // namespace

std::optional<Transition> Transition::fromJson (const nlohmann::json& args) {
    const auto type = args.at ("type").get<std::string> ();

    if (type == "none") {
	return std::nullopt;
    }

    Transition transition;
    transition.type = type == "wipe" ? Type::Wipe
	: type == "wave"             ? Type::Wave
	: type == "grow"             ? Type::Grow
				     : Type::Fade;
    transition.duration = args.value ("duration_ms", transition.duration * 1000.0f) / 1000.0f;
    transition.angle = args.value ("angle", transition.angle);

    if (args.contains ("position")) {
	transition.position = { args["position"][0].get<float> (), args["position"][1].get<float> () };
    }

    return transition;
}

TransitionClock::TransitionClock (const float duration) : m_duration (duration) { }

void TransitionClock::tick (const float seconds) {
    const float step = std::clamp (seconds, 0.0f, LONGEST_STEP);

    if (this->m_elapsed.has_value ()) {
	*this->m_elapsed += step;
    } else {
	this->m_waited += step;
    }
}

void TransitionClock::drawn (const bool picture) {
    if (!this->m_elapsed.has_value () && (picture || this->m_waited >= PATIENCE)) {
	this->m_elapsed = 0.0f;
    }
}

float TransitionClock::progress () const {
    if (this->done ()) {
	return 1.0f;
    }

    return this->m_elapsed.value_or (0.0f) > 0.0f ? ease (*this->m_elapsed / this->m_duration) : 0.0f;
}

bool TransitionClock::done () const { return this->m_elapsed.has_value () && *this->m_elapsed >= this->m_duration; }
