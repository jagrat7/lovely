#pragma once

#include <cstdint>
#include <functional>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <span>
#include <string>

namespace WallpaperEngine::Render::Drivers::Output {
class OutputViewport {
public:
    OutputViewport (glm::ivec4 viewport, std::string name, bool single = false);
    virtual ~OutputViewport () = default;

    glm::ivec4 viewport;
    std::string name;
    /** Global position of this viewport in the combined desktop coordinate space */
    glm::ivec2 globalPosition = { 0, 0 };
    /** Logical (unscaled) size in the same coordinate space as globalPosition */
    glm::ivec2 logicalSize = { 0, 0 };

    /** Whether this viewport is single in the framebuffer or shares space with more viewports */
    bool single;

    /**
     * Activates output's context for drawing
     */
    virtual void makeCurrent () = 0;

    /**
     * Swaps buffers to present data on the viewport
     */
    virtual void swapOutput () = 0;

    /** Fills width x height pixels, one 0xFFRRGGBB each, from the top left */
    using DrawPixels = std::function<void (std::span<uint32_t> pixels, int width, int height)>;

    /**
     * Shows pixels drawn on the CPU and keeps nothing of them, nor any OpenGL surface. What `draw`
     * throws comes through and leaves the output as it was. Only where VideoDriver::canShowPixels.
     */
    virtual void showPixels (const DrawPixels& draw) { }
};
} // namespace WallpaperEngine::Render::Drivers::Output
