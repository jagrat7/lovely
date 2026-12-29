#pragma once

#include "WallpaperEngine/Data/Model/AnimationTimeline.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace WallpaperEngine::Render {
class CObject;

/** Where a timeline is. Properties animated together, on one layer or across the scene, share one. */
class AnimationClock {
public:
    explicit AnimationClock (const Data::Model::AnimationTimeline& timeline);

    /** Moves on by some seconds. `timeOfDay` is the part of the day that has passed, for timelines that follow it. */
    void advance (double delta, double timeOfDay);

    void play ();
    void pause () { m_playing = false; }
    void stop ();
    [[nodiscard]] bool isPlaying () const { return m_playing; }
    /** The frame that shows, between 0 and the length */
    [[nodiscard]] double getFrame () const;
    void setFrame (double frame);

    /** Seconds since the start before and after the last advance, not folded into one cycle; the same when still */
    [[nodiscard]] std::pair<double, double> getPassed () const { return { m_from, m_elapsed }; }

    [[nodiscard]] const std::string& getName () const { return m_name; }
    [[nodiscard]] float getFps () const { return m_fps; }
    [[nodiscard]] float getLength () const { return m_length; }

    double rate = 1.0;

private:
    std::string m_name;
    Data::Model::AnimationMode m_mode;
    float m_fps;
    float m_length;
    bool m_playing;
    double m_elapsed = 0.0;
    /** Before the start at first, so events on frame 0 run */
    double m_from = -1.0;
    bool m_started = false;
};

/** Plays the timelines of a scene's properties. */
class AnimationPlayer {
public:
    struct Animation {
	/** Scripts hold on to animations by this */
	int handle;
	/** The property's name in the script API */
	std::string property;
	Data::Model::DynamicValue* value;
	/** The layer it is on, or null for one of the scene's own settings */
	const CObject* object;
	std::shared_ptr<AnimationClock> clock;
	/** The frame the value was last set to, so a script can write to a property whose animation stands still */
	double shown = -1.0;
    };
    /** An event that playback just passed */
    struct Reached {
	const CObject* object;
	Data::Model::AnimationEvent event;
    };

    /** @param shared The scene's global animations, by their ids. It has to outlive the player */
    explicit AnimationPlayer (const std::map<int, Data::Model::AnimationTimeline>& shared);

    /** Takes in the value's timeline, once. */
    void add (Data::Model::DynamicValue& value, const CObject* object, const std::string& property);
    void remove (const CObject& object);

    /** Moves every clock on, sets the values, and returns the events passed in the order they were reached. */
    std::vector<Reached> tick (double delta, double timeOfDay);

    [[nodiscard]] const std::vector<Animation>& getAnimations () const { return m_animations; }
    [[nodiscard]] AnimationClock* getClock (int handle) const;

private:
    void share ();

    std::vector<Animation> m_animations = {};
    struct Shared {
	const Data::Model::AnimationTimeline& timeline;
	std::shared_ptr<AnimationClock> clock;
    };
    std::map<int, Shared> m_shared = {};
    int m_nextHandle = 1;
    /** Something was added since clocks were last shared; a property can come before the one it follows */
    bool m_grown = false;
};
} // namespace WallpaperEngine::Render
