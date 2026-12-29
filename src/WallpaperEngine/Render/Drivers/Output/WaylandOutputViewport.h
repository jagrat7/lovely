#pragma once

#ifdef ENABLE_WAYLAND

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glew.h>
#include <chrono>
#include <optional>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wayland-egl.h>

#include "../WaylandOpenGLDriver.h"
#include "OutputViewport.h"
#include <WallpaperEngine/Input/MouseInput.h>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;
struct zxdg_output_v1;
struct zxdg_output_manager_v1;
struct wp_viewport;
struct wp_fractional_scale_v1;

namespace WallpaperEngine::Render::Drivers {
class WaylandOpenGLDriver;

namespace Output {
    class OutputViewport;

    class WaylandOutputViewport final : public OutputViewport {
    public:
	WaylandOutputViewport (
	    WaylandOpenGLDriver* driver, uint32_t waylandName, uint32_t version, struct wl_registry* registry
	);

	/**
	 * @return The wayland driver
	 */
	WaylandOpenGLDriver* getDriver () const;

	wl_output* output = nullptr;
	glm::ivec2 size = {};
	glm::ivec2 position = {};
	uint32_t waylandName;
	int scale = 1;
	/** the surface's exact scale in 120ths, 0 until the compositor sends one */
	int fractionalScale = 0;
	bool initialized = false;
	bool rendering = false;
	/** a frame callback arrived; the dispatch loop renders this viewport ONCE per pass */
	bool framePending = false;

	wl_egl_window* eglWindow = nullptr;
	EGLSurface eglSurface = nullptr;
	wl_surface* surface = nullptr;
	zwlr_layer_surface_v1* layerSurface = nullptr;
	wl_callback* frameCallback = nullptr;
	/** in logical units, so a scale change leaves it valid */
	glm::dvec2 mousePos = { 0, 0 };
	WallpaperEngine::Input::MouseClickStatus leftClick = WallpaperEngine::Input::MouseClickStatus::Released;
	WallpaperEngine::Input::MouseClickStatus rightClick = WallpaperEngine::Input::MouseClickStatus::Released;
	wl_cursor_theme* cursorTheme = nullptr;
	wl_cursor* pointer = nullptr;
	wl_surface* cursorSurface = nullptr;
	bool callbackInitialized = false;
	/** eglSwapInterval(0) applied to this surface (see makeCurrent) */
	bool swapIntervalConfigured = false;
	bool hasXdgLogicalPosition = false;
	zxdg_output_v1* xdgOutput = nullptr;
	/** both null when the compositor lacks either protocol: whole-number buffer scales then */
	wp_viewport* surfaceViewport = nullptr;
	wp_fractional_scale_v1* fractionalScaleObject = nullptr;

	void setupLS ();
	void setupXdgOutput (zxdg_output_manager_v1* manager);
	void teardownSurfaces ();
	/** the OpenGL half of teardownSurfaces; the output keeps showing what it shows */
	void teardownEGL ();

	/**
	 * Activates output's context for drawing
	 */
	void makeCurrent () override;

	/**
	 * Swaps buffers to present data on the viewport
	 */
	void swapOutput () override;

	/**
	 * Shows the pixels through shared memory, which is freed as soon as the compositor has them
	 */
	void showPixels (const DrawPixels& draw) override;

	[[nodiscard]] bool covered () const override { return this->m_covered; }
	bool waitsForPicture () override;

	/**
	 * @return How many of the screen's pixels one logical unit covers
	 */
	[[nodiscard]] double pixelScale () const;

	/**
	 * @return The size to draw at, in the screen's pixels
	 */
	[[nodiscard]] glm::ivec2 pixelSize () const;

	/**
	 * @return The size at a scale in 120ths, with halves rounded away from zero as fractional-scale-v1 asks
	 */
	[[nodiscard]] static glm::ivec2 scaledSize (glm::ivec2 size, int scale120);

	/**
	 * Fits the drawn buffer to the current size and scale
	 */
	void resize ();

    private:
	void setupEGL ();

	/** logical size and size in pixels at the last resize that asked for a new frame */
	glm::ivec4 m_layout = {};
	/** the surface has had a buffer, so it hides what is behind it */
	bool m_covered = false;
	/** when the new surface was first left without one */
	std::optional<std::chrono::steady_clock::time_point> m_waitingSince;
	WaylandOpenGLDriver* m_driver = nullptr;
    };
} // namespace Output
} // namespace WallpaperEngine::Render::Drivers
#endif /* ENABLE_WAYLAND */
