#include "RenderHandler.h"

#include "WallpaperEngine/WebHelper/Service/WebInstance.h"

#include <algorithm>

using namespace WallpaperEngine::WebBrowser::CEF;

RenderHandler::RenderHandler (WallpaperEngine::WebHelper::Service::WebInstance* instance) : m_instance (instance) { }

// Required by CEF
void RenderHandler::GetViewRect (CefRefPtr<CefBrowser> browser, CefRect& rect) {
    // CEF takes no empty rectangle, not even from a browser that is closing
    const int width = this->m_instance != nullptr ? std::max (1, this->m_instance->getWidth ()) : 1;
    const int height = this->m_instance != nullptr ? std::max (1, this->m_instance->getHeight ()) : 1;

    rect = CefRect (0, 0, width, height);
}

// Will be executed in CEF message loop
void RenderHandler::OnPaint (
    CefRefPtr<CefBrowser> browser, PaintElementType type, const RectList& dirtyRects, const void* buffer,
    const int width, const int height
) {
    if (this->m_instance != nullptr) {
	this->m_instance->onPaint (buffer, width, height);
    }
}
