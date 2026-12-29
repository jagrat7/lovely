#include "PuppetModel.h"
#include "PuppetRope.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>
#include <numeric>
#include <set>
#include <sstream>
#include <unordered_set>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

using namespace WallpaperEngine::Render::Objects;

namespace {

// Accumulate area-weighted face normals and UV tangents for older exports.
void buildBasis (PuppetModel::Mesh& mesh, uint32_t format) {
    if ((format & 6) == 6) {
	return;
    }
    auto& vertices = mesh.vertices;
    for (size_t i = 0; i < mesh.indices.size (); i += 3) {
	auto& a = vertices[mesh.indices[i]];
	auto& b = vertices[mesh.indices[i + 1]];
	auto& c = vertices[mesh.indices[i + 2]];
	const auto u = b.position - a.position, v = c.position - a.position;
	const auto s = b.uv - a.uv, t = c.uv - a.uv;
	const float det = s.x * t.y - t.x * s.y;
	for (auto* vertex : { &a, &b, &c }) {
	    if (!(format & 2)) {
		vertex->normal += glm::cross (u, v);
	    }
	    if (!(format & 4) && std::abs (det) > 1e-8f) {
		vertex->tangent += glm::vec4 ((u * t.y - v * s.y) / det, 0);
	    }
	}
    }
    for (auto& vertex : vertices) {
	auto& n = vertex.normal;
	n = glm::length (n) > 1e-8f ? glm::normalize (n) : glm::vec3 (0, 0, 1);
	auto t = glm::vec3 (vertex.tangent);
	t -= n * glm::dot (n, t);
	if (glm::length (t) < 1e-8f) {
	    t = glm::cross (std::abs (n.y) < 0.9f ? glm::vec3 (0, 1, 0) : glm::vec3 (1, 0, 0), n);
	}
	vertex.tangent = glm::vec4 (glm::normalize (t), vertex.tangent.w);
    }
}

/** Bounded little-endian cursor; all reads are validated against the buffer */
struct Cursor {
    const char* data;
    size_t size;
    size_t off { 0 };
    bool ok { true };

    bool contains (size_t bytes) const { return ok && off <= size && bytes <= size - off; }

    template <typename T> T read () {
	T value {};
	if (!contains (sizeof (T))) {
	    ok = false;
	    return value;
	}
	std::memcpy (&value, data + off, sizeof (T));
	off += sizeof (T);
	return value;
    }

    std::string readCString () {
	if (!contains (1)) {
	    ok = false;
	    return {};
	}
	const auto* end = static_cast<const char*> (std::memchr (data + off, 0, size - off));
	if (end == nullptr) {
	    ok = false;
	    return {};
	}
	std::string value (data + off, end);
	off = static_cast<size_t> (end - data) + 1;
	return value;
    }

    void skip (size_t bytes) {
	if (!contains (bytes)) {
	    ok = false;
	    return;
	}
	off += bytes;
    }

    size_t blob (size_t multiple = 1) {
	const auto bytes = read<uint32_t> ();
	if (multiple == 0 || bytes % multiple != 0) {
	    ok = false;
	}
	skip (bytes);
	return bytes;
    }
};

struct Section {
    std::string tag;
    unsigned version;
    size_t begin;
    size_t end;
};

struct SkeletonCounts {
    uint32_t controllers { 0 };
    uint32_t blendRules { 0 };
};

unsigned tagVersion (const std::string& tag) {
    if (tag.size () != 8 || !std::all_of (tag.begin () + 4, tag.end (), [] (char c) { return c >= '0' && c <= '9'; })) {
	return 0;
    }
    unsigned version = 0;
    for (size_t i = 4; i < 8; ++i) {
	version = version * 10 + static_cast<unsigned> (tag[i] - '0');
    }
    return version;
}

bool finiteMatrix (const glm::mat4& matrix) {
    for (unsigned c = 0; c < 4; ++c) {
	for (unsigned r = 0; r < 4; ++r) {
	    if (!std::isfinite (matrix[c][r])) {
		return false;
	    }
	}
    }
    return true;
}

/** File matrices use row vectors; memcpy into column-major glm transposes them.
 */
glm::mat4 readFileMatrix (Cursor& cur) {
    glm::mat4 out (1.0f);
    float values[16];
    for (float& value : values) {
	value = cur.read<float> ();
    }
    if (cur.ok) {
	std::memcpy (&out, values, sizeof (values));
    }
    if (!finiteMatrix (out)) {
	cur.ok = false;
    }
    return out;
}

/** The settings the engine reads from a bone (wallpaper64.exe FUN_140261cd0). */
PuppetModel::Dynamics readDynamics (const std::string& text) {
    PuppetModel::Dynamics result;
    const auto json = nlohmann::json::parse (text, nullptr, false);
    if (!json.is_object ()) {
	return result;
    }
    const auto flag = [&] (const char* key) { return json.contains (key) && json[key] == true; };
    const auto off = [&] (const char* key) { return json.contains (key) && json[key] == false; };
    const auto number = [&] (const char* key, float& value) {
	if (json.contains (key) && json[key].is_number ()) {
	    value = std::clamp (json[key].get<float> (), 0.0f, 100000.0f);
	}
    };
    const auto vector = [&] (const char* key, glm::vec3 value) {
	if (json.contains (key) && json[key].is_string ()) {
	    std::istringstream input (json[key].get<std::string> ());
	    glm::vec3 read;
	    if (input >> read.x >> read.y >> read.z && std::isfinite (glm::length (read))) {
		return read;
	    }
	}
	return value;
    };
    result.freeEnd = flag ("ikfe");
    result.stretch = flag ("ikse");
    result.gravity = flag ("ge");
    number ("m", result.gravityStrength);
    result.mass = result.gravityStrength;
    float drag = 20;
    number ("tf", drag);
    result.drag = std::clamp (drag * drag / 10000, 0.0f, 1.0f);
    if (flag ("ikr")) {
	result.overstretch = 25;
	number ("ikrd", result.overstretch);
	result.overstretch = std::max (result.overstretch, 1.0f);
    }
    result.limitJoint = flag ("ikce");
    for (const auto& [key, value] : { std::pair { "ikrminl", &result.minimumJoint }, { "ikrmaxl", &result.maximumJoint } }) {
	if (json.contains (key) && json[key].is_number () && std::isfinite (json[key].get<float> ())) {
	    *value = json[key].get<float> ();
	}
    }
    result.spring = flag ("se") && !flag ("re");
    if (!flag ("se") && !flag ("re")) {
	return result;
    }
    result.rotate = flag ("r");
    result.translate = flag ("t");
    result.limitAngle = flag ("la");
    result.limitSpin = flag ("lt");
    result.lockAngle = off ("raz");
    result.lockX = off ("tax");
    result.lockY = off ("tay");
    number ("rs", result.rotationStiffness);
    number ("rf", result.rotationFriction);
    number ("ts", result.translationStiffness);
    number ("tf", result.translationFriction);
    number ("tm", result.maximumDistance);
    number ("ltmax", result.maximumSpin);
    float inertia = 30;
    number ("ri", inertia);
    result.rotationInertia = 1 - inertia / 100;
    inertia = 30;
    number ("ti", inertia);
    result.translationInertia = 1 - inertia / 100;
    result.gravityDirection = vector ("gd", { 0, -1, 0 });
    result.spatialGravity = vector ("gd", { 0, -1, 0 });
    result.spatialTip = vector ("tipposition", vector ("tp", { 100, 0, 0 }));
    result.tip = result.spatialTip;
    result.lowestTurn = vector ("lamin", glm::vec3 (-glm::pi<float> ()));
    result.highestTurn = vector ("lamax", glm::vec3 (glm::pi<float> ()));
    result.lockTurn = { off ("rax"), off ("ray"), off ("raz") };
    result.lockMove = { off ("tax"), off ("tay"), off ("taz") };
    result.minimumAngle = vector ("lamin", { 0, 0, -glm::pi<float> () }).z;
    result.maximumAngle = std::max (result.minimumAngle, vector ("lamax", { 0, 0, glm::pi<float> () }).z);
    return result;
}

/** Every bone looks through the rules and chains on every frame, so a file gets no more of either */
constexpr size_t MOST_TIES = 1024;

/**
 * The chains of bones that reach for a controller. A set lists its first bone and controllers, then
 * for each branch the bones that reach, with the joints on the way.
 */
bool parseChains (Cursor& cur, PuppetModel& model, uint32_t boneCount) {
    const auto parents = cur.read<uint16_t> ();
    if (!cur.contains (4 * static_cast<size_t> (parents))) {
	return false;
    }
    cur.skip (4 * static_cast<size_t> (parents));
    for (uint32_t i = 0; i < parents && cur.ok; ++i) {
	cur.skip (16 * static_cast<size_t> (cur.read<uint16_t> ()));
    }
    const auto sets = cur.read<uint16_t> ();
    for (uint32_t set = 0; set < sets && cur.ok; ++set) {
	cur.read<uint32_t> ();
	cur.skip (4 * static_cast<size_t> (cur.read<uint32_t> ()));
	const auto branches = cur.read<uint16_t> ();
	for (uint32_t branch = 0; branch < branches && cur.ok; ++branch) {
	    cur.read<uint32_t> ();
	    const auto ends = cur.read<uint16_t> ();
	    for (uint32_t end = 0; end < ends && cur.ok; ++end) {
		cur.read<uint32_t> ();
		const auto flags = cur.read<uint32_t> ();
		PuppetModel::Chain chain;
		chain.stretch = flags & 2;
		chain.rope = flags & 4;
		chain.length = cur.read<float> ();
		chain.minimum = cur.read<float> ();
		const auto joints = cur.read<uint16_t> ();
		for (uint32_t i = 0; i < joints && cur.ok; ++i) {
		    const auto joint = cur.read<uint32_t> ();
		    if (joint >= boneCount) {
			return false;
		    }
		    chain.joints.push_back (static_cast<int> (joint));
		}
		// Ends without a controller of their own keep their animated pose
		if (((flags & 1) || chain.rope) && joints > 1 && std::isfinite (chain.length)
		    && model.chains.size () < MOST_TIES) {
		    model.chains.push_back (std::move (chain));
		}
	    }
	}
    }
    return cur.ok;
}

/** Sorts the bones so each comes after the one it hangs on, and after those a rule ties it to. */
void orderBones (PuppetModel& model) {
    std::vector<int> state (model.bones.size (), 0);
    // The bone at the end of a chain is placed with the bone that starts it
    std::vector<std::set<int>> placed (model.bones.size ());
    for (int bone = 0; bone < static_cast<int> (model.bones.size ()); ++bone) {
	placed[bone].insert (bone);
    }
    for (const auto& chain : model.chains) {
	placed[chain.joints.front ()].insert (chain.joints.back ());
    }
    const auto visit = [&] (const int bone, const auto& self) -> void {
	if (state[bone]) {
	    return;
	}
	state[bone] = 1;
	if (model.bones[bone].parent >= 0) {
	    self (model.bones[bone].parent, self);
	}
	for (const auto& rule : model.rules) {
	    if (placed[bone].contains (rule.bone)) {
		self (rule.target, self);
	    }
	}
	model.order.push_back (bone);
    };
    model.order.clear ();
    for (int bone = 0; bone < static_cast<int> (model.bones.size ()); ++bone) {
	visit (bone, visit);
    }
}

bool parseSkeleton (const std::vector<char>& data, const Section& section, PuppetModel& model, SkeletonCounts& counts) {
    if (section.version < 1 || section.version > 4) {
	return false;
    }
    Cursor cur { data.data (), section.end, section.begin };
    const auto boneCount = cur.read<uint32_t> ();
    if (!cur.ok || boneCount == 0 || boneCount > 512) {
	return false;
    }
    std::vector<PuppetModel::Bone> bones;
    bones.reserve (boneCount);
    std::vector<glm::mat4> bindWorld (boneCount);
    for (uint32_t i = 0; i < boneCount; ++i) {
	cur.readCString ();
	cur.read<uint32_t> ();
	const auto parent = cur.read<int32_t> ();
	const auto matrixBytes = cur.read<uint32_t> ();
	if (!cur.ok || matrixBytes != 64 || parent < -1 || parent >= static_cast<int32_t> (i)) {
	    return false;
	}
	const glm::mat4 bindLocal = readFileMatrix (cur);
	const auto dynamics = readDynamics (cur.readCString ());
	model.simulated |= dynamics.rotate || dynamics.translate;
	if (!cur.ok) {
	    return false;
	}
	bindWorld[i] = parent >= 0 ? bindWorld[parent] * bindLocal : bindLocal;
	const auto inverse = glm::inverse (bindWorld[i]);
	if (!finiteMatrix (bindWorld[i]) || !finiteMatrix (inverse)) {
	    return false;
	}
	PuppetModel::Key bindTransform;
	glm::quat orientation;
	glm::vec3 skew;
	glm::vec4 perspective;
	if (!glm::decompose (bindLocal, bindTransform.scale, orientation, bindTransform.position, skew, perspective)) {
	    return false;
	}
	glm::extractEulerAngleZYX (
	    glm::mat4_cast (orientation), bindTransform.rotation.z, bindTransform.rotation.y, bindTransform.rotation.x
	);
	for (unsigned component = 0; component < 3; ++component) {
	    if (!std::isfinite (bindTransform.position[component]) || !std::isfinite (bindTransform.rotation[component])
		|| !std::isfinite (bindTransform.scale[component])) {
		return false;
	    }
	}
	bones.push_back (
	    { .parent = parent,
	      .bindLocal = bindLocal,
	      .bindWorldInverse = inverse,
	      .bindTransform = bindTransform,
	      .dynamics = dynamics }
	);
    }
    if (section.version >= 2) {
	counts.controllers = cur.read<uint16_t> ();
	if (section.version == 4) {
	    for (uint32_t i = 0; i < counts.controllers && cur.ok; ++i) {
		cur.readCString ();
		const int bone = cur.read<int32_t> ();
		const auto kind = cur.read<uint32_t> ();
		model.controllers.push_back ({ bone, kind, readFileMatrix (cur) });
	    }
	} else if (counts.controllers != 0) {
	    return false;
	}
	if (cur.read<uint8_t> ()) {
	    cur.skip (64 * (static_cast<size_t> (boneCount) + (section.version == 4 ? counts.controllers : 0)));
	}
	counts.blendRules = cur.read<uint32_t> ();
	if (!cur.contains (0) || counts.blendRules > (cur.size - cur.off) / 12) {
	    return false;
	}
	if (section.version != 4) {
	    cur.skip (12 * static_cast<size_t> (counts.blendRules));
	    cur.read<uint32_t> ();
	} else {
	    for (uint32_t i = 0; i < counts.blendRules && cur.ok; ++i) {
		const auto bone = cur.read<uint32_t> ();
		cur.read<uint32_t> ();
		const auto target = cur.read<uint32_t> ();
		const auto flags = cur.read<uint32_t> ();
		cur.skip (flags & 2 ? 8 : 0);
		if (bone >= boneCount || target >= boneCount) {
		    return false;
		}
		if (model.rules.size () >= MOST_TIES) {
		    continue;
		}
		model.rules.push_back ({ static_cast<int> (bone), static_cast<int> (target), (flags & 1) != 0 });
	    }
	    if (!parseChains (cur, model, boneCount)) {
		return false;
	    }
	}
	if (cur.read<uint8_t> ()) {
	    cur.skip (76 * static_cast<size_t> (boneCount));
	}
	if (cur.read<uint8_t> ()) {
	    cur.skip (4 * static_cast<size_t> (boneCount));
	}
	if (section.version >= 3 && cur.read<uint8_t> ()) {
	    for (uint32_t i = 0; i < boneCount && cur.ok; ++i) {
		model.priorities.push_back (cur.read<int32_t> ());
	    }
	}
    }
    if (!cur.ok || cur.off != cur.size) {
	return false;
    }
    model.bones = std::move (bones);
    model.simulated |= std::ranges::any_of (model.chains, [] (const auto& chain) { return chain.rope; });
    orderBones (model);
    return true;
}

/** `records` samples of a track; one short of the clip's last frame ends on its first again. */
bool readSamples (Cursor& cur, uint32_t records, size_t components, std::vector<float>* out = nullptr) {
    const auto bytes = cur.read<uint32_t> ();
    const uint64_t expected = static_cast<uint64_t> (records) * components * sizeof (float);
    if (!cur.ok || bytes != expected || !cur.contains (bytes)) {
	return false;
    }
    for (size_t i = 0; i < bytes / sizeof (float); ++i) {
	const float value = cur.read<float> ();
	if (!std::isfinite (value)) {
	    return false;
	}
	if (out) {
	    out->push_back (value);
	}
    }
    return cur.ok;
}

bool readTracks (
    Cursor& cur, uint32_t count, uint32_t frames, size_t components, std::vector<std::vector<float>>* out = nullptr
) {
    if (!cur.contains (0) || count > (cur.size - cur.off) / 8) {
	return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
	const auto flags = cur.read<uint32_t> ();
	auto* track = out ? &out->emplace_back () : nullptr;
	if (!readSamples (cur, frames, components, flags & 1 ? nullptr : track)) {
	    return false;
	}
    }
    return cur.ok;
}

bool parseAnimationTail (
    Cursor& cur, unsigned version, uint32_t frames, uint32_t flags, size_t boneCount, uint32_t meshCount,
    const SkeletonCounts& counts, PuppetModel::Clip& clip
) {
    if (version < 6) {
	const size_t bytes = version == 1 ? 4 : version == 3 ? 9 : version == 5 ? 34 : 0;
	if (bytes == 0 || !cur.contains (bytes)) {
	    return false;
	}
	for (size_t i = 0; i < bytes; ++i) {
	    if (cur.read<uint8_t> () != 0) {
		return false;
	    }
	}
	return cur.ok;
    }
    if (!readTracks (cur, counts.blendRules, frames, 1, &clip.rules)) {
	return false;
    }
    const auto textures = cur.read<uint32_t> ();
    if (!readTracks (cur, textures, frames, 1)) {
	return false;
    }
    if (cur.read<uint8_t> () && !readTracks (cur, boneCount, frames, 1, &clip.alphas)) {
	return false;
    }
    if (cur.read<uint8_t> ()) {
	for (uint32_t mesh = 0; mesh < meshCount && cur.ok; ++mesh) {
	    const auto morphFlags = cur.read<uint32_t> ();
	    if (morphFlags & 1) {
		if (!std::isfinite (cur.read<float> ())) {
		    return false;
		}
		const auto tracks = cur.read<uint16_t> ();
		for (uint32_t i = 0; i < tracks; ++i) {
		    const auto morph = cur.read<uint16_t> ();
		    std::vector<float> weights;
		    if (!readSamples (cur, frames, 1, &weights)) {
			return false;
		    }
		    clip.morphs.push_back ({ mesh, morph, std::move (weights) });
		}
	    }
	}
    }
    cur.skip (24);
    if (cur.read<uint8_t> () && !readTracks (cur, boneCount, frames, 1, &clip.priorities)) {
	return false;
    }
    if (flags & 1) {
	cur.skip (18);
    }
    const auto events = cur.read<uint32_t> ();
    if (!cur.contains (0) || events > (cur.size - cur.off) / 5) {
	return false;
    }
    for (uint32_t i = 0; i < events && cur.ok; ++i) {
	if (!std::isfinite (cur.read<float> ())) {
	    return false;
	}
	cur.readCString ();
    }
    return cur.ok;
}

bool parseAnimations (
    const std::vector<char>& data, const Section& section, PuppetModel& model, uint32_t meshCount,
    const SkeletonCounts& counts
) {
    if (section.version != 1 && section.version != 3 && section.version != 5 && section.version != 6
	&& section.version != 7) {
	return false;
    }
    Cursor cur { data.data (), section.end, section.begin };
    const auto animCount = cur.read<uint32_t> ();
    if (!cur.ok || animCount > (cur.size - cur.off) / 30) {
	return false;
    }
    std::vector<PuppetModel::Clip> clips;
    std::unordered_set<uint64_t> clipIds;
    for (uint32_t a = 0; a < animCount; ++a) {
	PuppetModel::Clip clip;
	clip.id = cur.read<uint64_t> ();
	if (!clipIds.insert (clip.id).second) {
	    return false;
	}
	clip.name = cur.readCString ();
	const auto mode = cur.readCString ();
	if (mode == "loop") {
	    clip.mode = PuppetModel::PlaybackMode::Loop;
	} else if (mode == "mirror") {
	    clip.mode = PuppetModel::PlaybackMode::Mirror;
	} else if (mode == "single") {
	    clip.mode = PuppetModel::PlaybackMode::Single;
	} else {
	    return false;
	}
	clip.fps = cur.read<float> ();
	clip.frameCount = cur.read<uint32_t> ();
	const auto flags = cur.read<uint32_t> ();
	const auto channelCount = cur.read<uint32_t> ();
	// Since version 7, a loop that runs into its start leaves out its last frame, which is its first
	const bool wraps = section.version >= 7 && (flags & 4) && clip.frameCount > 0;
	const uint32_t records = clip.frameCount + (wraps ? 0 : 1);
	if (!cur.ok || !std::isfinite (clip.fps) || clip.fps <= 0 || channelCount != model.bones.size ()) {
	    return false;
	}
	clip.channels.resize (channelCount);
	clip.channelFlags.reserve (channelCount);
	for (uint32_t c = 0; c < channelCount; ++c) {
	    clip.channelFlags.push_back (cur.read<uint32_t> ());
	    const auto byteSize = cur.read<uint32_t> ();
	    const uint64_t expected = static_cast<uint64_t> (records) * 36;
	    if (!cur.ok || byteSize != expected || !cur.contains (byteSize)) {
		return false;
	    }
	    auto& channel = clip.channels[c];
	    channel.reserve (byteSize / 36);
	    for (size_t r = 0; r < byteSize / 36; ++r) {
		PuppetModel::Key key;
		float* vectors[] = { &key.position.x, &key.rotation.x, &key.scale.x };
		for (auto* vector : vectors) {
		    for (unsigned i = 0; i < 3; ++i) {
			vector[i] = cur.read<float> ();
			if (!std::isfinite (vector[i])) {
			    return false;
			}
		    }
		}
		channel.push_back (key);
	    }
	    if (wraps) {
		channel.push_back (channel.front ());
	    }
	}
	if (section.version >= 6) {
	    for (unsigned i = 0; i < counts.controllers; ++i) {
		const auto flags = cur.read<uint32_t> ();
		const auto start = cur.off + 4;
		if (!readSamples (cur, records, 9)) {
		    return false;
		}
		auto& track = clip.targets.emplace_back ();
		if (flags & 1) {
		    continue;
		}
		Cursor samples { data.data (), cur.off, start };
		while (samples.off < samples.size) {
		    auto& key = track.emplace_back ();
		    for (auto* v : { &key.position, &key.rotation, &key.scale }) {
			for (int j = 0; j < 3; ++j) {
			    (*v)[j] = samples.read<float> ();
			}
		    }
		}
	    }
	}
	if (!parseAnimationTail (
		cur, section.version, records, flags, model.bones.size (), meshCount, counts, clip
	    )) {
	    return false;
	}
	if (wraps) {
	    const auto close = [] (std::vector<float>& track) {
		if (!track.empty ()) {
		    track.push_back (track.front ());
		}
	    };
	    for (auto* tracks : { &clip.rules, &clip.alphas, &clip.priorities }) {
		std::ranges::for_each (*tracks, close);
	    }
	    for (auto& track : clip.morphs) {
		close (track.weights);
	    }
	    for (auto& track : clip.targets) {
		if (!track.empty ()) {
		    track.push_back (track.front ());
		}
	    }
	}
	// A list of things only 3D models have been seen to have
	if (section.version >= 7 && cur.read<uint32_t> () != 0) {
	    return false;
	}
	clips.push_back (std::move (clip));
    }
    // Version 7 ends with what 3D models blend and switch between
    if (!cur.ok || (section.version < 7 && cur.off != cur.size)) {
	return false;
    }
    model.clips = std::move (clips);
    return true;
}

/** The morphs of every mesh. `flags` say which fields each mesh's have. */
bool parseMorphs (const std::vector<char>& data, const Section& section, PuppetModel& model, const std::vector<uint32_t>& flags) {
    Cursor cur { data.data (), section.end, section.begin };
    for (size_t mesh = 0; mesh < flags.size () && cur.ok; ++mesh) {
	auto& set = model.morphSets[mesh];
	const auto count = cur.read<uint16_t> ();
	if (count == 0) {
	    continue;
	}
	const auto scale = cur.read<float> ();
	const auto rows = cur.read<uint32_t> ();
	if (!cur.ok || !std::isfinite (scale) || rows > set.rows.size ()
	    || std::ranges::any_of (set.rows, [rows] (const uint32_t row) { return row > rows; })) {
	    return false;
	}
	for (uint32_t i = 0; i < count && cur.ok; ++i) {
	    auto& morph = set.morphs.emplace_back ();
	    cur.read<uint64_t> ();
	    cur.readCString ();
	    if (cur.read<uint32_t> () != rows * 6 || !cur.contains (rows * 6)) {
		return false;
	    }
	    for (uint32_t row = 0; row < rows; ++row) {
		glm::vec3 offset;
		for (int axis = 0; axis < 3; ++axis) {
		    offset[axis] = std::max (cur.read<int16_t> () / 32767.0f, -1.0f) * scale;
		}
		morph.offsets.push_back (offset);
	    }
	    // Normals and tangents, which keep pointing as they did
	    for (const uint32_t bit : { 0x400u, 0x800u }) {
		if (flags[mesh] & bit) {
		    cur.blob ();
		}
	    }
	    if (flags[mesh] & 0x1000) {
		if (cur.read<uint32_t> () != rows * 2 || !cur.contains (rows * 2)) {
		    return false;
		}
		for (uint32_t row = 0; row < rows; ++row) {
		    morph.alphas.push_back (std::max (cur.read<int16_t> () / 32767.0f, -1.0f));
		}
	    }
	    if (flags[mesh] & 0x2000) {
		morph.bone = cur.read<uint32_t> ();
		morph.mode = cur.read<uint32_t> ();
		morph.start = cur.read<float> ();
		morph.end = cur.read<float> ();
		if (morph.bone >= model.bones.size () || !std::isfinite (morph.start) || !std::isfinite (morph.end)) {
		    return false;
		}
	    }
	}
    }
    return cur.ok && cur.off == cur.size;
}

bool parseAttachments (const std::vector<char>& data, const Section& section, PuppetModel& model) {
    Cursor cur { data.data (), section.end, section.begin };
    const auto count = cur.read<uint16_t> ();
    for (uint32_t i = 0; i < count && cur.ok; ++i) {
	const int bone = cur.read<uint16_t> ();
	auto name = cur.readCString ();
	const auto matrix = readFileMatrix (cur);
	if (bone >= static_cast<int> (model.bones.size ())) {
	    return false;
	}
	model.attachments.push_back ({ bone, std::move (name), matrix });
    }
    return cur.ok;
}

std::vector<uint32_t> readList (Cursor& cur) {
    std::vector<uint32_t> list;
    const auto count = cur.read<uint32_t> ();
    if (!cur.contains (4 * static_cast<size_t> (count))) {
	cur.ok = false;
	return list;
    }
    for (uint32_t i = 0; i < count; ++i) {
	list.push_back (cur.read<uint32_t> ());
    }
    return list;
}

/** Wrap into [0, period) handling negative phases (rate can be user-driven negative) */
double wrapPhase (double phase, double period) {
    double cycle = std::fmod (phase, period);
    if (cycle < 0.0) {
	cycle += period;
    }
    return cycle;
}

float clipFrame (const PuppetModel::Clip& clip, double phase) {
    const auto frames = static_cast<double> (clip.frameCount);
    if (frames == 0) {
	return 0;
    }
    switch (clip.mode) {
	case PuppetModel::PlaybackMode::Single:
	    return static_cast<float> (std::clamp (phase, 0.0, frames));
	case PuppetModel::PlaybackMode::Mirror:
	    {
		const double cycle = wrapPhase (phase, frames * 2.0);
		return static_cast<float> (cycle <= frames ? cycle : frames * 2.0 - cycle);
	    }
	case PuppetModel::PlaybackMode::Loop:
	default:
	    return static_cast<float> (wrapPhase (phase, frames));
    }
}

PuppetModel::Key sampleChannel (const std::vector<PuppetModel::Key>& channel, float frame) {
    if (channel.empty ()) {
	return {};
    }
    const auto i0 = static_cast<size_t> (frame);
    const size_t i1 = std::min (i0 + 1, channel.size () - 1);
    const float t = frame - static_cast<float> (i0);
    const auto& a = channel[std::min (i0, channel.size () - 1)];
    const auto& b = channel[i1];
    return PuppetModel::Key { .position = glm::mix (a.position, b.position, t),
			      .rotation = glm::mix (a.rotation, b.rotation, t),
			      .scale = glm::mix (a.scale, b.scale, t) };
}

} // namespace

const PuppetModel::Clip* PuppetModel::findClip (uint64_t id) const {
    for (const auto& clip : clips) {
	if (clip.id == id) {
	    return &clip;
	}
    }
    return nullptr;
}

float PuppetModel::ActiveLayer::sampleFrame (double time) const {
    if (frame >= 0) {
	return std::min (frame, static_cast<float> (clip->frameCount));
    }
    const double start = rate < 0 && clip->mode == PlaybackMode::Single ? clip->frameCount : 0;
    return clipFrame (*clip, start + position.value_or (time * rate) * clip->fps);
}

float PuppetModel::ActiveLayer::weight (double time) const {
    if (!clip || !std::isfinite (blend) || !std::isfinite (position.value_or (time * rate) * clip->fps)) {
	return 0;
    }
    // As wallpaper64.exe FUN_140268950: linear, over at most half the clip
    const float strength = std::clamp (blend, 0.0f, 1.0f);
    const float duration = clip->frameCount / clip->fps;
    const float span = std::min (blendTime, duration / 2);
    if (!(span > 1e-6f) || frame >= 0) {
	return strength;
    }
    const float elapsed = sampleFrame (time) / clip->fps;
    float fade = 1;
    // A clip that repeats fades in the first time only, but out at every end
    if (blendIn && (clip->mode == PlaybackMode::Single || std::abs (position.value_or (time * rate)) < span)) {
	fade = std::min (fade, elapsed / span);
    }
    if (blendOut) {
	fade *= std::min (1.0f, (duration - elapsed) / span);
    }
    return strength * std::clamp (fade, 0.0f, 1.0f);
}

namespace {
/**
 * One frame of a bone that swings, slides or springs back: wallpaper64.exe FUN_1401fa060, in the
 * puppet's plane. The tip of the bone stays behind while the bone moves, which turns and pushes it.
 * Returns how far the bone ends up from `world`, in the bone's own space.
 */
glm::mat4
swing (const PuppetModel::Dynamics& d, PuppetModel::Motion& m, const glm::mat4& world, float scale, float dt) {
    // A bone scaled to nothing has no room to swing, and starts over once it is back
    if (std::abs (glm::determinant (glm::mat2 (world))) < 1e-8f) {
	m = {};
	return glm::mat4 (1);
    }
    const glm::vec2 anchor (world[3]);
    const glm::mat2 toBone = glm::inverse (glm::mat2 (world));
    const glm::vec2 behind = toBone * (glm::vec2 (m.world * glm::vec4 (d.tip, 0, 1)) - anchor);
    const glm::vec2 pose = { std::cos (m.angle) * d.tip.x - std::sin (m.angle) * d.tip.y,
			     std::sin (m.angle) * d.tip.x + std::cos (m.angle) * d.tip.y };
    glm::vec2 reach = pose + toBone * m.offset;
    if (d.gravity) {
	const glm::vec2 fall = toBone * d.gravityDirection * d.gravityStrength * scale;
	const glm::vec2 along = pose / std::max (glm::length (pose), 1e-6f);
	reach -= fall - along * glm::dot (along, fall);
	if (d.translate) {
	    m.velocity += d.gravityDirection * d.gravityStrength * dt * 1000.0f;
	}
    }
    // Time can stand still, which leaves the bone where it swung to
    if (d.rotate && dt > 0) {
	const float lag = std::atan2 (reach.x * behind.y - reach.y * behind.x, glm::dot (reach, behind));
	const float distance = std::min (glm::length (reach - behind), 900 * dt);
	m.spin += lag * std::min (1.0f, distance * glm::radians (d.rotationInertia));
	if (d.spring) {
	    m.spin -= m.angle * std::min (1.0f, glm::radians (d.rotationStiffness) * dt);
	}
	if (d.limitSpin) {
	    m.spin = std::clamp (m.spin, -glm::radians (d.maximumSpin), glm::radians (d.maximumSpin));
	}
	m.angle = std::remainder (m.angle + m.spin * std::min (1.0f, 60 * dt), glm::two_pi<float> ());
	if (d.lockAngle) {
	    m.angle = 0;
	}
	if (d.limitAngle) {
	    const float limited = std::clamp (m.angle, d.minimumAngle, d.maximumAngle);
	    m.spin += limited - m.angle;
	    m.angle = limited;
	}
	m.spin *= 1 - std::min (1.0f, d.rotationFriction * dt);
    }
    if (d.translate && dt > 0) {
	m.offset -= (m.offset + anchor - glm::vec2 (m.world[3])) * d.translationInertia;
	if (d.spring) {
	    m.velocity -= m.offset * d.translationStiffness * dt;
	}
	m.offset += m.velocity * dt;
	for (int axis = 0; axis < 2; ++axis) {
	    const glm::vec2 line (world[axis]);
	    if (axis == 0 ? d.lockX : d.lockY) {
		m.offset -= line * glm::dot (m.offset, line) / glm::dot (line, line);
	    }
	}
	const float limit = d.maximumDistance * scale;
	if (limit > 0 && glm::length (m.offset) > limit) {
	    m.offset = glm::normalize (m.offset) * limit;
	}
	m.velocity *= 1 - std::min (1.0f, d.translationFriction * dt);
    }
    const auto moved = glm::translate (glm::mat4 (1), glm::vec3 (toBone * m.offset, 0));
    return glm::rotate (moved, m.angle, { 0, 0, 1 });
}

glm::mat4 keyMatrix (const PuppetModel::Key& key) {
    auto matrix = glm::translate (glm::mat4 (1.0f), key.position);
    matrix = glm::rotate (matrix, key.rotation.z, glm::vec3 (0, 0, 1));
    matrix = glm::rotate (matrix, key.rotation.y, glm::vec3 (0, 1, 0));
    matrix = glm::rotate (matrix, key.rotation.x, glm::vec3 (1, 0, 0));
    return glm::scale (matrix, key.scale);
}

/** Where the playing animations put a controller. */
glm::mat4 controllerMatrix (
    const PuppetModel& model, size_t index, const std::vector<PuppetModel::ActiveLayer>& layers, double time
) {
    PuppetModel::Key pose;
    bool animated = false;
    for (const auto& layer : layers) {
	const float weight = layer.weight (time);
	if (!weight || index >= layer.clip->targets.size () || layer.clip->targets[index].empty ()) {
	    continue;
	}
	const auto& track = layer.clip->targets[index];
	const auto key = sampleChannel (track, layer.sampleFrame (time));
	const auto& start = track.front ();
	if (!animated) {
	    pose = start;
	    animated = true;
	}
	if (layer.additive) {
	    pose.position += (key.position - start.position) * weight;
	    pose.rotation += (key.rotation - start.rotation) * weight;
	} else {
	    pose.position = glm::mix (pose.position, key.position, weight);
	    pose.rotation = glm::mix (pose.rotation, key.rotation, weight);
	}
    }
    return animated ? keyMatrix (pose) : model.controllers[index].matrix;
}

/** Turns `direction` until it is within the joint's limits from the way the bone before it points. */
glm::vec2 limitJoint (const PuppetModel::Dynamics& joint, const glm::vec2 before, const glm::vec2 direction) {
    const float angle
	= std::atan2 (before.x * direction.y - before.y * direction.x, glm::dot (before, direction));
    const float low = std::min (joint.minimumJoint, joint.maximumJoint);
    const float high = std::max (joint.minimumJoint, joint.maximumJoint);
    if (angle >= low && angle <= high) {
	return direction;
    }
    // To the nearer limit
    const float turn
	= std::abs (std::remainder (low - angle, glm::two_pi<float> ())) < std::abs (std::remainder (high - angle, glm::two_pi<float> ()))
	? low - angle
	: high - angle;
    return { std::cos (turn) * direction.x - std::sin (turn) * direction.y,
	     std::sin (turn) * direction.x + std::cos (turn) * direction.y };
}

/** Part of the way from one placing to another, as wallpaper64.exe FUN_14026b560 ties a bone. */
glm::mat4 between (const glm::mat4& from, const glm::mat4& to, const float share, const bool placeOnly) {
    if (share <= 0) {
	return from;
    }
    glm::mat4 result = from;
    if (!placeOnly) {
	const auto size = [] (const glm::mat4& m) { return glm::vec2 (glm::length (glm::vec2 (m[0])), glm::length (glm::vec2 (m[1]))); };
	const auto turned = [] (const glm::mat4& m) { return std::atan2 (m[0].y, m[0].x); };
	const auto scale = glm::mix (size (from), size (to), share);
	const float angle = turned (from) + std::remainder (turned (to) - turned (from), glm::two_pi<float> ()) * share;
	const float mirrored = glm::determinant (glm::mat2 (from)) < 0 ? -1.0f : 1.0f;
	result = glm::rotate (glm::mat4 (1), angle, { 0, 0, 1 });
	result = glm::scale (result, { scale.x, scale.y * mirrored, 1 });
    }
    result[3] = glm::mix (from[3], to[3], share);
    return result;
}

/** How much the playing animations tie each rule's bone. */
std::vector<float> ruleWeights (
    const PuppetModel& model, const std::vector<PuppetModel::ActiveLayer>& layers, const double time
) {
    std::vector<float> weights (model.rules.size (), 0.0f);
    for (const auto& layer : layers) {
	const float weight = layer.weight (time);
	for (size_t i = 0; weight != 0 && i < std::min (weights.size (), layer.clip->rules.size ()); ++i) {
	    const auto& track = layer.clip->rules[i];
	    if (track.empty ()) {
		continue;
	    }
	    const float frame = layer.sampleFrame (time);
	    const auto at = std::min (static_cast<size_t> (frame), track.size () - 1);
	    const float next = track[std::min (at + 1, track.size () - 1)];
	    const float value = track[at] + (next - track[at]) * (frame - static_cast<float> (at));
	    weights[i] = layer.additive ? weights[i] + value * weight : glm::mix (weights[i], value, weight);
	}
    }
    for (auto& weight : weights) {
	weight = std::clamp (weight, 0.0f, 1.0f);
    }
    return weights;
}

/**
 * Bends a chain so its end reaches `target`: FABRIK, ten rounds, as wallpaper64.exe FUN_14026d9b0.
 * `pole` picks the side its joints bend to.
 */
void reach (
    const PuppetModel::Chain& chain, const std::vector<PuppetModel::Bone>& bones, const glm::mat4& target,
    const glm::vec2* pole, std::vector<glm::mat4>& world
) {
    const auto& end = bones[chain.joints.back ()].dynamics;
    const size_t count = chain.joints.size ();
    std::vector<glm::vec2> places (count);
    std::vector<float> lengths (count);
    for (size_t i = 0; i < count; ++i) {
	places[i] = world[chain.joints[i]][3];
	lengths[i] = i ? glm::distance (places[i], places[i - 1]) : 0;
    }
    const auto before = places;
    const glm::vec2 root = places[0];
    glm::vec2 goal (target[3]);
    float distance = glm::distance (goal, root);
    if (distance < 1e-5f) {
	return;
    }
    const glm::vec2 direction = (goal - root) / distance;
    if (distance < chain.minimum) {
	goal = root + direction * chain.minimum;
	distance = chain.minimum;
    }
    const auto towards = [] (glm::vec2 from, glm::vec2 to) {
	const float length = glm::distance (from, to);
	return length > 1e-6f ? (to - from) / length : glm::vec2 (0, 1);
    };
    const bool limited = std::any_of (chain.joints.begin () + 1, chain.joints.end () - 1, [&] (const int joint) {
	return bones[joint].dynamics.limitJoint;
    });
    // Puts the joints at their distances again, from the first one on
    const auto straighten = [&] {
	places[0] = root;
	for (size_t i = 1; i < count; ++i) {
	    auto next = towards (places[i - 1], places[i]);
	    if (i > 1 && bones[chain.joints[i - 1]].dynamics.limitJoint) {
		next = limitJoint (bones[chain.joints[i - 1]].dynamics, towards (places[i - 2], places[i - 1]), next);
	    }
	    places[i] = places[i - 1] + next * lengths[i];
	}
    };
    const float length = std::accumulate (lengths.begin (), lengths.end (), 0.0f);
    if (distance >= length) {
	// Out of reach: straight at it, and longer if it may stretch
	const float stretch = chain.stretch && !limited ? distance / std::max (length, 1e-3f) : 1;
	for (size_t i = 1; i < count; ++i) {
	    places[i] = places[i - 1] + direction * lengths[i] * stretch;
	}
	if (limited) {
	    straighten ();
	}
    } else {
	// The pole's side of the line from the root to the target
	glm::vec2 side = pole ? *pole - goal - direction * glm::dot (*pole - goal, direction) : glm::vec2 (0);
	side = glm::length (side) > 0.1f ? glm::normalize (side) : glm::vec2 (0);
	for (int round = 0; round < 10; ++round) {
	    places[count - 1] = goal;
	    for (size_t i = count - 1; i > 0; --i) {
		glm::vec2 bend = places[i - 1] - places[i];
		bend -= 2.0f * side * std::min (0.0f, glm::dot (bend, side));
		// A straight chain has no side yet, so it would never bend
		if (i > 1 && glm::dot (bend, side) < 0.01f * lengths[i]) {
		    bend += side * 0.1f * lengths[i];
		}
		places[i - 1] = places[i] + towards (glm::vec2 (0), bend) * lengths[i];
	    }
	    straighten ();
	}
    }
    for (size_t i = 0; i + 1 < count; ++i) {
	auto& matrix = world[chain.joints[i]];
	matrix = aimBone (matrix, before[i + 1] - before[i], places[i + 1] - places[i], places[i]);
    }
    auto& last = world[chain.joints[count - 1]];
    const auto& facing = end.freeEnd ? world[chain.joints[count - 2]] : target;
    last = aimBone (last, glm::vec2 (last[0]), glm::vec2 (facing[0]), places[count - 1]);
    // A target out of reach pulls the end round to point at it
    const glm::vec2 missing = glm::vec2 (target[3]) - places[count - 1];
    if (!end.freeEnd && end.overstretch > 0 && glm::length (missing) > 1) {
	const float share = std::min (1.0f, (glm::length (missing) - 1) / end.overstretch);
	const glm::vec2 pointing (last[0]);
	const float angle = std::atan2 (
	    pointing.x * missing.y - pointing.y * missing.x, glm::dot (pointing, missing)
	);
	const glm::vec2 turned = { std::cos (angle * share) * pointing.x - std::sin (angle * share) * pointing.y,
				   std::sin (angle * share) * pointing.x + std::cos (angle * share) * pointing.y };
	last = aimBone (last, pointing, turned, places[count - 1]);
    }
}
} // namespace

PuppetModel::Key PuppetModel::boneAt (const Clip& clip, const int bone, const float frame) {
    if (bone < 0 || static_cast<size_t> (bone) >= clip.channels.size () || clip.channels[bone].empty ()) {
	return {};
    }
    return sampleChannel (clip.channels[bone], frame);
}

void PuppetModel::evaluateSkinning (
    const std::vector<ActiveLayer>& layers, double time, std::vector<glm::mat4>& out, Simulation* state,
    const glm::mat4& object, const Weather& weather
) const {
    const size_t boneCount = bones.size ();
    out.resize (boneCount);

    std::vector<Key> reference (boneCount);
    std::vector<float> referenceWeight (boneCount, 0.0f);
    std::vector<bool> touched (boneCount, false);
    const auto enabled = [] (const Clip& clip, size_t bone) {
	return bone < clip.channels.size () && !clip.channels[bone].empty ()
	    && (bone >= clip.channelFlags.size () || !(clip.channelFlags[bone] & 1));
    };
    const auto mixKey = [] (const Key& a, const Key& b, float weight) {
	if (weight == 0) {
	    return a;
	}
	if (weight == 1) {
	    return b;
	}
	return Key { .position = glm::mix (a.position, b.position, weight),
		     .rotation = glm::mix (a.rotation, b.rotation, weight),
		     .scale = glm::mix (a.scale, b.scale, weight) };
    };
    for (const auto& layer : layers) {
	const float weight = layer.weight (time);
	if (weight == 0) {
	    continue;
	}
	for (size_t b = 0; b < boneCount; ++b) {
	    if (!enabled (*layer.clip, b)) {
		continue;
	    }
	    if (!touched[b]) {
		reference[b] = layer.clip->channels[b].front ();
		touched[b] = true;
	    }
	    if (layer.additive) {
		referenceWeight[b] = std::max (referenceWeight[b], weight);
	    }
	}
    }
    std::vector<Key> accumulated (boneCount);
    for (size_t b = 0; b < boneCount; ++b) {
	accumulated[b] = mixKey (bones[b].bindTransform, reference[b], referenceWeight[b]);
    }
    for (const auto& layer : layers) {
	const float weight = layer.weight (time);
	if (weight == 0) {
	    continue;
	}
	const float frame = layer.sampleFrame (time);
	for (size_t b = 0; b < boneCount; ++b) {
	    if (!enabled (*layer.clip, b)) {
		continue;
	    }
	    const auto& channel = layer.clip->channels[b];
	    Key key = sampleChannel (channel, frame);
	    if (static_cast<int> (b) == layer.rootBone) {
		if (layer.rootPosition) {
		    key.position = channel.front ().position;
		}
		if (layer.rootRotation) {
		    key.rotation.y = channel.front ().rotation.y;
		}
	    }
	    if (layer.additive) {
		const auto& rest = channel.front ();
		accumulated[b].position += (key.position - rest.position) * weight;
		accumulated[b].rotation += (key.rotation - rest.rotation) * weight;
		accumulated[b].scale += (key.scale - rest.scale) * weight;
	    } else {
		accumulated[b] = mixKey (accumulated[b], key, weight);
	    }
	}
    }

    // The first frame, a jump back and a held frame start from rest
    const bool held
	= std::any_of (layers.begin (), layers.end (), [] (const auto& l) { return l.frame >= 0 && !l.plays; });
    const double passed = state ? time - state->lastTime : 0;
    const bool moving = state && !held && state->lastTime >= 0 && passed >= 0 && state->motion.size () == boneCount;
    const auto dt = static_cast<float> (std::min (passed, 0.1));
    if (state) {
	state->lastTime = time;
	if (!moving) {
	    state->motion.assign (boneCount, {});
	    state->spatial.assign (solid ? boneCount : 0, {});
	}
    }
    const float scale = (glm::length (glm::vec2 (object[0])) + glm::length (glm::vec2 (object[1]))) / 2;

    std::vector<glm::mat4> locals (boneCount);
    std::vector<glm::mat4> world (boneCount);
    for (size_t b = 0; b < boneCount; b++) {
	const auto& base = bones[b].bindTransform;
	const auto& value = accumulated[b];
	locals[b] = bones[b].bindLocal;
	if (touched[b]
	    && (value.position != base.position || value.rotation != base.rotation || value.scale != base.scale)) {
	    locals[b] = keyMatrix (value);
	}
    }
    const auto ties = ruleWeights (*this, layers, time);
    /** Where the rules of `bone` put something at `matrix`. */
    const auto tied = [&] (const int bone, glm::mat4 matrix) {
	for (size_t i = 0; i < rules.size (); ++i) {
	    if (rules[i].bone == bone) {
		matrix = between (matrix, world[rules[i].target], ties[i], rules[i].placeOnly);
	    }
	}
	return matrix;
    };
    const auto place
	= [&] (size_t b) { world[b] = bones[b].parent >= 0 ? world[bones[b].parent] * locals[b] : locals[b]; };
    for (size_t step = 0; step < boneCount; step++) {
	const size_t b = order.size () == boneCount ? order[step] : step;
	const bool solved = std::ranges::any_of (chains, [b] (const auto& c) {
	    return std::ranges::find (c.joints.begin () + 1, c.joints.end (), static_cast<int> (b)) != c.joints.end ();
	});
	if (!solved) {
	    place (b);
	}
	const auto& dynamics = bones[b].dynamics;
	if (state && solid && (dynamics.rotate || dynamics.translate)) {
	    auto& motion = state->spatial[b];
	    if (moving) {
		world[b] = world[b] * swingInSpace (dynamics, motion, object * world[b], scale, dt);
	    }
	    motion.world = object * world[b];
	} else if (state && (dynamics.rotate || dynamics.translate)) {
	    auto& motion = state->motion[b];
	    if (moving) {
		world[b] = world[b] * swing (dynamics, motion, object * world[b], scale, dt);
	    }
	    motion.world = object * world[b];
	}
	if (!solved) {
	    world[b] = tied (static_cast<int> (b), world[b]);
	}
	// Several can start here, such as two arms at one chest
	for (const auto& chain : chains) {
	    for (size_t i = 1; chain.joints[0] == static_cast<int> (b) && i < chain.joints.size (); ++i) {
		place (chain.joints[i]);
	    }
	}
	bool turned = false;
	for (const auto& chain : chains) {
	    if (chain.joints[0] != static_cast<int> (b)) {
		continue;
	    }
	    const int end = chain.joints.back ();
	    std::optional<glm::mat4> target;
	    std::optional<glm::vec2> pole;
	    for (size_t c = 0; c < controllers.size (); ++c) {
		if (controllers[c].bone != end) {
		    continue;
		}
		const auto matrix = controllerMatrix (*this, c, layers, time);
		if (controllers[c].kind == 0) {
		    target = matrix;
		} else if (controllers[c].kind == 1) {
		    pole = glm::vec2 (matrix[3]);
		}
	    }
	    if (target) {
		target = tied (end, *target);
	    }
	    if (chain.rope) {
		// A rope lies still where nothing remembers how it moved
		if (state && moving) {
		    const auto shared = world[b];
		    swingRope (
			chain, bones[end].dynamics, target ? &*target : nullptr, weather, object, dt, *state, world
		    );
		    if (turned) {
			world[b] = shared;
		    }
		    turned = true;
		} else if (state) {
		    state->rope.clear ();
		}
	    } else if (target) {
		// The bone they share turns with the first
		const auto shared = world[b];
		reach (chain, bones, *target, pole ? &*pole : nullptr, world);
		if (turned) {
		    world[b] = shared;
		}
		turned = true;
	    }
	}
    }
    for (size_t b = 0; b < boneCount; ++b) {
	out[b] = world[b] * bones[b].bindWorldInverse;
    }
}

std::optional<PuppetModel> PuppetModel::parse (const std::vector<char>& data, std::string& error, bool model3D) {
    error.clear ();
    const auto fail = [&error] (const char* message) -> std::optional<PuppetModel> {
	error = message;
	return std::nullopt;
    };
    Cursor cur { data.data (), data.size () };
    const auto magic = cur.readCString ();
    const auto version = tagVersion (magic);
    if (!cur.ok || magic.substr (0, 4) != "MDLV" || version < (model3D ? 4 : 13) || version > 26) {
	return fail ("unsupported MDLV container");
    }
    const auto headerFormat = cur.read<uint32_t> ();
    const auto skinCount = cur.read<uint32_t> ();
    const auto meshCount = cur.read<uint32_t> ();
    if (!cur.ok || skinCount == 0 || skinCount > 256 || meshCount == 0 || meshCount > 4096) {
	return fail ("invalid mesh counts");
    }
    PuppetModel model;
    model.solid = model3D;
    bool selected = false;
    uint32_t firstPuppetMesh = 0;
    std::vector<uint32_t> meshFlags;
    struct Attribute {
	uint32_t bit;
	size_t bytes;
    };
    constexpr Attribute attributes[]
	= { { 1, 12 },         { 0x10000, 16 }, { 0x2000000, 12 }, { 2, 12 },       { 4, 16 },       { 0x800000, 16 },
	    { 0x1000000, 16 }, { 8, 8 },        { 0x10, 12 },      { 0x20, 16 },    { 0x40, 8 },     { 0x80, 12 },
	    { 0x100, 16 },     { 0x200, 8 },    { 0x400, 12 },     { 0x800, 16 },   { 0x1000, 8 },   { 0x2000, 12 },
	    { 0x4000, 16 },    { 0x20000, 8 },  { 0x40000, 12 },   { 0x80000, 16 }, { 0x100000, 8 }, { 0x200000, 12 },
	    { 0x400000, 16 },  { 0x8000, 16 },  { 0x8000000, 4 } };
    for (uint32_t mesh = 0; mesh < meshCount; ++mesh) {
	auto material = cur.readCString ();
	for (uint32_t skin = 1; skin < skinCount && cur.ok; ++skin) {
	    cur.readCString ();
	}
	const auto flags = cur.read<uint32_t> ();
	meshFlags.push_back (flags);
	if (flags & 2) {
	    cur.read<uint32_t> ();
	}
	if (version >= 17) {
	    cur.skip (24);
	}
	const auto format = version >= 15 ? cur.read<uint32_t> () : headerFormat;
	size_t stride = 0, idxOff = 0, weightOff = 0, uvOff = 0;
	uint32_t knownBits = 0;
	for (const auto& attribute : attributes) {
	    knownBits |= attribute.bit;
	    if (!(format & attribute.bit)) {
		continue;
	    }
	    if (attribute.bit == 0x800000) {
		idxOff = stride;
	    }
	    if (attribute.bit == 0x1000000) {
		weightOff = stride;
	    }
	    if (attribute.bit == 8 || attribute.bit == 0x10 || attribute.bit == 0x20) {
		uvOff = stride;
	    }
	    stride += attribute.bytes;
	}
	const auto uvBits = format & 0x38;
	if (uvBits && (uvBits & (uvBits - 1))) {
	    return fail ("ambiguous primary UV layout");
	}
	if (!cur.ok || stride == 0 || (format & ~knownBits) || ((format & 1) != 0) == ((format & 0x10000) != 0)) {
	    return fail ("unsupported vertex layout");
	}
	const auto vertexBytes = cur.read<uint32_t> ();
	const auto vertexOffset = cur.off;
	cur.skip (vertexBytes);
	const auto indexBytes = cur.read<uint32_t> ();
	const auto indexOffset = cur.off;
	cur.skip (indexBytes);
	if (!cur.ok || vertexBytes == 0 || vertexBytes % stride || indexBytes == 0 || indexBytes % 6) {
	    return fail ("invalid mesh framing");
	}
	auto& morphRows = model.morphSets.emplace_back ().rows;
	if (format & 0x10000) {
	    for (size_t i = 0; i < vertexBytes / stride; ++i) {
		float row = 0;
		std::memcpy (&row, data.data () + vertexOffset + i * stride + 12, 4);
		morphRows.push_back (std::isfinite (row) && row > 0 ? static_cast<uint32_t> (row) : 0);
	    }
	}
	const size_t morphed = format & 0x10000 ? 4 : 0;
	if (model3D) {
	    if (!uvBits || (idxOff != 0) != (weightOff != 0)) {
		return fail ("unsupported model attributes");
	    }
	    auto& part = model.meshes.emplace_back ();
	    part.material = std::move (material);
	    part.vertices.resize (vertexBytes / stride);
	    part.indices.resize (indexBytes / 2);
	    std::memcpy (part.indices.data (), data.data () + indexOffset, indexBytes);
	    for (size_t i = 0; i < part.vertices.size (); ++i) {
		const char* v = data.data () + vertexOffset + i * stride;
		auto& vertex = part.vertices[i];
		std::memcpy (&vertex.position, v, 12);
		std::memcpy (&vertex.uv, v + uvOff, 8);
		const size_t normalOffset = (format & 0x2000000 ? 24 : 12) + morphed;
		vertex.normal = glm::vec3 (0);
		vertex.tangent = glm::vec4 (0, 0, 0, 1);
		if (format & 2) {
		    std::memcpy (&vertex.normal, v + normalOffset, 12);
		}
		if (format & 0x8000000) {
		    std::memcpy (&vertex.color, v + stride - 4, 4);
		}
		if (format & 4) {
		    std::memcpy (&vertex.tangent, v + normalOffset + ((format & 2) ? 12 : 0), 16);
		}
		if (idxOff) {
		    std::memcpy (&part.joints.emplace_back (), v + idxOff, 16);
		    std::memcpy (&part.weights.emplace_back (), v + weightOff, 16);
		    for (int j = 0; j < 4; ++j) {
			if (!std::isfinite (part.weights.back ()[j]) || part.weights.back ()[j] < 0) {
			    return fail ("invalid model weight");
			}
		    }
		}
	    }
	    for (auto index : part.indices) {
		if (index >= part.vertices.size ()) {
		    return fail ("mesh index out of range");
		}
	    }
	    buildBasis (part, format);
	} else if (!selected && (format & 0x1800000) == 0x1800000 && (format & 0x38)) {
	    const auto count = vertexBytes / stride;
	    model.positions.reserve (count);
	    model.uvs.reserve (count);
	    model.blendIndices.reserve (count);
	    model.blendWeights.reserve (count);
	    for (size_t i = 0; i < count; ++i) {
		const char* v = data.data () + vertexOffset + i * stride;
		float position[3], weights[4], uv[2];
		uint32_t indices[4];
		std::memcpy (position, v, sizeof (position));
		std::memcpy (indices, v + idxOff, sizeof (indices));
		std::memcpy (weights, v + weightOff, sizeof (weights));
		std::memcpy (uv, v + uvOff, sizeof (uv));
		for (float f : position) {
		    if (!std::isfinite (f)) {
			return fail ("non-finite vertex position");
		    }
		}
		for (float f : weights) {
		    if (!std::isfinite (f) || f < 0) {
			return fail ("invalid vertex weight");
		    }
		}
		for (float f : uv) {
		    if (!std::isfinite (f)) {
			return fail ("non-finite vertex UV");
		    }
		}
		model.positions.emplace_back (position[0], position[1], position[2]);
		model.blendIndices.emplace_back (indices[0], indices[1], indices[2], indices[3]);
		model.blendWeights.emplace_back (weights[0], weights[1], weights[2], weights[3]);
		model.uvs.emplace_back (uv[0], uv[1]);
	    }
	    model.indices.resize (indexBytes / 2);
	    std::memcpy (model.indices.data (), data.data () + indexOffset, indexBytes);
	    for (auto index : model.indices) {
		if (index >= count) {
		    return fail ("mesh index out of range");
		}
	    }
	    selected = true;
	    firstPuppetMesh = mesh;
	}
	if (version >= 21) {
	    if (cur.read<uint8_t> ()) {
		cur.read<uint32_t> ();
		cur.blob ();
	    }
	    if (cur.read<uint8_t> ()) {
		const auto bytes = cur.read<uint32_t> ();
		if (bytes % 16 || !cur.contains (bytes)) {
		    return fail ("invalid mesh parts");
		}
		for (uint32_t i = 0; i < bytes / 16; ++i) {
		    PuppetModel::Part part {};
		    part.bone = cur.read<uint32_t> ();
		    cur.read<uint32_t> ();
		    part.first = cur.read<uint32_t> ();
		    part.count = cur.read<uint32_t> ();
		    if (static_cast<uint64_t> (part.first) + part.count > indexBytes / 2) {
			return fail ("invalid mesh part");
		    }
		    if (selected && firstPuppetMesh == mesh) {
			model.parts.push_back (part);
		    }
		}
	    }
	}
	const auto masks = version >= 23 ? cur.read<uint32_t> () : 0;
	for (uint32_t i = 0; i < masks && cur.ok; ++i) {
	    PuppetModel::Mask mask;
	    cur.read<uint64_t> ();
	    mask.texture = cur.readCString ();
	    const auto maskFlags = cur.read<uint32_t> ();
	    mask.additive = maskFlags & 1;
	    mask.hide = maskFlags & 4;
	    mask.invert = maskFlags & 8;
	    mask.clipped = readList (cur);
	    mask.by = readList (cur);
	    if (selected && firstPuppetMesh == mesh && model.masks.size () < 64) {
		model.masks.push_back (std::move (mask));
	    }
	}
	if (!cur.ok) {
	    return fail ("invalid mesh tail");
	}
    }
    if (version < 13) {
	return model;
    }
    if (version >= 24) {
	cur.skip (8);
    }
    if (!selected && !model3D) {
	return fail ("no supported skinned mesh");
    }
    std::vector<Section> sections;
    while (cur.ok) {
	const auto tag = cur.readCString ();
	if (!cur.ok) {
	    return fail ("missing section terminator");
	}
	if (tag.empty ()) {
	    break;
	}
	const auto sectionVersion = tagVersion (tag);
	const auto end = cur.read<uint32_t> ();
	if (!cur.ok || sectionVersion == 0 || end < cur.off || end > cur.size) {
	    return fail ("invalid section framing");
	}
	sections.push_back ({ tag.substr (0, 4), sectionVersion, cur.off, end });
	cur.off = end;
    }
    for (size_t i = cur.off; i < cur.size; ++i) {
	if (data[i] != 0) {
	    return fail ("non-zero trailing data");
	}
    }
    const Section* skeleton = nullptr;
    const Section* animations = nullptr;
    const Section* morphs = nullptr;
    const Section* attachments = nullptr;
    for (const auto& section : sections) {
	if (section.tag == "MDLS") {
	    if (skeleton) {
		return fail ("duplicate skeleton section");
	    }
	    skeleton = &section;
	}
	if (section.tag == "MDMP") {
	    morphs = &section;
	}
	if (section.tag == "MDAT") {
	    attachments = &section;
	}
	if (section.tag == "MDLA") {
	    if (animations) {
		return fail ("duplicate animation section");
	    }
	    animations = &section;
	}
    }
    SkeletonCounts counts;
    if (skeleton && !parseSkeleton (data, *skeleton, model, counts)) {
	return fail ("invalid or unsupported skeleton");
    }
    if (skeleton) {
	for (size_t vertex = 0; vertex < model.positions.size (); ++vertex) {
	    for (unsigned component = 0; component < 4; ++component) {
		if (model.blendWeights[vertex][component] > 0
		    && model.blendIndices[vertex][component] >= model.bones.size ()) {
		    return fail ("weighted bone index out of range");
		}
	    }
	}
    }
    if (animations && (!skeleton || !parseAnimations (data, *animations, model, meshCount, counts))) {
	return fail ("invalid or unsupported animation framing");
    }
    // These only add to the picture; what cannot be read is left out of it
    if (morphs && !parseMorphs (data, *morphs, model, meshFlags)) {
	for (auto& set : model.morphSets) {
	    set.morphs.clear ();
	}
    }
    if (attachments && !parseAttachments (data, *attachments, model)) {
	model.attachments.clear ();
    }
    if (!model3D && firstPuppetMesh > 0) {
	std::swap (model.morphSets[0], model.morphSets[firstPuppetMesh]);
	for (auto& clip : model.clips) {
	    for (auto& track : clip.morphs) {
		track.mesh = track.mesh == firstPuppetMesh ? 0 : track.mesh == 0 ? firstPuppetMesh : track.mesh;
	    }
	}
    }
    std::erase_if (model.masks, [&] (const auto& mask) {
	const auto unknown = [&] (const uint32_t part) { return part >= model.parts.size (); };
	return std::ranges::any_of (mask.clipped, unknown) || std::ranges::any_of (mask.by, unknown);
    });
    // Every entry is drawn, so a part named over and over would be too
    for (auto& mask : model.masks) {
	for (auto* list : { &mask.clipped, &mask.by }) {
	    std::vector<bool> seen (model.parts.size (), false);
	    std::erase_if (*list, [&seen] (const uint32_t part) {
		const bool again = seen[part];
		seen[part] = true;
		return again;
	    });
	}
    }
    return model;
}
