#pragma once

#include <cstdint>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <optional>
#include <string>
#include <vector>

namespace WallpaperEngine::Render::Objects {

class PuppetModel {
public:
    struct Key {
	glm::vec3 position { 0.0f };
	glm::vec3 rotation { 0.0f };
	glm::vec3 scale { 1.0f };
    };

    /** How a bone swings, slides or springs back (the bone's JSON settings), in the puppet's plane. */
    struct Dynamics {
	bool rotate = false, translate = false;
	/** Springs back to the pose; a rigid bone only keeps the motion it was given. */
	bool spring = false;
	bool gravity = false, limitAngle = false, limitSpin = false;
	bool lockAngle = false, lockX = false, lockY = false;
	float rotationStiffness = 200, rotationFriction = 20, rotationInertia = 0.7f;
	float translationStiffness = 200, translationFriction = 20, translationInertia = 0.7f;
	glm::vec2 gravityDirection { 0, -1 }, tip { 100, 0 };
	float gravityStrength = 20, maximumDistance = 200, maximumSpin = 100;
	float minimumAngle = -3.1415927f, maximumAngle = 3.1415927f;
	/** The end of an IK chain keeps its parent's direction instead of its controller's. */
	bool freeEnd = false;
	/** A joint inside a chain that turns no further than this from the bone before it. */
	bool limitJoint = false;
	float minimumJoint = -3.1415927f, maximumJoint = 3.1415927f;
	/** The end of a chain turns to a target out of reach, fully so from this far past it. */
	float overstretch = 0;
	/** The same settings for a 3D model, whose bones swing about any axis. */
	glm::vec3 spatialTip { 100, 0, 0 }, spatialGravity { 0, -1, 0 };
	glm::vec3 lowestTurn { -3.1415927f }, highestTurn { 3.1415927f };
	glm::bvec3 lockTurn { false }, lockMove { false };
	/** A rope that stretches when its ends are further apart than it is long. */
	bool stretch = false;
	/** How a rope falls: its weight, and how much of its speed it loses each frame. */
	float mass = 20, drag = 0.04f;
    };
    struct Motion {
	glm::mat4 world { 1 };
	glm::vec2 offset { 0 }, velocity { 0 };
	float angle = 0, spin = 0;
    };
    struct SpatialMotion {
	glm::mat4 world { 1 };
	glm::vec3 offset { 0 }, velocity { 0 }, turn { 0 }, spin { 0 };
    };
    /** What the bones remember between frames. */
    struct Simulation {
	std::vector<Motion> motion;
	/** The same for a 3D model. */
	std::vector<SpatialMotion> spatial;
	/** Where the bones of ropes are in the scene, now and a frame ago. */
	std::vector<glm::vec2> rope, ropeBefore;
	double lastTime = -1;
    };
    /** A point a chain of bones reaches for (`kind` 0), or bends towards (`kind` 1). */
    struct Controller {
	int bone;
	uint32_t kind;
	glm::mat4 matrix;
    };
    struct Chain {
	/** From the bone that stays in place to the one that reaches. */
	std::vector<int> joints;
	float length = 0, minimum = 0;
	bool stretch = false;
	/** Hangs from its first bone instead of bending towards a target. */
	bool rope = false;
    };
    /** Puts a bone where `target` is, by an amount the playing animations set. */
    struct Rule {
	int bone, target;
	/** Only its place, not how it is turned. */
	bool placeOnly;
    };
    std::vector<Rule> rules;
    /** The bones, each after the ones that decide where it is. */
    std::vector<int> order;
    struct Attachment {
	int bone;
	std::string name;
	glm::mat4 matrix;
    };
    std::vector<Attachment> attachments;

    /** A run of indices drawn in one go, in the order of its bone's priority. */
    struct Part {
	uint32_t bone, first, count;
    };
    std::vector<Part> parts;
    /** Draws the parts `clipped` only over the painted places of the parts `by`. */
    struct Mask {
	std::string texture;
	bool invert, hide, additive;
	std::vector<uint32_t> clipped, by;
    };
    std::vector<Mask> masks;
    /** Another placing of some vertices, by the row each has. */
    struct Morph {
	std::vector<glm::vec3> offsets;
	std::vector<float> alphas;
	/** Only near this bone (`mode` 1), or along its X axis (2): less from `start` to `end` away. */
	uint32_t bone = 0, mode = 0;
	float start = 0, end = 0;
    };
    struct MorphSet {
	/** Per vertex, 1 more than its row in the morphs, or 0 for one no morph moves. */
	std::vector<uint32_t> rows;
	std::vector<Morph> morphs;
    };
    /** One for each mesh; a puppet draws only the first. */
    std::vector<MorphSet> morphSets;
    std::vector<int> priorities;
    std::vector<Controller> controllers;
    /** Chains to solve once their first bone is placed. */
    std::vector<Chain> chains;
    bool simulated = false;
    /** A 3D model rather than a picture. */
    bool solid = false;

    struct Bone {
	int parent { -1 };
	glm::mat4 bindLocal { 1.0f };
	glm::mat4 bindWorldInverse { 1.0f };
	Key bindTransform;
	Dynamics dynamics;
    };

    enum class PlaybackMode { Loop, Mirror, Single };

    struct Clip {
	/** Referenced by the scene object's animationlayers[].animation */
	uint64_t id { 0 };
	std::string name;
	PlaybackMode mode { PlaybackMode::Loop };
	float fps { 30.0f };
	uint32_t frameCount { 0 };
	/** [bone][record]; record count = frameCount+1, record 0 = first authored sample */
	std::vector<std::vector<Key>> channels;
	std::vector<uint32_t> channelFlags;
	std::vector<std::vector<Key>> targets;
	/** A number per frame: for each rule, for each bone's opacity and priority, and for morphs. */
	std::vector<std::vector<float>> rules, alphas, priorities;
	struct MorphTrack {
	    uint32_t mesh, morph;
	    std::vector<float> weights;
	};
	std::vector<MorphTrack> morphs;
    };

    struct ActiveLayer {
	const Clip* clip { nullptr };
	float rate { 1.0f };
	float blend { 1.0f };
	bool additive { true };
	bool blendIn = false, blendOut = false;
	float blendTime = 0;
	/** Holds this frame instead of playing, from 0 up. */
	float frame = -1;
	/** `frame` is where a blend or state machine is now, so what swings goes on */
	bool plays = false;
	/** The bone whose way moves the whole model instead, so it stays put here; -1 for none. */
	int rootBone = -1;
	bool rootPosition = false, rootRotation = false;
	/** Seconds into the clip at its own speed, for a layer that keeps its own time */
	std::optional<double> position = std::nullopt;

	float sampleFrame (double time) const;
	/** Strength at `time`, with the fades at the clip's ends. */
	float weight (double time) const;
    };

    struct Vertex {
	glm::vec3 position, normal;
	glm::vec4 tangent;
	glm::vec2 uv;
	uint32_t color = 0xffffffff;
    };
    struct Mesh {
	std::string material;
	std::vector<Vertex> vertices;
	std::vector<uint16_t> indices;
	std::vector<glm::uvec4> joints;
	std::vector<glm::vec4> weights;
    };
    std::vector<Mesh> meshes;

    // mesh (bind pose, image-local coordinates)
    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> uvs;
    std::vector<uint16_t> indices;
    std::vector<glm::uvec4> blendIndices;
    std::vector<glm::vec4> blendWeights;

    std::vector<Bone> bones;
    std::vector<Clip> clips;

    [[nodiscard]] const Clip* findClip (uint64_t id) const;
    /** Where a bone is at a frame, within the bone it hangs on. */
    [[nodiscard]] static Key boneAt (const Clip& clip, int bone, float frame);
    [[nodiscard]] bool hasAnimation () const { return !bones.empty () && !clips.empty (); }

    /** What the playing animations do to the picture besides moving bones. */
    struct Surface {
	/** How opaque each bone's part is; empty when all of it is. */
	std::vector<float> alphas;
	/** How much of each mesh's morphs shows. */
	std::vector<std::vector<float>> morphs;
	/** The parts from back to front. */
	std::vector<uint32_t> order;
    };
    void evaluateSurface (const std::vector<ActiveLayer>& layers, double time, Surface& out) const;
    /**
     * How far a mesh's morphs move a vertex before its bones do, and in `alpha` how opaque they
     * leave it. `place` is where the bones alone put it.
     */
    [[nodiscard]] glm::vec3 morphVertex (
	const Surface& surface, const std::vector<glm::mat4>& skin, size_t mesh, size_t vertex, const glm::vec3& place,
	float& alpha
    ) const;
    /** Whether anything but its bones changes how it is drawn. */
    [[nodiscard]] bool hasSurface () const;

    /** What pulls on ropes: the scene's gravity, and how it blows. */
    struct Weather {
	glm::vec2 gravity, wind;
	Weather () : gravity (0, -1), wind (0) { }
    };

    /**
     * The skin matrices at `time`. With `state`, bones swing from where they were the last time, so
     * `object`, the puppet's place in the scene, makes them trail behind when the puppet moves.
     */
    void evaluateSkinning (
	const std::vector<ActiveLayer>& layers, double time, std::vector<glm::mat4>& out, Simulation* state = nullptr,
	const glm::mat4& object = glm::mat4 (1.0f), const Weather& weather = {}
    ) const;

    /** The vertices of a puppet moved by its bones and morphs, and how opaque each one is. */
    void skinPositions (
	const std::vector<glm::mat4>& skin, std::vector<glm::vec3>& out, const Surface* surface = nullptr,
	std::vector<float>* alphas = nullptr
    ) const;

    /** Parses supported skinned MDLV containers; malformed or unsupported records return nullopt. */
    static std::optional<PuppetModel> parse (const std::vector<char>& data, std::string& error, bool model3D = false);
};

} // namespace WallpaperEngine::Render::Objects
