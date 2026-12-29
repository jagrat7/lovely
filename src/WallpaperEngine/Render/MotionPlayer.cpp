#include "MotionPlayer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

using namespace WallpaperEngine::Render;

namespace {
float ease (const ModelMotion::Easing easing, const float share) {
    switch (easing) {
	case ModelMotion::Easing::In:
	    return share * share;
	case ModelMotion::Easing::Out:
	    return share * (2.0f - share);
	case ModelMotion::Easing::InOut:
	    return share * share * (3.0f - 2.0f * share);
	default:
	    return share;
    }
}

/** Where `at` is in a triangle, as shares of its corners; negative outside. */
glm::vec3 within (const glm::vec2 at, const glm::vec2 a, const glm::vec2 b, const glm::vec2 c) {
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (std::abs (area) < 1e-9f) {
	return glm::vec3 (-1.0f);
    }
    const float v = ((at.x - a.x) * (c.y - a.y) - (c.x - a.x) * (at.y - a.y)) / area;
    const float w = ((b.x - a.x) * (at.y - a.y) - (at.x - a.x) * (b.y - a.y)) / area;
    return { 1.0f - v - w, v, w };
}

/** Whether no other sample lies in the circle through three of them, which makes theirs a Delaunay triangle. */
bool isEmptyCircle (const std::vector<ModelMotion::Blend::Sample>& samples, size_t a, size_t b, size_t c) {
    const auto& p = samples[a].at;
    const glm::vec2 q = samples[b].at - p, r = samples[c].at - p;
    const float twice = 2.0f * (q.x * r.y - q.y * r.x);
    if (std::abs (twice) < 1e-9f) {
	return false;
    }
    const float qq = glm::dot (q, q), rr = glm::dot (r, r);
    const glm::vec2 center = glm::vec2 (r.y * qq - q.y * rr, q.x * rr - r.x * qq) / twice;
    const float radius = glm::dot (center, center);
    for (size_t i = 0; i < samples.size (); i++) {
	const glm::vec2 away = samples[i].at - p - center;
	if (i != a && i != b && i != c && glm::dot (away, away) < radius * (1.0f - 1e-5f)) {
	    return false;
	}
    }
    return true;
}
} // namespace

std::vector<float> MotionPlayer::sampleWeights (const ModelMotion::Blend& blend, const glm::vec2 at) {
    const auto& samples = blend.samples;
    std::vector<float> weights (samples.size (), 0.0f);
    if (samples.empty ()) {
	return weights;
    }

    // Outside of all triangles, and between two samples of one parameter, the nearest line between two counts
    float nearest = std::numeric_limits<float>::max ();
    const auto alongLine = [&] (const size_t a, const size_t b) {
	const glm::vec2 way = samples[b].at - samples[a].at;
	const float length = glm::dot (way, way);
	const float share = length > 0.0f ? std::clamp (glm::dot (at - samples[a].at, way) / length, 0.0f, 1.0f) : 0.0f;
	const glm::vec2 away = samples[a].at + way * share - at;
	const float distance = glm::dot (away, away);
	if (distance >= nearest) {
	    return;
	}
	nearest = distance;
	std::ranges::fill (weights, 0.0f);
	weights[a] += 1.0f - share;
	weights[b] += share;
    };

    if (blend.parameters.size () < 2) {
	std::vector<size_t> order (samples.size ());
	for (size_t i = 0; i < order.size (); i++) {
	    order[i] = i;
	}
	std::ranges::stable_sort (order, {}, [&] (const size_t i) { return samples[i].at.x; });
	alongLine (order[0], order[0]);
	for (size_t i = 0; i + 1 < order.size (); i++) {
	    alongLine (order[i], order[i + 1]);
	}
	return weights;
    }

    if (!blend.triangles.has_value ()) {
	auto& triangles = blend.triangles.emplace ();
	for (size_t a = 0; a < samples.size (); a++) {
	    for (size_t b = a + 1; b < samples.size (); b++) {
		for (size_t c = b + 1; c < samples.size (); c++) {
		    if (isEmptyCircle (samples, a, b, c)) {
			triangles.push_back ({ a, b, c });
		    }
		}
	    }
	}
    }
    for (const auto& [a, b, c] : *blend.triangles) {
	const glm::vec3 shares = within (at, samples[a].at, samples[b].at, samples[c].at);
	if (std::min ({ shares.x, shares.y, shares.z }) >= -1e-5f) {
	    std::ranges::fill (weights, 0.0f);
	    weights[a] = shares.x;
	    weights[b] = shares.y;
	    weights[c] = shares.z;
	    return weights;
	}
	alongLine (a, b);
	alongLine (b, c);
	alongLine (a, c);
    }
    if (blend.triangles->empty ()) {
	// all on one line, or fewer than three
	alongLine (0, 0);
	for (size_t a = 0; a < samples.size (); a++) {
	    for (size_t b = a + 1; b < samples.size (); b++) {
		alongLine (a, b);
	    }
	}
    }
    return weights;
}

MotionPlayer::MotionPlayer (const ModelMotion& motion, const ModelMotion::Blend& blend, Random random) :
    m_motion (motion), m_blend (&blend), m_random (std::move (random)), m_tracks (1) { }

MotionPlayer::MotionPlayer (
    const ModelMotion& motion, const ModelMotion::Machine& machine, const std::optional<int> target, Random random
) : m_motion (motion), m_machine (&machine), m_random (std::move (random)) {
    const int wanted = target.value_or (machine.initial);
    for (const auto& candidate : machine.targets) {
	if (this->m_target == nullptr || candidate.id == wanted) {
	    this->m_target = &candidate;
	}
    }
    const auto* first = this->m_target != nullptr ? this->findState (this->m_target->entry) : nullptr;
    if (first == nullptr && !machine.states.empty ()) {
	first = &machine.states.front ();
    }
    if (first != nullptr) {
	this->enter (*first, nullptr, 0.0f, 0.0f);
    }
}

const ModelMotion::State* MotionPlayer::findState (const int id) const {
    if (this->m_machine != nullptr) {
	for (const auto& state : this->m_machine->states) {
	    if (state.id == id) {
		return &state;
	    }
	}
    }
    return nullptr;
}

const ModelMotion::Target* MotionPlayer::findTarget (const std::string& name) const {
    if (this->m_machine != nullptr) {
	for (const auto& target : this->m_machine->targets) {
	    if (target.name == name) {
		return &target;
	    }
	}
    }
    return nullptr;
}

glm::vec2 MotionPlayer::valuesOf (const ModelMotion::Blend& blend) const {
    glm::vec2 values {};
    for (size_t axis = 0; axis < blend.parameters.size () && axis < 2; axis++) {
	const int id = blend.parameters[axis];
	const auto set = this->m_values.find (id);
	if (set != this->m_values.end ()) {
	    values[axis] = set->second;
	    continue;
	}
	for (const auto& parameter : this->m_motion.parameters) {
	    if (parameter.id == id) {
		values[axis] = parameter.initial;
	    }
	}
    }
    return values;
}

std::vector<MotionPlayer::Mix> MotionPlayer::mix (const Track& track) const {
    const ModelMotion::Blend* blend = this->m_blend;
    if (track.state != nullptr) {
	if (!track.state->blend) {
	    return { { track.state->source, 1.0f } };
	}
	blend = nullptr;
	for (const auto& candidate : this->m_motion.blends) {
	    if (candidate.id == track.state->source) {
		blend = &candidate;
	    }
	}
    }
    std::vector<Mix> result;
    if (blend != nullptr) {
	const auto weights = sampleWeights (*blend, this->valuesOf (*blend));
	for (size_t i = 0; i < weights.size (); i++) {
	    if (weights[i] > 0.0f) {
		result.push_back ({ blend->samples[i].clip, weights[i] });
	    }
	}
    }
    return result;
}

float MotionPlayer::length (const Track& track) const {
    // Mixed animations keep in step, so the mix lasts as long as they do on average
    float seconds = 0.0f;
    for (const auto& [clip, weight] : this->mix (track)) {
	const auto found = this->m_motion.clips.find (clip);
	seconds += found == this->m_motion.clips.end () ? 0.0f : found->second.seconds * weight;
    }
    return seconds;
}

std::vector<ModelMotion::Marker> MotionPlayer::markersOf (const Track& track) const {
    const auto mixed = this->mix (track);
    if (mixed.empty ()) {
	return {};
    }
    const auto loudest = std::ranges::max_element (mixed, {}, &Mix::weight);
    const auto found = this->m_motion.clips.find (loudest->clip);
    if (found == this->m_motion.clips.end () || found->second.seconds <= 0.0f) {
	return {};
    }
    auto markers = found->second.markers;
    for (auto& marker : markers) {
	marker.time /= found->second.seconds;
    }
    std::ranges::sort (markers, {}, &ModelMotion::Marker::time);
    return markers;
}

const ModelMotion::Transition*
MotionPlayer::choose (const std::vector<const ModelMotion::Transition*>& from) const {
    float total = 0.0f;
    for (const auto* transition : from) {
	total += transition->weight;
    }
    float drawn = this->m_random () * total;
    for (const auto* transition : from) {
	drawn -= transition->weight;
	if (drawn < 0.0f) {
	    return transition;
	}
    }
    return from.empty () ? nullptr : from.back ();
}

void MotionPlayer::enter (
    const ModelMotion::State& state, const ModelMotion::Transition* by, const std::optional<float> blend,
    const float carried
) {
    Track next;
    next.state = &state;
    const int more = state.mostRepeats - state.fewestRepeats;
    next.repeats = state.fewestRepeats
	+ (more > 0 ? std::min (more, static_cast<int> (this->m_random () * static_cast<float> (more + 1))) : 0);
    const float length = this->length (next);

    if (!this->m_tracks.empty ()) {
	const auto& current = this->m_tracks.back ();
	const float before = this->length (current);
	const float share = before > 0.0f ? std::fmod (current.time, before) / before : 0.0f;
	next.fadeSeconds = blend.value_or (by != nullptr ? by->blend : 0.0f);
	next.fade = next.fadeSeconds > 0.0f ? 0.0f : 1.0f;
	next.easing = by != nullptr ? by->easing : ModelMotion::Easing::Linear;

	const auto start = by != nullptr ? by->start : ModelMotion::Start::Beginning;
	if (start == ModelMotion::Start::Time) {
	    next.time = std::min (by->startAt, length);
	} else if (start == ModelMotion::Start::Share) {
	    next.time = std::min (by->startAt, 1.0f) * length;
	} else if (start == ModelMotion::Start::Cycle || start == ModelMotion::Start::Markers) {
	    next.time = share * length;
	}
	if (start == ModelMotion::Start::Markers) {
	    // As far between the same two moments of the next animation as it was of the last
	    const auto theirs = this->markersOf (next);
	    std::vector<std::pair<float, float>> shared;
	    for (const auto& mine : this->markersOf (current)) {
		for (const auto& other : theirs) {
		    if (other.name == mine.name) {
			shared.emplace_back (mine.time, other.time);
			break;
		    }
		}
	    }
	    if (!shared.empty ()) {
		size_t after = 0;
		while (after < shared.size () && shared[after].first <= share) {
		    after++;
		}
		const auto last = shared[(after + shared.size () - 1) % shared.size ()];
		const auto coming = shared[after % shared.size ()];
		const auto ahead = [] (const float from, const float to) {
		    const float way = to - from;
		    return way > 0.0f ? way : way + 1.0f;
		};
		const float passed = share >= last.first ? share - last.first : share - last.first + 1.0f;
		const float at = last.second + passed / ahead (last.first, coming.first) * ahead (last.second, coming.second);
		next.time = (at - std::floor (at)) * length;
	    }
	}
	if (current.state != nullptr) {
	    this->m_left[current.state->id] = current.ended ? 0.0f : current.time;
	    for (const auto& name : current.state->onExit) {
		this->m_events.push_back ({ name, false, this->m_machine->name, current.state->name });
	    }
	}
    }
    if (const auto left = this->m_left.find (state.id); state.resume && left != this->m_left.end ()) {
	next.time = left->second;
    }
    next.time += carried * state.rate;
    next.previous = next.time;
    for (const auto& name : state.onEnter) {
	this->m_events.push_back ({ name, true, this->m_machine->name, state.name });
    }

    if (next.fade >= 1.0f) {
	this->m_tracks.clear ();
    }
    this->m_tracks.push_back (next);
    // a script can ask again every frame, long before a fade is done
    constexpr size_t MOST = 8;
    if (this->m_tracks.size () > MOST) {
	this->m_tracks.erase (this->m_tracks.begin ());
    }

    if (this->m_pending && this->m_target != nullptr
	&& (state.id == this->m_target->entry || (by != nullptr && by->consume && by->target == this->m_target->id))) {
	this->m_pending = false;
	this->m_requestBlend.reset ();
    }
    this->m_chosen = nullptr;
}

float MotionPlayer::untilExit (const ModelMotion::Transition& transition) const {
    const auto& current = this->m_tracks.back ();
    const float length = this->length (current);
    if (transition.exit == ModelMotion::Exit::Now || current.ended || length <= 0.0f) {
	return 0.0f;
    }
    const float cycle = std::fmod (current.time, length);
    const auto wait = [&] (const float moment) {
	// just past counts as there: a frame rarely ends right on it
	const float ahead = moment - cycle;
	return ahead >= 0.0f ? ahead : ahead + length;
    };
    switch (transition.exit) {
	case ModelMotion::Exit::Cycle:
	    return length - cycle;
	case ModelMotion::Exit::Repeats:
	    return length * static_cast<float> (current.repeats + 1) - current.time;
	case ModelMotion::Exit::Time:
	    return wait (std::min (transition.exitTime, length));
	default:
	    break;
    }
    Track next;
    next.state = this->findState (transition.to);
    const auto theirs = next.state != nullptr ? this->markersOf (next) : std::vector<ModelMotion::Marker> {};
    float soonest = length - cycle;
    bool found = false;
    for (const auto& marker : this->markersOf (current)) {
	const bool counts = transition.exit == ModelMotion::Exit::Marker
	    ? marker.name == transition.exitMarker
	    : std::ranges::any_of (theirs, [&] (const auto& other) { return other.name == marker.name; });
	if (counts) {
	    const float ahead = wait (marker.time * length);
	    soonest = found ? std::min (soonest, ahead) : ahead;
	    found = true;
	}
    }
    return soonest;
}

void MotionPlayer::considerRequest () {
    if (!this->m_pending || this->m_tracks.empty () || this->m_chosen != nullptr) {
	return;
    }
    std::vector<const ModelMotion::Transition*> ways;
    for (const auto& transition : this->m_machine->transitions) {
	if (transition.target == this->m_target->id
	    && std::ranges::find (transition.from, this->m_tracks.back ().state->id) != transition.from.end ()) {
	    ways.push_back (&transition);
	}
    }
    this->m_chosen = ways.empty () ? nullptr : this->choose (ways);
}

void MotionPlayer::leaveCompleted (const float left) {
    auto& current = this->m_tracks.back ();
    std::vector<const ModelMotion::Transition*> ways;
    for (const auto& transition : this->m_machine->transitions) {
	if (!transition.target.has_value ()
	    && std::ranges::find (transition.from, current.state->id) != transition.from.end ()) {
	    ways.push_back (&transition);
	}
    }
    const auto* way = ways.empty () ? nullptr : this->choose (ways);
    const auto* next = way != nullptr ? this->findState (way->to) : nullptr;
    if (next == nullptr) {
	current.time = this->length (current) * static_cast<float> (current.repeats + 1);
	current.ended = true;
	return;
    }
    // it ended, so a later return starts it anew
    current.ended = true;
    this->enter (*next, way, std::nullopt, left);
}

void MotionPlayer::advance (const float seconds) {
    if (this->m_tracks.empty ()) {
	return;
    }
    for (auto& track : this->m_tracks) {
	track.previous = track.time;
	if (track.fadeSeconds > 0.0f) {
	    track.fade = std::min (1.0f, track.fade + seconds / track.fadeSeconds);
	}
    }
    // those that only fade out go on
    for (size_t i = 0; i + 1 < this->m_tracks.size (); i++) {
	auto& track = this->m_tracks[i];
	if (!track.ended) {
	    track.time += seconds * (track.state != nullptr ? track.state->rate : 1.0f);
	}
    }
    if (this->m_tracks.back ().fade >= 1.0f && this->m_tracks.size () > 1) {
	this->m_tracks.erase (this->m_tracks.begin (), this->m_tracks.end () - 1);
    }

    if (this->m_machine == nullptr) {
	this->m_tracks.back ().time += seconds;
	return;
    }

    float left = seconds;
    bool entered = false;
    // several short states can pass in one slow frame, but never without end
    for (int steps = 0; steps < 16 && left >= 0.0f; steps++) {
	this->considerRequest ();
	auto& current = this->m_tracks.back ();
	const float rate = current.state->rate;
	const float length = this->length (current);
	const float toEnd = current.ended
	    ? std::numeric_limits<float>::max ()
	    : std::max (0.0f, length * static_cast<float> (current.repeats + 1) - current.time) / rate;
	const float toExit
	    = this->m_chosen != nullptr ? this->untilExit (*this->m_chosen) / rate : std::numeric_limits<float>::max ();

	if (toExit <= left && toExit <= toEnd) {
	    const auto* way = this->m_chosen;
	    current.time += toExit * rate;
	    left -= toExit;
	    if (const auto* next = this->findState (way->to); next != nullptr) {
		this->enter (*next, way, this->m_requestBlend, 0.0f);
		entered = true;
		continue;
	    }
	    this->m_chosen = nullptr;
	    this->m_pending = false;
	}
	if (toEnd > left || length <= 0.0f) {
	    if (!current.ended) {
		current.time += left * rate;
	    }
	    // what is left of the frame fades it in too
	    if (entered && current.fadeSeconds > 0.0f) {
		current.fade = std::min (1.0f, current.fade + left / current.fadeSeconds);
	    }
	    return;
	}
	current.time += toEnd * rate;
	left -= toEnd;
	this->leaveCompleted (0.0f);
	entered = true;
    }
}

std::vector<MotionPlayer::Part> MotionPlayer::parts () const {
    std::vector<Part> result;
    float room = 1.0f;
    for (auto track = this->m_tracks.rbegin (); track != this->m_tracks.rend () && room > 0.0f; ++track) {
	const bool oldest = std::next (track) == this->m_tracks.rend ();
	const float share = oldest ? room : room * ease (track->easing, track->fade);
	room -= share;
	const float length = this->length (*track);
	const auto phase = [&] (const float time) {
	    if (length <= 0.0f) {
		return 0.0f;
	    }
	    // It runs backwards at a negative rate
	    const float into = std::fmod (time, length);
	    return track->ended ? 1.0f : (into < 0.0f ? into + length : into) / length;
	};
	for (const auto& [clip, weight] : this->mix (*track)) {
	    const auto found = this->m_motion.clips.find (clip);
	    const float seconds = found == this->m_motion.clips.end () ? 0.0f : found->second.seconds;
	    if (weight * share > 0.0f) {
		result.push_back ({ clip, phase (track->time) * seconds, phase (track->previous) * seconds, weight * share });
	    }
	}
    }
    return result;
}

std::vector<MotionPlayer::Event> MotionPlayer::takeEvents () { return std::exchange (this->m_events, {}); }

bool MotionPlayer::requestTarget (const std::string& name, const bool force, const std::optional<float> blend) {
    const auto* target = this->findTarget (name);
    if (target == nullptr || this->m_tracks.empty () || (blend.has_value () && !(*blend >= 0.0f))) {
	return false;
    }
    this->m_target = target;
    this->m_chosen = nullptr;
    this->m_requestBlend = blend;
    const auto* entry = this->findState (target->entry);
    if (force && entry != nullptr) {
	this->m_pending = false;
	this->enter (*entry, nullptr, blend.value_or (0.0f), 0.0f);
	return true;
    }
    this->m_pending = this->m_tracks.back ().state->id != target->entry;
    return true;
}

std::string MotionPlayer::getTarget () const {
    return this->m_machine != nullptr && this->m_target != nullptr ? this->m_target->name : "";
}

std::string MotionPlayer::getState () const {
    return this->m_machine != nullptr && !this->m_tracks.empty () ? this->m_tracks.back ().state->name : "";
}

std::optional<std::vector<std::string>>
MotionPlayer::getAvailableTargetRequests (const std::optional<std::string>& from) const {
    if (this->m_machine == nullptr || this->m_tracks.empty ()) {
	return std::nullopt;
    }
    int state = this->m_tracks.back ().state->id;
    if (from.has_value ()) {
	const auto* target = this->findTarget (*from);
	if (target == nullptr) {
	    return std::nullopt;
	}
	state = target->entry;
    }
    std::vector<std::string> names;
    for (const auto& target : this->m_machine->targets) {
	if (std::ranges::any_of (this->m_machine->transitions, [&] (const auto& transition) {
		return transition.target == target.id
		    && std::ranges::find (transition.from, state) != transition.from.end ();
	    })) {
	    names.push_back (target.name);
	}
    }
    return names;
}

const ModelMotion::Parameter* MotionPlayer::findParameter (const std::string& name) const {
    // Only what this layer mixes by
    const auto used = [this] (const int id) {
	const auto takes = [id] (const ModelMotion::Blend& blend) {
	    return std::ranges::find (blend.parameters, id) != blend.parameters.end ();
	};
	if (this->m_blend != nullptr) {
	    return takes (*this->m_blend);
	}
	return std::ranges::any_of (this->m_machine->states, [&] (const auto& state) {
	    return state.blend && std::ranges::any_of (this->m_motion.blends, [&] (const auto& blend) {
		       return blend.id == state.source && takes (blend);
		   });
	});
    };
    const ModelMotion::Parameter* byId = nullptr;
    for (const auto& parameter : this->m_motion.parameters) {
	if (!used (parameter.id)) {
	    continue;
	}
	if (parameter.name == name) {
	    return &parameter;
	}
	if (std::to_string (parameter.id) == name) {
	    byId = &parameter;
	}
    }
    return byId;
}

bool MotionPlayer::setBlendParameter (const std::string& name, const float value) {
    const auto* parameter = this->findParameter (name);
    if (parameter == nullptr || !std::isfinite (value)) {
	return false;
    }
    this->m_values[parameter->id] = std::clamp (value, parameter->minimum, parameter->maximum);
    return true;
}

std::optional<float> MotionPlayer::getBlendParameter (const std::string& name) const {
    const auto* parameter = this->findParameter (name);
    if (parameter == nullptr) {
	return std::nullopt;
    }
    const auto set = this->m_values.find (parameter->id);
    return set == this->m_values.end () ? parameter->initial : set->second;
}

bool MotionPlayer::resetBlendParameter (const std::string& name) {
    const auto* parameter = this->findParameter (name);
    if (parameter != nullptr) {
	this->m_values.erase (parameter->id);
    }
    return parameter != nullptr;
}

bool MotionPlayer::resetBlendParameters () {
    this->m_values.clear ();
    return true;
}
