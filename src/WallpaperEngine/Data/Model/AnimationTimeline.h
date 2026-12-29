#pragma once

#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

namespace WallpaperEngine::Data::Model {

/** A key's handle: x in halves of the gap to the key it points at, y in the value's own unit. Both 0 when off. */
struct AnimationTangent {
    float x = 0.0f;
    float y = 0.0f;
};

struct AnimationKeyframe {
    float frame = 0.0f;
    float value = 0.0f;
    AnimationTangent back;
    AnimationTangent front;
    /** The value before this key holds until it, instead of moving towards it */
    bool step = false;
};

enum class AnimationMode {
    Unknown,
    Single,
    Loop,
    Mirror,
    /** One pass a day, from midnight to midnight */
    TimeOfDay,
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
    std::string name;
    float rate = 1.0f;
    bool startPaused = false;
    /** Starts at a random frame */
    bool random = false;
    /** The property of the same layer whose clock it shares, if any */
    std::string parent;
    /** The scene's global animation whose clock it shares */
    std::optional<int> global;
    /** A loop that eases from its last key back to its first */
    bool wrapLoop = false;

    /** Takes over the timing of the global animation this one shares */
    void follow (const AnimationTimeline& shared);
    /** Carries the keys on past both ends when the loop wraps, for the seam to use their handles. Once, when complete
     */
    void closeLoop ();

    [[nodiscard]] glm::vec4 evaluate (float frame) const;

    /**
     * The events playback reaches after `from` and up to `to`, in the order it reaches them. Both are
     * seconds since the animation started, not folded into one cycle. Frame 0 is reached at the start
     * too, so a negative `from` includes it. An event fires once per call, however long the frame took.
     */
    [[nodiscard]] std::vector<const AnimationEvent*> eventsBetween (double from, double to) const;
};

} // namespace WallpaperEngine::Data::Model
