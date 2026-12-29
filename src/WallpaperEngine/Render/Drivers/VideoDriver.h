#pragma once

#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"
#include "WallpaperEngine/Render/Drivers/Output/Output.h"
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <mpv/render.h>
#include <set>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace WallpaperEngine::Application {
class WallpaperApplication;
}

namespace WallpaperEngine::Input {
class InputContext;
class CWaylandMouseInput;
}

namespace WallpaperEngine::Render::Drivers {
namespace Detectors {
    class FullScreenDetector;
}

class VideoDriver {
public:
    /** The driver was reset or slept, and everything in OpenGL is gone */
    struct ContextLost : std::runtime_error {
	ContextLost () : std::runtime_error ("OpenGL context lost") { }
    };

    /** How long a paused engine rests before it looks around again */
    static constexpr int PAUSED_WAIT_MS = 250;

    explicit VideoDriver (WallpaperApplication& app, Input::MouseInput& mouseInput);
    virtual ~VideoDriver () = default;

    /**
     * @return The current output in use
     */
    [[nodiscard]] virtual Output::Output& getOutput () = 0;
    /**
     * @return The time that has passed since the driver started
     */
    [[nodiscard]] virtual float getRenderTime () const = 0;
    /**
     * @return If a close was requested by the OS
     */
    virtual bool closeRequested () = 0;
    /**
     * @param size The new size for the window
     */
    virtual void resizeWindow (glm::ivec2 size) = 0;
    /**
     * @param positionAndSize The new size and position of the window
     */
    virtual void resizeWindow (glm::ivec4 positionAndSize) = 0;
    /**
     * Shows the window created by the driver
     */
    virtual void showWindow () = 0;
    /**
     * Hides the window created by the driver
     */
    virtual void hideWindow () = 0;
    [[nodiscard]] virtual bool canReleaseOutputSurfaces () const { return false; }
    virtual bool releaseOutputSurfaces () { return false; }
    /** Recreate the surfaces released above; the caller rebuilds wallpapers after. */
    virtual bool acquireOutputSurfaces () { return false; }
    /** Leaves every output but these to whatever else draws there. Only where canReleaseOutputSurfaces. */
    virtual void coverOutputs (std::set<std::string> outputs) { }
    /** The outputs plugged in, covered or not; none while they are released */
    [[nodiscard]] virtual std::set<std::string> connectedOutputs ();
    /** Whether the outputs can show a picture drawn on the CPU, without OpenGL */
    [[nodiscard]] virtual bool canShowPixels () const { return false; }
    /** Draws this output on the next pass, for drivers that only draw what changes */
    virtual void requestRedraw (const std::string& output) { }
    /** Gives OpenGL and its memory back; making an output current starts it again. No GL object may be left. */
    virtual void releaseGL () { }
    /**
     * @return The size of the framebuffer available for the driver
     */
    [[nodiscard]] virtual glm::ivec2 getFramebufferSize () const = 0;
    /**
     * @return The number of rendered frames since the start of the driver
     */
    [[nodiscard]] virtual uint32_t getFrameCounter () const = 0;
    /**
     * @return A key that advances once per driver loop pass, whether or not a scene rendered
     */
    [[nodiscard]] virtual uint32_t getPassCounter () const = 0;
    /**
     * @param name
     * @return GetProcAddress for this video driver
     */
    [[nodiscard]] virtual void* getProcAddress (const char* name) const = 0;
    /** The display mpv needs to decode on the graphics card (VA-API), none if there is none */
    [[nodiscard]] virtual mpv_render_param mpvDisplay () const { return {}; }
    /**
     * Process events on the driver and renders a frame
     */
    virtual void dispatchEventQueue () = 0;
    /**
     * What a paused engine does in place of dispatchEventQueue: waits PAUSED_WAIT_MS and draws nothing. A driver
     * that can tell when something happens ends the wait there, and still draws an output that is new or resized.
     */
    virtual void waitPaused () { usleep (PAUSED_WAIT_MS * 1000); }
    /**
     * @return The app that owns this driver
     */
    [[nodiscard]] WallpaperApplication& getApp () const;

    /**
     * @return The input context in use by this driver
     */
    [[nodiscard]] Input::InputContext& getInputContext ();

private:
    /** App that owns this driver */
    WallpaperApplication& m_app;
    Input::InputContext m_inputContext;
};
} // namespace WallpaperEngine::Render::Drivers