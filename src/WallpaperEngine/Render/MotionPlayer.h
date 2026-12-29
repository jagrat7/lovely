#pragma once

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace WallpaperEngine::Render {

/** Blend animations and state machines of a 3D model, as Wallpaper Engine 2.9's model editor makes them. */
struct ModelMotion {
    struct Marker {
	std::string name;
	/** Seconds into its animation */
	float time = 0.0f;
    };
    struct Clip {
	float seconds = 0.0f;
	std::vector<Marker> markers;
    };
    struct Parameter {
	int id = 0;
	std::string name;
	float minimum = 0.0f, maximum = 1.0f, initial = 0.0f;
    };
    struct Blend {
	struct Sample {
	    int clip = 0;
	    glm::vec2 at {};
	};
	int id = 0;
	std::string name;
	std::vector<int> parameters;
	std::vector<Sample> samples;
	/** The samples' Delaunay triangles, worked out when they are first needed */
	mutable std::optional<std::vector<std::array<size_t, 3>>> triangles = std::nullopt;
    };
    struct State {
	int id = 0;
	std::string name;
	/** `source` is a blend's id rather than a clip's */
	bool blend = false;
	int source = 0;
	float rate = 1.0f;
	int fewestRepeats = 0, mostRepeats = 0;
	bool resume = false;
	std::vector<std::string> onEnter, onExit;
    };
    enum class Exit { Now, Cycle, Repeats, Common, Marker, Time };
    enum class Start { Beginning, Time, Share, Cycle, Markers };
    enum class Easing { Linear, In, Out, InOut };
    struct Transition {
	std::vector<int> from;
	int to = 0;
	/** Taken when its state has played out, when there is none */
	std::optional<int> target;
	float blend = 0.0f;
	Easing easing = Easing::Linear;
	float weight = 1.0f;
	Exit exit = Exit::Now;
	std::string exitMarker;
	float exitTime = 0.0f;
	Start start = Start::Beginning;
	float startAt = 0.0f;
	bool consume = false;
    };
    struct Target {
	int id = 0;
	std::string name;
	int entry = 0;
    };
    struct Machine {
	int id = 0;
	std::string name;
	int initial = 0;
	std::vector<Target> targets;
	std::vector<State> states;
	std::vector<Transition> transitions;
    };
    /** The bone whose way moves the whole model */
    struct Root {
	int bone = 0;
	bool position = true, rotation = true;
    };

    std::map<int, Clip> clips;
    std::vector<Parameter> parameters;
    std::vector<Blend> blends;
    std::vector<Machine> machines;
    std::optional<Root> root;
};

/** Plays one blend animation or state machine on one animation layer. */
class MotionPlayer {
public:
    /** A clip that shows, how much of the whole it is, and what it moved through since the last frame. */
    struct Part {
	int clip = 0;
	/** Seconds into it */
	float time = 0.0f;
	float previous = 0.0f;
	float weight = 1.0f;
    };
    struct Event {
	std::string name;
	bool enter = true;
	std::string machine, state;
    };
    /** A number from 0 up to, and not including, 1 */
    using Random = std::function<float ()>;

    MotionPlayer (const ModelMotion& motion, const ModelMotion::Blend& blend, Random random);
    MotionPlayer (const ModelMotion& motion, const ModelMotion::Machine& machine, std::optional<int> target, Random random);

    void advance (float seconds);
    /** What shows now; the weights add up to one. */
    [[nodiscard]] std::vector<Part> parts () const;
    /** The events of the states entered and left since the last call. */
    std::vector<Event> takeEvents ();

    // As IAnimationLayer in lib.sceneScript.d.ts
    bool requestTarget (const std::string& name, bool force = false, std::optional<float> blend = std::nullopt);
    [[nodiscard]] std::string getTarget () const;
    [[nodiscard]] std::string getState () const;
    [[nodiscard]] std::optional<std::vector<std::string>>
    getAvailableTargetRequests (const std::optional<std::string>& from = std::nullopt) const;
    bool setBlendParameter (const std::string& name, float value);
    [[nodiscard]] std::optional<float> getBlendParameter (const std::string& name) const;
    bool resetBlendParameter (const std::string& name);
    /** All of them; a state machine without any has nothing to reset, which is no failure. */
    bool resetBlendParameters ();

    /** How much of each sample of a blend shows where its parameters are. */
    static std::vector<float> sampleWeights (const ModelMotion::Blend& blend, glm::vec2 at);

private:
    /** A state, or the lone blend, that plays or still fades out. */
    struct Track {
	const ModelMotion::State* state = nullptr;
	/** Seconds played, over all its repeats */
	float time = 0.0f, previous = 0.0f;
	int repeats = 0;
	/** How far it has faded in over those before it, from 0 to 1 */
	float fade = 1.0f;
	float fadeSeconds = 0.0f;
	ModelMotion::Easing easing = ModelMotion::Easing::Linear;
	bool ended = false;
    };
    struct Mix {
	int clip;
	float weight;
    };

    [[nodiscard]] std::vector<Mix> mix (const Track& track) const;
    [[nodiscard]] float length (const Track& track) const;
    [[nodiscard]] const ModelMotion::State* findState (int id) const;
    [[nodiscard]] const ModelMotion::Target* findTarget (const std::string& name) const;
    [[nodiscard]] const ModelMotion::Parameter* findParameter (const std::string& name) const;
    [[nodiscard]] glm::vec2 valuesOf (const ModelMotion::Blend& blend) const;
    /** Named moments of what a state plays, as shares of its length */
    [[nodiscard]] std::vector<ModelMotion::Marker> markersOf (const Track& track) const;
    [[nodiscard]] const ModelMotion::Transition* choose (const std::vector<const ModelMotion::Transition*>& from) const;
    /** Seconds until a request may leave the current state; 0 when it may now */
    [[nodiscard]] float untilExit (const ModelMotion::Transition& transition) const;
    void enter (const ModelMotion::State& state, const ModelMotion::Transition* by, std::optional<float> blend, float carried);
    void considerRequest ();
    void leaveCompleted (float left);

    const ModelMotion& m_motion;
    const ModelMotion::Blend* m_blend = nullptr;
    const ModelMotion::Machine* m_machine = nullptr;
    Random m_random;
    /** Oldest first; the last is the current one */
    std::vector<Track> m_tracks;
    std::map<int, float> m_values;
    std::map<int, float> m_left;
    const ModelMotion::Target* m_target = nullptr;
    bool m_pending = false;
    /** The way picked for the request that waits, so it isn't drawn anew every frame */
    const ModelMotion::Transition* m_chosen = nullptr;
    std::optional<float> m_requestBlend;
    std::vector<Event> m_events;
};
} // namespace WallpaperEngine::Render
