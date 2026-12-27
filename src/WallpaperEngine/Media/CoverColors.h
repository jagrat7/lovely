#pragma once

#include <cstdint>
#include <span>

#include <glm/vec3.hpp>

namespace WallpaperEngine::Media {
/** The colours a cover picture is told by, from 0 to 1. The defaults are for media without one */
struct CoverColors {
    glm::vec3 primary { 0.12f };
    glm::vec3 secondary { 0.0f };
    glm::vec3 tertiary { 0.25f };
    /** Reads well on the primary colour: one of the other two if they do, or black or white */
    glm::vec3 text { 1.0f };
    /** Black or white, whichever stands out more from the primary colour */
    glm::vec3 highContrast { 1.0f };
};

/** Picks the most common colours of an RGBA picture that are easy to tell apart */
CoverColors coverColors (std::span<const uint8_t> rgba);
} // namespace WallpaperEngine::Media
