#include "StillPicture.h"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <vector>

using namespace WallpaperEngine::Data::Assets;

namespace {
/** One direction of the picture on the screen. */
struct Axis {
    /** the part of the picture to scale, in its own pixels, and the pixels it becomes */
    int from = 0;
    int count = 0;
    int size = 0;
    /** the scaled pixel for every pixel of the screen, or -1 outside the picture */
    std::vector<int> pixels;
};

int wrap (const int at, const int size) { return ((at % size) + size) % size; }

Axis axis (
    const float begin, const float end, const int picture, const int screen, const bool repeat, const bool border
) {
    const double whole = std::max (1.0, std::round (static_cast<double> (screen) / (end - begin)));
    const double start = std::round (-static_cast<double> (begin) * screen / (end - begin));
    const double left = std::clamp (-start, 0.0, whole);
    const double right = std::clamp (screen - start, 0.0, whole);
    const bool repeats = repeat && (start > 0 || start + whole < screen);
    Axis result { .from = 0, .count = picture };

    // only what is on screen is scaled, whole pictures only when they show more than once
    if (!repeats) {
	result.from = std::clamp (static_cast<int> (std::floor (left * picture / whole)), 0, picture - 1);
	result.count = std::clamp (static_cast<int> (std::ceil (right * picture / whole)), result.from + 1, picture)
	    - result.from;
    }

    const double first = std::round (result.from * whole / picture);
    const double last = std::round ((result.from + result.count) * whole / picture);
    result.size = std::max (1, static_cast<int> (last - first));

    for (int at = 0; at < screen; at++) {
	const int inside = at - static_cast<int> (start + first);
	const bool outside = inside < 0 || inside >= result.size;
	result.pixels.push_back (
	    repeats                 ? wrap (inside, result.size)
		: border && outside ? -1
				    : std::clamp (inside, 0, result.size - 1)
	);
    }

    return result;
}

/** Without blending: every pixel of the screen shows the pixel of the picture under its middle. */
Axis nearestAxis (
    const float begin, const float end, const int picture, const int screen, const bool repeat, const bool border
) {
    Axis result { .from = picture };
    int last = 0;

    for (int at = 0; at < screen; at++) {
	const double position = begin + (at + 0.5) / screen * (static_cast<double> (end) - begin);
	// a middle right between two pixels must not fall to either side by rounding, here or in the present shader
	const auto pixel = static_cast<int> (std::floor (position * picture + 1.0 / 512.0));
	const bool outside = border && (position < 0.0 || position > 1.0);
	result.pixels.push_back (outside ? -1 : repeat ? wrap (pixel, picture) : std::clamp (pixel, 0, picture - 1));

	if (!outside) {
	    result.from = std::min (result.from, result.pixels.back ());
	    last = std::max (last, result.pixels.back ());
	}
    }

    result.from = std::min (result.from, last);
    result.count = result.size = last - result.from + 1;

    for (int& pixel : result.pixels) {
	pixel = pixel < 0 ? -1 : pixel - result.from;
    }

    return result;
}

uint32_t composite (const uint32_t pixel, const uint32_t padding) {
    const uint32_t alpha = pixel >> 24;

    if (alpha == 255) {
	return pixel;
    }

    if (alpha == 0) {
	return 0xFF000000 | padding;
    }

    const uint32_t inverse = 255 - alpha;
    uint32_t result = 0xFF000000;

    for (const int shift : { 0, 8, 16 }) {
	const uint32_t channel = (pixel >> shift & 0xFF) + ((padding >> shift & 0xFF) * inverse + 127) / 255;
	result |= std::min<uint32_t> (channel, 255) << shift;
    }

    return result;
}

/** the arithmetic of the present shader in CWallpaper::setupShaders */
uint32_t correct (const uint32_t pixel, const glm::vec4& cc, const glm::mat3& hue) {
    glm::vec3 c = glm::vec3 (pixel >> 16 & 0xFF, pixel >> 8 & 0xFF, pixel & 0xFF) / 255.0f;
    c *= cc.x;
    c = (c - 0.5f) * cc.y + 0.5f;
    c = c * hue;
    c = glm::mix (glm::vec3 (glm::dot (c, glm::vec3 (0.299f, 0.587f, 0.114f))), c, cc.z);
    const glm::uvec3 result = glm::round (glm::clamp (c, 0.0f, 1.0f) * 255.0f);
    return 0xFF000000 | result.x << 16 | result.y << 8 | result.z;
}

glm::mat3 hueRotation (const float angle) {
    if (angle == 0.0f) {
	return glm::mat3 (1.0f);
    }

    const glm::mat3 luma (0.299f, 0.587f, 0.114f, 0.299f, 0.587f, 0.114f, 0.299f, 0.587f, 0.114f);
    const glm::mat3 cosine (0.701f, -0.587f, -0.114f, -0.299f, 0.413f, -0.114f, -0.299f, -0.587f, 0.886f);
    const glm::mat3 sine (0.168f, 0.330f, -0.497f, -0.328f, 0.035f, 0.292f, 1.250f, -1.050f, -0.203f);
    return luma + std::cos (angle) * cosine + std::sin (angle) * sine;
}
} // namespace

void WallpaperEngine::Render::drawStillPicture (
    PictureFile& picture, const WallpaperState::TextureUVs& window, const uint32_t clamp, const uint32_t padding,
    const glm::vec4& colorCorrection, const std::span<uint32_t> out, const int width, const int height
) {
    const uint32_t empty = 0xFF000000 | padding;
    const bool border = (clamp & TextureFlags_ClampUVsBorder) != 0;
    const bool repeat = (clamp & (TextureFlags_ClampUVs | TextureFlags_ClampUVsBorder)) == 0;
    const bool nearest = (clamp & TextureFlags_NoInterpolation) != 0 && !picture.scalable ();
    const auto place = nearest ? nearestAxis : axis;
    const Axis x = place (window.ustart, window.uend, picture.width (), width, repeat, border);
    const Axis y = place (window.vstart, window.vend, picture.height (), height, repeat, border);
    const auto pixels
	= picture.draw ({ .x = x.from, .y = y.from, .width = x.count, .height = y.count }, x.size, y.size);
    const bool blend = picture.hasAlpha ();

    for (int line = 0; line < height; line++) {
	const int fromLine = y.pixels[line];
	const auto row = out.subspan (static_cast<size_t> (line) * width, width);

	if (fromLine < 0) {
	    std::ranges::fill (row, empty);
	    continue;
	}

	const uint32_t* from = pixels.data () + static_cast<size_t> (fromLine) * x.size;

	for (int column = 0; column < width; column++) {
	    const int fromColumn = x.pixels[column];
	    row[column] = fromColumn < 0 ? empty : blend ? composite (from[fromColumn], padding) : from[fromColumn];
	}
    }

    if (colorCorrection == glm::vec4 (1.0f, 1.0f, 1.0f, 0.0f)) {
	return;
    }

    const glm::mat3 hue = hueRotation (colorCorrection.w);
    std::ranges::transform (out, out.begin (), [&] (const uint32_t pixel) {
	return correct (pixel, colorCorrection, hue);
    });
}

uint32_t WallpaperEngine::Render::corrected (const uint32_t color, const glm::vec4& colorCorrection) {
    return correct (color, colorCorrection, hueRotation (colorCorrection.w));
}
