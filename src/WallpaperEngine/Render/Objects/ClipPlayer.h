#pragma once

#include "PuppetModel.h"
#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/MotionPlayer.h"

#include <list>
#include <map>
#include <memory>
#include <vector>

namespace WallpaperEngine::Render::Objects {
/**
 * The animation layers of a puppet or model: clips of its file that play at once and blend. A scene brings
 * some and scripts can add more. Each has a clock of its own, which scripts can stop and move.
 */
class ClipPlayer {
public:
    /** A blend animation or state machine a layer plays instead of a clip */
    struct Motion {
	MotionPlayer player;
	/** What the preview or a user property last set, so scripts' own values stay */
	int lastTarget;
	std::map<std::string, float> lastParameters = {};
    };
    struct Layer {
	/** Scripts hold on to layers by this */
	int handle;
	std::string name;
	/** Null for a layer with a motion */
	const PuppetModel::Clip* clip;
	Data::Model::ImageAnimationLayer* settings;
	/** Behind `settings`, for a layer a script added */
	std::unique_ptr<Data::Model::ImageAnimationLayer> own = nullptr;
	/** Goes away once it has played */
	bool once = false;
	bool playing = true;
	std::unique_ptr<Motion> motion = nullptr;
	/** Seconds into the clip at its own speed, not folded into one cycle */
	double position = 0.0;
	/** The setting `clip` was found by, for a layer of the scene */
	int clipId = 0;

	[[nodiscard]] PuppetModel::ActiveLayer active () const;
	[[nodiscard]] float getFrame () const { return clip == nullptr ? 0.0f : this->active ().sampleFrame (0.0); }
	void setFrame (float frame);
	void play ();
	void stop ();
    };

    explicit ClipPlayer (const PuppetModel& model) : m_model (model) { }

    /** Takes in a layer of the scene. False when the model has no such clip yet */
    bool add (Data::Model::ImageAnimationLayer& settings);
    /** Takes in a layer of the scene that plays a motion, which whoever draws the model moves on */
    void add (Data::Model::ImageAnimationLayer& settings, std::unique_ptr<Motion> motion);
    /**
     * Adds a layer for a script, from settings as scene.json has them, with the clip's name or id as
     * `animation`. Null when there is no such clip
     */
    Layer* add (const Data::JSON::JSON& settings, bool once);
    bool remove (int handle);
    [[nodiscard]] Layer* find (int handle);
    [[nodiscard]] const std::list<Layer>& getLayers () const { return m_layers; }

    /** Moves the clips on to a time of the scene. Returns the layers that reached their end */
    std::vector<int> advance (double time);

    /** The clips that show, with their clocks */
    void collect (std::vector<PuppetModel::ActiveLayer>& result) const;

private:
    const PuppetModel& m_model;
    /** A list, as layers keep their addresses in it */
    std::list<Layer> m_layers = {};
    int m_nextHandle = 1;
    double m_time = -1.0;
};
} // namespace WallpaperEngine::Render::Objects
