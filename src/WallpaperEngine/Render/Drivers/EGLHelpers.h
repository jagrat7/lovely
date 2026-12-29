#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <fcntl.h>
#include <mpv/render_gl.h>
#include <string>

namespace WallpaperEngine::Render::Drivers {
inline bool hasEGLExtension (const char* extensions, const char* name) {
    if (extensions == nullptr) {
	return false;
    }

    const std::string list = std::string (" ") + extensions + " ";
    return list.find (std::string (" ") + name + " ") != std::string::npos;
}

/**
 * Has mpv decode on the card that draws on this EGL display, none if that is the CPU. mpv only borrows the render
 * node opened here, so the driver closes it, once every video is gone.
 */
inline mpv_render_param mpvDrmDisplay (EGLDisplay display, mpv_opengl_drm_params_v2& drm) {
    if (drm.render_fd < 0) {
	const auto queryDisplay
	    = reinterpret_cast<PFNEGLQUERYDISPLAYATTRIBEXTPROC> (eglGetProcAddress ("eglQueryDisplayAttribEXT"));
	const auto queryDevice
	    = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC> (eglGetProcAddress ("eglQueryDeviceStringEXT"));
	EGLAttrib device;
	if (!queryDisplay || !queryDevice || !queryDisplay (display, EGL_DEVICE_EXT, &device)) {
	    return {};
	}
	const auto gpu = reinterpret_cast<EGLDeviceEXT> (device);
	if (!hasEGLExtension (queryDevice (gpu, EGL_EXTENSIONS), "EGL_EXT_device_drm_render_node")) {
	    return {};
	}
	const char* node = queryDevice (gpu, EGL_DRM_RENDER_NODE_FILE_EXT);
	if (!node || (drm.render_fd = open (node, O_RDWR | O_CLOEXEC)) < 0) {
	    return {};
	}
    }
    return { MPV_RENDER_PARAM_DRM_DISPLAY_V2, &drm };
}
} // namespace WallpaperEngine::Render::Drivers
