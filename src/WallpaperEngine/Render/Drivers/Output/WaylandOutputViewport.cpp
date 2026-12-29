#include "WaylandOutputViewport.h"
#include "WallpaperEngine/Logging/Log.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#define class _class
#define namespace _namespace
#define static
extern "C" {
#include "fractional-scale-v1-protocol.h"
#include "viewporter-protocol.h"
#include "wlr-layer-shell-unstable-v1-protocol.h"
#include "xdg-output-unstable-v1-protocol.h"
#include "xdg-shell-protocol.h"
}
#undef class
#undef namespace
#undef static

using namespace WallpaperEngine::Render::Drivers;
using namespace WallpaperEngine::Render::Drivers::Output;

/** How long an uncovered output waits for a wallpaper that shows nothing */
static constexpr std::chrono::seconds PATIENCE (5);

static void handleLSConfigure (void* data, zwlr_layer_surface_v1* surface, uint32_t serial, uint32_t w, uint32_t h) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);
    viewport->size = { w, h };
    viewport->logicalSize = { w, h };
    viewport->resize ();

    zwlr_layer_surface_v1_ack_configure (surface, serial);

    // stretches the last picture over the new size until the next one is drawn
    if (viewport->surfaceViewport) {
	wl_surface_commit (viewport->surface);
    }
}

static void handleLSClosed (void* data, zwlr_layer_surface_v1* surface) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    viewport->getDriver ()->onLayerClose (viewport);
}

static void geometry (
    void* data, wl_output* output, int32_t x, int32_t y, int32_t width_mm, int32_t height_mm, int32_t subpixel,
    const char* make, const char* model, int32_t transform
) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);
    // only use geometry position as fallback if xdg-output hasn't provided one
    if (!viewport->hasXdgLogicalPosition) {
	viewport->globalPosition = { x, y };
    }
    sLog.debug ("SPAN DEBUG geometry: output '", viewport->name, "' position=(", x, ",", y, ") transform=", transform);
}

static void mode (void* data, wl_output* output, uint32_t flags, int32_t width, int32_t height, int32_t refresh) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    // the mode is in physical pixels. once a layer surface exists its configure carries
    // the logical size, which is what size holds, so a later mode must not overwrite it
    if (!viewport->layerSurface) {
	viewport->size = { width, height };
	viewport->viewport = { 0, 0, viewport->size.x * viewport->scale, viewport->size.y * viewport->scale };
    }

    if (viewport->initialized) {
	viewport->getDriver ()->getOutput ().reset ();
    }
}

static void done (void* data, wl_output* wl_output) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    viewport->initialized = true;

    // runtime hotplug hook: a no-op during startup and for property-change bursts
    viewport->getDriver ()->onOutputAnnounced (viewport);
}

static void scale (void* data, wl_output* wl_output, int32_t scale) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    viewport->scale = scale;

    if (viewport->layerSurface) {
	viewport->resize ();
    }

    if (viewport->initialized) {
	viewport->getDriver ()->getOutput ().reset ();
    }
}

static void name (void* data, wl_output* wl_output, const char* name) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    if (name) {
	viewport->name = name;
    }

    // ensure the output is updated with the new name too
    viewport->getDriver ()->getOutput ().reset ();
}

static void description (void* data, wl_output* wl_output, const char* description) {
    // ignored
}

static void preferredScale (void* data, wp_fractional_scale_v1* object, uint32_t scale) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    viewport->fractionalScale = static_cast<int> (scale);
    viewport->resize ();
}

static void surfaceFrameCallback (void* data, struct wl_callback* cb, uint32_t time) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);

    wl_callback_destroy (cb);

    viewport->frameCallback = nullptr;
    viewport->framePending = true;
}

constexpr struct wl_callback_listener frameListener = { .done = surfaceFrameCallback };

constexpr struct wp_fractional_scale_v1_listener fractionalScaleListener = { .preferred_scale = preferredScale };

// the compositor has made its own copy: the picture stays on screen without the buffer
static void pixelsReleased (void* data, wl_buffer* buffer) { wl_buffer_destroy (buffer); }

constexpr wl_buffer_listener pixelsListener = { .release = pixelsReleased };

constexpr wl_output_listener outputListener
    = { .geometry = geometry, .mode = mode, .done = done, .scale = scale, .name = name, .description = description };

constexpr struct zwlr_layer_surface_v1_listener layerSurfaceListener = {
    .configure = handleLSConfigure,
    .closed = handleLSClosed,
};

static void xdgOutputLogicalPosition (void* data, struct zxdg_output_v1* xdg_output, int32_t x, int32_t y) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);
    viewport->globalPosition = { x, y };
    viewport->hasXdgLogicalPosition = true;
    sLog.debug ("SPAN DEBUG xdg-output logical_position: '", viewport->name, "' position=(", x, ",", y, ")");
}

static void xdgOutputLogicalSize (void* data, struct zxdg_output_v1* xdg_output, int32_t width, int32_t height) {
    const auto viewport = static_cast<WaylandOutputViewport*> (data);
    viewport->logicalSize = { width, height };
    if (viewport->initialized) {
	viewport->getDriver ()->getOutput ().reset ();
    }
}

static void xdgOutputDone (void* data, struct zxdg_output_v1* xdg_output) {
    // deprecated since xdg-output v3, compositor uses wl_output.done instead
}

static void xdgOutputName (void* data, struct zxdg_output_v1* xdg_output, const char* name) {
    // already handled by wl_output.name
}

static void xdgOutputDescription (void* data, struct zxdg_output_v1* xdg_output, const char* description) {
    // ignored
}

constexpr struct zxdg_output_v1_listener xdgOutputListener = {
    .logical_position = xdgOutputLogicalPosition,
    .logical_size = xdgOutputLogicalSize,
    .done = xdgOutputDone,
    .name = xdgOutputName,
    .description = xdgOutputDescription,
};

WaylandOutputViewport::WaylandOutputViewport (
    WaylandOpenGLDriver* driver, uint32_t waylandName, uint32_t version, struct wl_registry* registry
) : OutputViewport ({ 0, 0, 0, 0 }, "", true), size ({ 0, 0 }), waylandName (waylandName), m_driver (driver) {
    // the name event this driver matches outputs by exists from version 4
    if (version < 4) {
	sLog.exception ("wl_output version ", version, " is too old, version 4 is required");
    }

    this->output = static_cast<wl_output*> (wl_registry_bind (registry, waylandName, &wl_output_interface, 4));
    wl_output_add_listener (output, &outputListener, this);
}

void WaylandOutputViewport::setupXdgOutput (zxdg_output_manager_v1* manager) {
    this->xdgOutput = zxdg_output_manager_v1_get_xdg_output (manager, this->output);
    zxdg_output_v1_add_listener (this->xdgOutput, &xdgOutputListener, this);
}

void WaylandOutputViewport::teardownSurfaces () {
    if (this->frameCallback) {
	wl_callback_destroy (this->frameCallback);
	this->frameCallback = nullptr;
    }

    if (this->cursorSurface) {
	wl_surface_destroy (this->cursorSurface);
	this->cursorSurface = nullptr;
    }

    if (this->cursorTheme) {
	wl_cursor_theme_destroy (this->cursorTheme);
	this->cursorTheme = nullptr;
    }

    this->pointer = nullptr;
    this->teardownEGL ();

    if (this->layerSurface) {
	zwlr_layer_surface_v1_destroy (this->layerSurface);
	this->layerSurface = nullptr;
    }

    if (this->fractionalScaleObject) {
	wp_fractional_scale_v1_destroy (this->fractionalScaleObject);
	this->fractionalScaleObject = nullptr;
    }

    if (this->surfaceViewport) {
	wp_viewport_destroy (this->surfaceViewport);
	this->surfaceViewport = nullptr;
    }

    this->fractionalScale = 0;

    if (this->surface) {
	wl_surface_destroy (this->surface);
	this->surface = nullptr;
    }

    this->framePending = false;
    this->m_layout = {};
    this->callbackInitialized = false;
    this->rendering = false;
    this->m_covered = false;
    this->m_waitingSince.reset ();
}

void WaylandOutputViewport::setupEGL () {
    m_driver->startEGL ();
    const glm::ivec2 pixels = this->pixelSize ();
    eglWindow = wl_egl_window_create (surface, pixels.x, pixels.y);
    eglSurface = m_driver->getEGLContext ()->eglCreatePlatformWindowSurfaceEXT (
	m_driver->getEGLContext ()->display, m_driver->getEGLContext ()->config, eglWindow, nullptr
    );
}

void WaylandOutputViewport::teardownEGL () {
    if (this->eglSurface) {
	const auto* egl = m_driver->getEGLContext ();

	// the context stays current without a surface, because what is freed next still needs it
	if (eglGetCurrentSurface (EGL_DRAW) == this->eglSurface) {
	    eglMakeCurrent (egl->display, EGL_NO_SURFACE, EGL_NO_SURFACE, egl->context);
	}

	eglDestroySurface (egl->display, this->eglSurface);
	this->eglSurface = nullptr;
    }

    if (this->eglWindow) {
	wl_egl_window_destroy (this->eglWindow);
	this->eglWindow = nullptr;
    }

    this->swapIntervalConfigured = false;
}

void WaylandOutputViewport::setupLS () {
    surface = wl_compositor_create_surface (m_driver->getWaylandContext ()->compositor);

    const auto* context = m_driver->getWaylandContext ();
    if (context->viewporter && context->fractionalScaleManager) {
	surfaceViewport = wp_viewporter_get_viewport (context->viewporter, surface);
	fractionalScaleObject
	    = wp_fractional_scale_manager_v1_get_fractional_scale (context->fractionalScaleManager, surface);
	wp_fractional_scale_v1_add_listener (fractionalScaleObject, &fractionalScaleListener, this);
    }

    zwlr_layer_shell_v1_layer wlrLayer;
    switch (m_driver->getApp ().getContext ().settings.render.wayland.layer) {
	case WallpaperEngine::Application::ApplicationContext::WAYLAND_LAYER_BACKGROUND:
	    wlrLayer = ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;
	    break;
	case WallpaperEngine::Application::ApplicationContext::WAYLAND_LAYER_TOP:
	    wlrLayer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
	    break;
	case WallpaperEngine::Application::ApplicationContext::WAYLAND_LAYER_OVERLAY:
	    wlrLayer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
	    break;
	case WallpaperEngine::Application::ApplicationContext::WAYLAND_LAYER_BOTTOM:
	default:
	    wlrLayer = ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
	    break;
    }

    layerSurface = zwlr_layer_shell_v1_get_layer_surface (
	m_driver->getWaylandContext ()->layerShell, surface, output, wlrLayer, "linux-wallpaperengine"
    );

    if (!layerSurface) {
	sLog.exception ("Failed to get a layer surface");
    }

    wl_region* region = wl_compositor_create_region (m_driver->getWaylandContext ()->compositor);
    if (m_driver->getApp ().getContext ().settings.mouse.enabled) {
	wl_region_add (region, 0, 0, INT32_MAX, INT32_MAX);
    }

    // Mark the surface as fully opaque so the compositor can skip rendering
    // anything below it and avoid alpha-blending. Wallpapers are by definition
    // the bottommost visible content, so this is always a win.
    wl_region* opaqueRegion = wl_compositor_create_region (m_driver->getWaylandContext ()->compositor);
    wl_region_add (opaqueRegion, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_set_opaque_region (surface, opaqueRegion);
    wl_region_destroy (opaqueRegion);

    zwlr_layer_surface_v1_set_size (layerSurface, 0, 0);
    zwlr_layer_surface_v1_set_anchor (
	layerSurface,
	ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP
	    | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
    );
    zwlr_layer_surface_v1_set_keyboard_interactivity (layerSurface, false);
    zwlr_layer_surface_v1_add_listener (layerSurface, &layerSurfaceListener, this);
    zwlr_layer_surface_v1_set_exclusive_zone (layerSurface, -1);
    wl_surface_set_input_region (surface, region);
    wl_region_destroy (region);
    wl_surface_commit (surface);
    wl_display_roundtrip (m_driver->getWaylandContext ()->display);

    static const int XCURSORSIZE = [] {
	const char* env = getenv ("XCURSOR_SIZE");
	const long parsed = env ? strtol (env, nullptr, 10) : 0;
	return parsed > 0 && parsed < 1024 ? static_cast<int> (parsed) : 24;
    }();
    cursorTheme
	= wl_cursor_theme_load (getenv ("XCURSOR_THEME"), XCURSORSIZE * scale, m_driver->getWaylandContext ()->shm);

    if (!cursorTheme) {
	sLog.exception ("Failed to get a cursor theme");
    }

    // a theme without this cursor leaves pointer null and the enter handler skips the cursor
    pointer = wl_cursor_theme_get_cursor (cursorTheme, "left_ptr");
    cursorSurface = wl_compositor_create_surface (m_driver->getWaylandContext ()->compositor);

    if (!cursorSurface) {
	sLog.exception ("Failed to get a cursor surface");
    }

    this->m_driver->getOutput ().reset ();
}

WaylandOpenGLDriver* WaylandOutputViewport::getDriver () const { return this->m_driver; }

void WaylandOutputViewport::makeCurrent () {
    if (this->surface != nullptr && this->eglSurface == nullptr) {
	this->setupEGL ();
    }

    const EGLBoolean result = eglMakeCurrent (
	m_driver->getEGLContext ()->display, eglSurface, eglSurface, m_driver->getEGLContext ()->context
    );

    if (result == EGL_FALSE) {
	if (eglGetError () == EGL_CONTEXT_LOST) {
	    throw VideoDriver::ContextLost {};
	}
	sLog.error ("Couldn't make egl current");
	return;
    }

    m_driver->loadGL ();

    // Swap interval 0: never let eglSwapBuffers block. Pacing comes from frame
    // callbacks (plus the FPS cap), never from swap throttling - and a blocking swap on
    // a DPMS-off output wedges the whole single-threaded loop, taking the command
    // socket down with it. EGL defaults to 1; set once per surface after it is current.
    if (!this->swapIntervalConfigured) {
	eglSwapInterval (m_driver->getEGLContext ()->display, 0);
	this->swapIntervalConfigured = true;
    }
}

bool WaylandOutputViewport::waitsForPicture () {
    const auto now = std::chrono::steady_clock::now ();

    if (this->m_covered || now - this->m_waitingSince.value_or (now) > PATIENCE) {
	return false;
    }

    this->m_waitingSince = this->m_waitingSince.value_or (now);
    // nothing was handed over, so no frame callback will ask for the next one
    this->framePending = true;
    return true;
}

void WaylandOutputViewport::swapOutput () {
    this->callbackInitialized = true;
    this->m_covered = true;

    this->makeCurrent ();

    if (getenv ("LWE_EGLDEBUG") != nullptr) {
	static int dbgN = 0;
	if (dbgN++ < 4) {
	    EGLint sw = 0, sh = 0;
	    eglQuerySurface (m_driver->getEGLContext ()->display, this->eglSurface, EGL_WIDTH, &sw);
	    eglQuerySurface (m_driver->getEGLContext ()->display, this->eglSurface, EGL_HEIGHT, &sh);
	    GLint vp[4] = { 0, 0, 0, 0 };
	    glGetIntegerv (GL_VIEWPORT, vp);
	    sLog.error (
		"LWE-EGLSURF ", this->name, " eglSurface=", sw, "x", sh, " viewport.size=", size.x, "x", size.y,
		" scale=", scale, " glViewport=", vp[2], "x", vp[3]
	    );
	}
    }
    // a callback still pending from a frame the compositor never answered would leak
    if (frameCallback) {
	wl_callback_destroy (frameCallback);
    }

    frameCallback = wl_surface_frame (surface);
    wl_callback_add_listener (frameCallback, &frameListener, this);
    // before the swap: it commits the new buffer, which must not show at the old scale
    if (!surfaceViewport) {
	wl_surface_set_buffer_scale (surface, scale);
    }
    if (!eglSwapBuffers (m_driver->getEGLContext ()->display, this->eglSurface) && eglGetError () == EGL_CONTEXT_LOST) {
	throw VideoDriver::ContextLost {};
    }
    wl_surface_damage_buffer (surface, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_commit (surface);
}

double WaylandOutputViewport::pixelScale () const { return fractionalScale > 0 ? fractionalScale / 120.0 : scale; }

glm::ivec2 WaylandOutputViewport::pixelSize () const {
    return fractionalScale > 0 ? scaledSize (size, fractionalScale) : size * scale;
}

glm::ivec2 WaylandOutputViewport::scaledSize (const glm::ivec2 size, const int scale120) {
    return (size * scale120 + 60) / 120;
}

void WaylandOutputViewport::showPixels (const DrawPixels& draw) {
    const glm::ivec2 pixels = this->pixelSize ();
    const int width = pixels.x;
    const int height = pixels.y;
    const size_t bytes = static_cast<size_t> (width) * height * sizeof (uint32_t);

    if (this->surface == nullptr || bytes == 0) {
	return;
    }

    const int fd = memfd_create ("lovely-picture", MFD_CLOEXEC);
    // allocated up front: running out of memory while drawing would kill the engine
    const int error = fd < 0 ? errno : posix_fallocate (fd, 0, static_cast<off_t> (bytes));
    void* memory = error == 0 ? mmap (nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;

    if (memory == MAP_FAILED) {
	const int reason = error == 0 ? errno : error;

	if (fd >= 0) {
	    close (fd);
	}

	sLog.exception ("no shared memory for a ", width, "x", height, " screen: ", std::strerror (reason));
    }

    try {
	draw ({ static_cast<uint32_t*> (memory), bytes / sizeof (uint32_t) }, width, height);
    } catch (...) {
	munmap (memory, bytes);
	close (fd);
	throw;
    }

    munmap (memory, bytes);
    wl_shm_pool* pool = wl_shm_create_pool (m_driver->getWaylandContext ()->shm, fd, static_cast<int32_t> (bytes));
    wl_buffer* buffer = wl_shm_pool_create_buffer (
	pool, 0, width, height, width * static_cast<int> (sizeof (uint32_t)), WL_SHM_FORMAT_XRGB8888
    );
    wl_shm_pool_destroy (pool);
    close (fd);
    wl_buffer_add_listener (buffer, &pixelsListener, nullptr);

    this->m_covered = true;

    // before the commit: EGL may have tied the surface to a kind of buffer this isn't
    this->teardownEGL ();

    if (this->frameCallback) {
	wl_callback_destroy (this->frameCallback);
	this->frameCallback = nullptr;
    }

    wl_surface_attach (this->surface, buffer, 0, 0);

    if (!this->surfaceViewport) {
	wl_surface_set_buffer_scale (this->surface, this->scale);
    }

    wl_surface_damage_buffer (this->surface, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_commit (this->surface);
    wl_display_flush (m_driver->getWaylandContext ()->display);
}

void WaylandOutputViewport::resize () {
    const glm::ivec2 pixels = this->pixelSize ();
    this->viewport = { 0, 0, pixels.x, pixels.y };

    if (this->surfaceViewport && this->size.x > 0 && this->size.y > 0) {
	wp_viewport_set_destination (this->surfaceViewport, this->size.x, this->size.y);
    }

    // compositors also repeat the size a screen already has, when another one changes
    if (const glm::ivec4 layout { this->size, pixels }; layout != this->m_layout) {
	this->m_layout = layout;
	this->framePending = true;
	this->callbackInitialized = false;
    }

    if (this->eglWindow) {
	wl_egl_window_resize (this->eglWindow, pixels.x, pixels.y, 0, 0);
    }

    this->getDriver ()->getOutput ().reset ();
}
