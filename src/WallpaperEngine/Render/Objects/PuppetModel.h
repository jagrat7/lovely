#pragma once

#include <cstdint>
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
    };
    struct Motion {
	glm::mat4 world { 1 };
	glm::vec2 offset { 0 }, velocity { 0 };
	float angle = 0, spin = 0;
    };
    /** What the bones remember between frames. */
    struct Simulation {
	std::vector<Motion> motion;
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
    };
    std::vector<Controller> controllers;
    /** Chains to solve once their first bone is placed. */
    std::vector<Chain> chains;
    bool simulated = false;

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
	/** The bone whose way moves the whole model instead, so it stays put here; -1 for none. */
	int rootBone = -1;
	bool rootPosition = false, rootRotation = false;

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

    /**
     * The skin matrices at `time`. With `state`, bones swing from where they were the last time, so
     * `object`, the puppet's place in the scene, makes them trail behind when the puppet moves.
     */
    void evaluateSkinning (
	const std::vector<ActiveLayer>& layers, double time, std::vector<glm::mat4>& out, Simulation* state = nullptr,
	const glm::mat4& object = glm::mat4 (1.0f)
    ) const;

    void skinPositions (const std::vector<glm::mat4>& skin, std::vector<glm::vec3>& out) const;

    /** Parses supported skinned MDLV containers; malformed or unsupported records return nullopt. */
    static std::optional<PuppetModel> parse (const std::vector<char>& data, std::string& error, bool model3D = false);
};

} // namespace WallpaperEngine::Render::Objects
