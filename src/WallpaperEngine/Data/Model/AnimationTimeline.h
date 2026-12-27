#pragma once

#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace WallpaperEngine::Data::Model {

struct AnimationTangent {
    bool enabled = false;
    float x = 0.0f;
    float y = 0.0f;
};

struct AnimationKeyframe {
    float frame = 0.0f;
    float value = 0.0f;
    AnimationTangent back;
    AnimationTangent front;
};

enum class AnimationMode {
    Unknown,
    Single,
    Loop,
    Mirror,
};

/** A named frame that calls animationEvent() in the scripts on the animation's layer. */
struct AnimationEvent {
    std::string name;
    float frame = 0.0f;
    /** "enter" or "exit" for the events of a state machine's states, which have no frame */
    std::string lifecycle;
    std::string stateMachine;
    std::string state;
};

struct AnimationTimeline {
    std::vector<std::vector<AnimationKeyframe>> channels;
    AnimationMode mode = AnimationMode::Unknown;
    float fps = 30.0f;
    float length = 0.0f;
    bool relative = false;
    glm::vec4 baseValue = {};
    std::vector<AnimationEvent> events;

    [[nodiscard]] glm::vec4 evaluate (double elapsedSeconds) const;

    /**
     * The events playback reaches after `from` and up to `to`, in the order it reaches them. Both are
     * seconds since the animation started, not folded into one cycle. Frame 0 is reached at the start
     * too, so a negative `from` includes it. An event fires once per call, however long the frame took.
     */
    [[nodiscard]] std::vector<const AnimationEvent*> eventsBetween (double from, double to) const;

    /** Total timeline duration in seconds (length is in frames). */
    [[nodiscard]] double durationSeconds () const {
	return this->fps > 0.0f ? static_cast<double> (this->length) / static_cast<double> (this->fps) : 0.0;
    }
};

} // namespace WallpaperEngine::Data::Model
