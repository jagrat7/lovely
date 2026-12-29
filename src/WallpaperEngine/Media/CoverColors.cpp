#include "CoverColors.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

using namespace WallpaperEngine::Media;

namespace {
float luminance (const glm::vec3& color) {
    const glm::vec3 linear = glm::pow (color, glm::vec3 (2.2f));
    return glm::dot (linear, glm::vec3 (0.2126f, 0.7152f, 0.0722f));
}

/** WCAG's contrast ratio, from 1 to 21 */
float contrast (const glm::vec3& a, const glm::vec3& b) {
    const auto [dark, light] = std::minmax ({ luminance (a), luminance (b) });
    return (light + 0.05f) / (dark + 0.05f);
}
} // namespace

CoverColors WallpaperEngine::Media::coverColors (const std::span<const uint8_t> rgba) {
    struct Shade {
	glm::vec3 sum { 0.0f };
	float count = 0.0f;
    };
    // Sixteen steps per channel put a colour's shades together
    std::vector<Shade> shades (16 * 16 * 16);
    for (size_t i = 0; i + 3 < rgba.size (); i += 4) {
	if (rgba[i + 3] < 128) {
	    continue;
	}
	auto& shade = shades[(rgba[i] >> 4) << 8 | (rgba[i + 1] >> 4) << 4 | rgba[i + 2] >> 4];
	shade.sum += glm::vec3 (rgba[i], rgba[i + 1], rgba[i + 2]) / 255.0f;
	shade.count++;
    }
    std::erase_if (shades, [] (const Shade& shade) { return shade.count == 0.0f; });
    if (shades.empty ()) {
	return {};
    }
    std::ranges::stable_sort (shades, std::greater {}, &Shade::count);

    std::vector<glm::vec3> picked;
    for (const auto& shade : shades) {
	const glm::vec3 color = shade.sum / shade.count;
	if (std::ranges::all_of (picked, [&color] (const auto& other) {
		return glm::distance (color, other) > 0.3f;
	    })) {
	    picked.push_back (color);
	}
	if (picked.size () == 3) {
	    break;
	}
    }

    CoverColors result { .primary = picked.front () };
    result.highContrast = contrast (result.primary, glm::vec3 (0.0f)) > contrast (result.primary, glm::vec3 (1.0f))
	? glm::vec3 (0.0f)
	: glm::vec3 (1.0f);
    // A cover of one colour gets others from it
    result.secondary = picked.size () > 1 ? picked[1] : glm::mix (result.primary, result.highContrast, 0.5f);
    result.tertiary = picked.size () > 2 ? picked[2] : glm::mix (result.primary, result.highContrast, 0.25f);
    constexpr float READABLE = 4.5f;
    result.text = contrast (result.primary, result.secondary) >= READABLE ? result.secondary
	: contrast (result.primary, result.tertiary) >= READABLE          ? result.tertiary
									  : result.highContrast;
    return result;
}
