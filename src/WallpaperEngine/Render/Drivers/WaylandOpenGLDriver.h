#pragma once

#ifdef ENABLE_WAYLAND

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glew.h>
#include <mpv/render_gl.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wayland-egl.h>

#include <chrono>
#include <optional>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Input/Drivers/WaylandMouseInput.h"
#include "WallpaperEngine/Render/Drivers/Detectors/WaylandFullScreenDetector.h"
#include "WallpaperEngine/Render/Drivers/Output/WaylandOutput.h"
#include "WallpaperEngine/Render/Drivers/Output/WaylandOutputViewport.h"
#include "WallpaperEngine/Render/Drivers/VideoDriver.h"

namespace WallpaperEngine::Application {
class ApplicationContext;
class WallpaperApplication;
} // namespace WallpaperEngine::Application

struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;
struct zxdg_output_manager_v1;
struct wp_viewporter;
struct wp_fractional_scale_manager_v1;

namespace WallpaperEngine::Render::Drivers {
using namespace WallpaperEngine::Application;
using namespace WallpaperEngine::Input::Drivers;
class WaylandOpenGLDriver;

namespace Output {
    class WaylandOutputViewport;
    class WaylandOutput;
} // namespace Output

class WaylandOpenGLDriver final : public VideoDriver {
    friend class Output::WaylandOutput;
    friend class CWaylandMouseInput;

public:
    struct SEGLContext {
	EGLDisplay display = nullptr;
	mutable mpv_opengl_drm_params_v2 drm { .fd = -1, .render_fd = -1 };
	EGLConfig config = nullptr;
	EGLContext context = nullptr;
	PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC eglCreatePlatformWindowSurfaceEXT = nullptr;
    };

    struct WaylandContext {
	wl_display* display = nullptr;
	wl_registry* registry = nullptr;
	wl_compositor* compositor = nullptr;
	wl_shm* shm = nullptr;
	zwlr_layer_shell_v1* layerShell = nullptr;
	wl_seat* seat = nullptr;
	zxdg_output_manager_v1* xdgOutputManager = nullptr;
	wp_viewporter* viewporter = nullptr;
	wp_fractional_scale_manager_v1* fractionalScaleManager = nullptr;
    };

    explicit WaylandOpenGLDriver (ApplicationContext& context, WallpaperApplication& app);
    ~WaylandOpenGLDriver ();

    [[nodiscard]] Output::Output& getOutput () override;
    float getRenderTime () const override;
    [[nodiscard]] uint32_t getPassCounter () const override;
    void paceRender (float minimumTime);
    bool closeRequested () override;
    void resizeWindow (glm::ivec2 size) override;
    void resizeWindow (glm::ivec4 sizeandpos) override;
    void showWindow () override;
    void hideWindow () override;
    glm::ivec2 getFramebufferSize () const override;
    uint32_t getFrameCounter () const override;
    void dispatchEventQueue () override;
    void waitPaused () override;
    [[nodiscard]] void* getProcAddress (const char* name) const override;
    [[nodiscard]] mpv_render_param mpvDisplay () const override;

    void onLayerClose (Output::WaylandOutputViewport*);
    [[nodiscard]] bool canReleaseOutputSurfaces () const override { return true; }
    bool releaseOutputSurfaces () override;
    bool acquireOutputSurfaces () override;
    void coverOutputs (std::set<std::string> outputs) override;
    [[nodiscard]] std::set<std::string> connectedOutputs () override;
    [[nodiscard]] bool canShowPixels () const override { return true; }
    void requestRedraw (const std::string& output) override;
    void releaseGL () override;
    /** starts EGL if it isn't running */
    void startEGL ();
    /** loads the OpenGL functions once a context is current */
    void loadGL ();
    /**
     * Called from the wl_output `done` event, which also ends bursts of property changes.
     * After startup it can be a hotplug (output re-enabled, DP link re-trained): one that
     * is to be covered gets its layer surface back, and the app hears what is plugged in.
     */
    void onOutputAnnounced (Output::WaylandOutputViewport*);
    Output::WaylandOutputViewport* surfaceToViewport (const wl_surface*) const;

    Output::WaylandOutputViewport* viewportInFocus = nullptr;

    [[nodiscard]] SEGLContext* getEGLContext ();
    [[nodiscard]] WaylandContext* getWaylandContext ();

    /** List of available screens */
    std::vector<Output::WaylandOutputViewport*> m_screens = {};
    /** the outputs that have something to show; the others get no surface */
    std::set<std::string> m_covered;
    /** set once startup layer surfaces exist; wl_output events after this are hotplug */
    bool m_outputsInitialized = false;

private:
    /** The output used by the driver */
    Output::WaylandOutput m_output;
    /** The EGL context in use */
    SEGLContext m_eglContext = {};
    /** The Wayland context in use */
    WaylandContext m_waylandContext = {};
    mutable bool m_requestedExit;
    bool m_glLoaded = false;
    /** between releaseOutputSurfaces and acquireOutputSurfaces, when no output may get a surface */
    bool m_released = false;

    void initWaylandRegistry ();
    void checkRequestedOutputs () const;
    /** Gives every output a surface or takes it away, as m_covered and m_released ask */
    void updateSurfaces ();
    void initEGL ();
    void initGLEW ();
    void finishEGL () const;

    uint32_t m_frameCounter = 0;
    uint32_t m_passCounter = 0;
    std::optional<std::chrono::steady_clock::time_point> m_lastRenderStart;
    ApplicationContext& m_context;
    WaylandMouseInput m_mouseInput;

    std::chrono::high_resolution_clock::time_point renderStart = std::chrono::high_resolution_clock::now ();
};
} // namespace WallpaperEngine::Render::Drivers
#endif /* ENABLE_WAYLAND */