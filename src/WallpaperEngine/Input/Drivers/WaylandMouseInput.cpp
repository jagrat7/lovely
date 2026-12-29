#include "WaylandMouseInput.h"
#include "WallpaperEngine/Render/Drivers/WaylandOpenGLDriver.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <glm/common.hpp>
#include <regex>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

using namespace WallpaperEngine::Input::Drivers;

WaylandMouseInput::WaylandMouseInput (const WallpaperEngine::Render::Drivers::WaylandOpenGLDriver& driver) :
    m_waylandDriver (driver) { }

void WaylandMouseInput::update () {
    if (!this->m_waylandDriver.getApp ().getContext ().settings.mouse.enabled) {
	this->m_hyprlandCursor.reset ();
	return;
    }

    const auto now = std::chrono::steady_clock::now ();
    if (now - this->m_lastHyprlandQuery < std::chrono::milliseconds (16)) {
	return;
    }
    this->m_lastHyprlandQuery = now;

    this->m_hyprlandCursor = this->queryHyprlandCursorPosition ();
}

const WallpaperEngine::Render::Drivers::Output::WaylandOutputViewport*
WaylandMouseInput::getHyprlandOutputViewport () const {
    if (!this->m_hyprlandCursor) {
	return nullptr;
    }

    for (const auto* viewport : this->m_waylandDriver.m_screens) {
	if (!viewport || !viewport->rendering || viewport->size.x <= 0 || viewport->size.y <= 0) {
	    continue;
	}

	const double localX = this->m_hyprlandCursor->x - viewport->globalPosition.x;
	const double localY = this->m_hyprlandCursor->y - viewport->globalPosition.y;
	if (localX < 0.0 || localY < 0.0 || localX > viewport->size.x || localY > viewport->size.y) {
	    continue;
	}

	return viewport;
    }

    return nullptr;
}

glm::dvec2 WaylandMouseInput::position () const {
    if (const auto* viewport = this->getHyprlandOutputViewport ()) {
	return *this->m_hyprlandCursor * viewport->pixelScale ();
    }
    const auto* viewport = this->getActiveOutputViewport ();

    if (!viewport) {
	return { 0, 0 };
    }

    const glm::dvec2 origin = glm::dvec2 (viewport->globalPosition) * viewport->pixelScale ();
    const glm::dvec2 center = origin + glm::dvec2 (viewport->pixelSize ()) / 2.0;

    if (!this->m_waylandDriver.getApp ().getContext ().settings.mouse.enabled) {
	return center;
    }

    // No IPC data (non-Hyprland): freeze at the last hover position, Windows-like
    if (viewport == m_waylandDriver.viewportInFocus || viewport->mousePos.x != 0 || viewport->mousePos.y != 0) {
	return origin + viewport->mousePos * viewport->pixelScale ();
    }

    return center;
}

glm::dvec2 WaylandMouseInput::normalized () const {
    return this->resolveNormalized ().value_or (glm::dvec2 { 0.5, 0.5 });
}

bool WaylandMouseInput::hasPointer () const { return this->resolveNormalized ().has_value (); }

std::optional<glm::dvec2> WaylandMouseInput::resolveNormalized () const {
    // the mouse being off is an UNKNOWN pointer, not a centered one: nothing should be
    // pushed to a page on behalf of a pointer the user has switched off
    if (!this->m_waylandDriver.getApp ().getContext ().settings.mouse.enabled) {
	return std::nullopt;
    }
    if (const auto* viewport = this->getHyprlandOutputViewport ()) {
	const auto local = *this->m_hyprlandCursor - glm::dvec2 (viewport->globalPosition);
	return glm::clamp (local / glm::dvec2 (viewport->size), 0.0, 1.0);
    }

    if (m_waylandDriver.viewportInFocus && m_waylandDriver.viewportInFocus->rendering) {
	const auto* vp = m_waylandDriver.viewportInFocus;
	if (vp->size.x > 0 && vp->size.y > 0) {
	    return glm::clamp (vp->mousePos / glm::dvec2 (vp->size), 0.0, 1.0);
	}
    }

    return std::nullopt;
}

WallpaperEngine::Input::MouseClickStatus WaylandMouseInput::leftClick () const {
    if (this->m_waylandDriver.viewportInFocus) {
	return this->m_waylandDriver.viewportInFocus->leftClick;
    }

    return MouseClickStatus::Released;
}

const WallpaperEngine::Render::Drivers::Output::WaylandOutputViewport*
WaylandMouseInput::getActiveOutputViewport () const {
    if (this->m_waylandDriver.viewportInFocus && this->m_waylandDriver.viewportInFocus->rendering) {
	return this->m_waylandDriver.viewportInFocus;
    }

    for (const auto* viewport : this->m_waylandDriver.m_screens) {
	if (viewport && viewport->rendering) {
	    return viewport;
	}
    }

    return nullptr;
}

std::optional<glm::dvec2> WaylandMouseInput::queryHyprlandCursorPosition () const {
    const char* signature = std::getenv ("HYPRLAND_INSTANCE_SIGNATURE");
    const char* runtime = std::getenv ("XDG_RUNTIME_DIR");
    if (!signature || !runtime) {
	return std::nullopt;
    }

    const std::string socketPath = std::string (runtime) + "/hypr/" + signature + "/.socket.sock";

    int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
	return std::nullopt;
    }

    timeval timeout {};
    timeout.tv_usec = 50000;
    if (setsockopt (fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof (timeout)) != 0
	|| setsockopt (fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof (timeout)) != 0) {
	close (fd);
	return std::nullopt;
    }

    sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    if (socketPath.size () >= sizeof (addr.sun_path)) {
	close (fd);
	return std::nullopt;
    }
    std::strncpy (addr.sun_path, socketPath.c_str (), sizeof (addr.sun_path) - 1);

    if (connect (fd, reinterpret_cast<sockaddr*> (&addr), sizeof (addr)) != 0) {
	close (fd);
	return std::nullopt;
    }

    constexpr const char* request = "j/cursorpos";
    if (send (fd, request, std::strlen (request), MSG_NOSIGNAL) < 0) {
	close (fd);
	return std::nullopt;
    }
    shutdown (fd, SHUT_WR);

    std::string response;
    char buffer[256];
    ssize_t readBytes = 0;
    while ((readBytes = recv (fd, buffer, sizeof (buffer), 0)) > 0) {
	response.append (buffer, static_cast<std::size_t> (readBytes));
    }
    close (fd);

    static const std::regex xRegex (R"("x"\s*:\s*(-?\d+(?:\.\d+)?))");
    static const std::regex yRegex (R"("y"\s*:\s*(-?\d+(?:\.\d+)?))");
    std::smatch xMatch;
    std::smatch yMatch;
    if (!std::regex_search (response, xMatch, xRegex) || !std::regex_search (response, yMatch, yRegex)) {
	return std::nullopt;
    }

    try {
	return glm::dvec2 { std::stod (xMatch[1].str ()), std::stod (yMatch[1].str ()) };
    } catch (const std::exception&) {
	return std::nullopt;
    }
}

WallpaperEngine::Input::MouseClickStatus WaylandMouseInput::rightClick () const {
    if (this->m_waylandDriver.viewportInFocus) {
	return this->m_waylandDriver.viewportInFocus->rightClick;
    }

    return MouseClickStatus::Released;
}
