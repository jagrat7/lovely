#include "PuppetModel.h"

#include <algorithm>
#include <cmath>
#include <numeric>

// What the animations of a puppet do to its picture besides moving its bones: fading and reordering
// its parts, and blending to other shapes.

using namespace WallpaperEngine::Render::Objects;

namespace {
float sample (const std::vector<float>& track, const float frame) {
    const auto at = std::min (static_cast<size_t> (frame), track.size () - 1);
    const auto next = std::min (at + 1, track.size () - 1);
    return track[at] + (track[next] - track[at]) * (frame - static_cast<float> (at));
}
} // namespace

bool PuppetModel::hasSurface () const {
    return std::ranges::any_of (morphSets, [] (const auto& set) { return !set.morphs.empty (); })
	|| std::ranges::any_of (clips, [] (const auto& clip) {
	       return !clip.alphas.empty () || !clip.priorities.empty ();
	   });
}

void PuppetModel::evaluateSurface (
    const std::vector<ActiveLayer>& layers, const double time, Surface& out
) const {
    out.alphas.clear ();
    out.morphs.resize (morphSets.size ());
    for (size_t mesh = 0; mesh < morphSets.size (); ++mesh) {
	out.morphs[mesh].assign (morphSets[mesh].morphs.size (), 0.0f);
    }
    std::vector<float> offsets (bones.size (), 0.0f);
    // An animation takes the place of the ones before it, or adds to what they do
    const auto blend = [] (float& value, const float next, const ActiveLayer& layer, const float weight) {
	value = layer.additive ? value + next * weight : value + (next - value) * weight;
    };
    for (const auto& layer : layers) {
	const float weight = layer.weight (time);
	if (weight == 0) {
	    continue;
	}
	const float frame = layer.sampleFrame (time);
	const auto& clip = *layer.clip;
	if (clip.alphas.size () == bones.size ()) {
	    out.alphas.resize (bones.size (), 1.0f);
	    for (size_t bone = 0; bone < bones.size (); ++bone) {
		if (clip.alphas[bone].empty ()) {
		    continue;
		}
		const float alpha = std::clamp (sample (clip.alphas[bone], frame), 0.0f, 1.0f);
		if (layer.additive) {
		    out.alphas[bone] *= 1 + (alpha - 1) * weight;
		} else {
		    blend (out.alphas[bone], alpha, layer, weight);
		}
	    }
	}
	for (size_t bone = 0; bone < std::min (clip.priorities.size (), bones.size ()); ++bone) {
	    if (!clip.priorities[bone].empty ()) {
		blend (offsets[bone], sample (clip.priorities[bone], frame), layer, weight);
	    }
	}
	for (const auto& track : clip.morphs) {
	    if (track.mesh < out.morphs.size () && track.morph < out.morphs[track.mesh].size ()
		&& !track.weights.empty ()) {
		blend (out.morphs[track.mesh][track.morph], sample (track.weights, frame), layer, weight);
	    }
	}
    }

    out.order.resize (parts.size ());
    std::iota (out.order.begin (), out.order.end (), 0u);
    if (priorities.size () == bones.size ()) {
	const auto priority = [&] (const uint32_t part) {
	    const auto bone = parts[part].bone;
	    return bone < bones.size () ? static_cast<float> (priorities[bone]) + offsets[bone] : 0.0f;
	};
	std::ranges::stable_sort (out.order, {}, priority);
    }
}

glm::vec3 PuppetModel::morphVertex (
    const Surface& surface, const std::vector<glm::mat4>& skin, const size_t mesh, const size_t vertex,
    const glm::vec3& place, float& alpha
) const {
    glm::vec3 moved (0.0f);
    if (mesh >= surface.morphs.size () || vertex >= morphSets[mesh].rows.size () || !morphSets[mesh].rows[vertex]) {
	return moved;
    }
    const size_t row = morphSets[mesh].rows[vertex] - 1;
    for (size_t i = 0; i < morphSets[mesh].morphs.size (); ++i) {
	const auto& morph = morphSets[mesh].morphs[i];
	float weight = std::clamp (surface.morphs[mesh][i], 0.0f, 1.0f);
	if (weight == 0) {
	    continue;
	}
	// As genericimage4.vert's MORPHING_MODIFIERS
	if (morph.mode && morph.bone < skin.size ()) {
	    const auto bone = skin[morph.bone] * glm::inverse (bones[morph.bone].bindWorldInverse);
	    const glm::vec2 away = glm::inverse (bone) * glm::vec4 (place, 1.0f);
	    const float distance = morph.mode & 2 ? away.x : glm::length (away);
	    const float span = morph.end - morph.start;
	    const float near = span == 0 ? (distance < morph.start ? 1.0f : 0.0f)
					 : std::clamp ((distance - morph.start) / span, 0.0f, 1.0f);
	    weight *= near * near * (3 - 2 * near);
	}
	moved += morph.offsets[row] * weight;
	if (!morph.alphas.empty ()) {
	    alpha *= 1 + (morph.alphas[row] - 1) * weight;
	}
    }
    return moved;
}

void PuppetModel::skinPositions (
    const std::vector<glm::mat4>& skin, std::vector<glm::vec3>& out, const Surface* surface,
    std::vector<float>* alphas
) const {
    const size_t count = positions.size ();
    out.resize (count);
    if (alphas) {
	alphas->resize (count);
    }
    const auto place = [&] (const size_t vertex, const glm::vec3& position) {
	glm::vec4 result (0.0f);
	for (int j = 0; j < 4; j++) {
	    const float weight = blendWeights[vertex][j];
	    const uint32_t bone = blendIndices[vertex][j];
	    if (weight != 0.0f && bone < skin.size ()) {
		result += skin[bone] * glm::vec4 (position, 1.0f) * weight;
	    }
	}
	return glm::vec3 (result);
    };
    for (size_t i = 0; i < count; i++) {
	out[i] = place (i, positions[i]);
	float alpha = 1;
	if (surface) {
	    const auto moved = morphVertex (*surface, skin, 0, i, out[i], alpha);
	    if (moved != glm::vec3 (0.0f)) {
		out[i] = place (i, positions[i] + moved);
	    }
	    if (!surface->alphas.empty ()) {
		float shown = 0;
		for (int j = 0; j < 4; j++) {
		    const uint32_t bone = blendIndices[i][j];
		    shown += blendWeights[i][j] * (bone < surface->alphas.size () ? surface->alphas[bone] : 1.0f);
		}
		alpha *= std::clamp (shown, 0.0f, 1.0f);
	    }
	}
	if (alphas) {
	    (*alphas)[i] = std::clamp (alpha, 0.0f, 1.0f);
	}
    }
}
