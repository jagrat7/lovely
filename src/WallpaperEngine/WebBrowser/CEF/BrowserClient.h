#pragma once

#include "include/cef_client.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_request_handler.h"

#include <filesystem>
#include <map>
#include <mutex>
#include <string>

namespace WallpaperEngine::WebBrowser::CEF {
// *************************************************************************
//! \brief Provide access to browser-instance-specific callbacks. A single
//! CefClient instance can be shared among any number of browsers.
// *************************************************************************
class BrowserClient : public CefClient,
		      public CefLoadHandler,
		      public CefLifeSpanHandler,
		      public CefRequestHandler,
		      public CefResourceRequestHandler {
public:
    explicit BrowserClient (CefRefPtr<CefRenderHandler> ptr);

    [[nodiscard]] CefRefPtr<CefRenderHandler> GetRenderHandler () override;
    [[nodiscard]] CefRefPtr<CefLoadHandler> GetLoadHandler () override;
    [[nodiscard]] CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler () override { return this; }

    void OnAfterCreated (CefRefPtr<CefBrowser> browser) override { s_openBrowsers++; }
    void OnBeforeClose (CefRefPtr<CefBrowser> browser) override { s_openBrowsers--; }

    /** How many browsers have not finished closing, all on CEF's UI thread; CefShutdown has to wait for them */
    [[nodiscard]] static int openBrowsers () { return s_openBrowsers; }
    [[nodiscard]] CefRefPtr<CefRequestHandler> GetRequestHandler () override;
    CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request, bool isNavigation,
	bool isDownload, const CefString& initiator, bool& disableDefaultHandling
    ) override;
    CefRefPtr<CefResourceHandler> GetResourceHandler (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> request
    ) override;

    /**
     * Lets the page load the file or folder the user picked for a setting, by a `file:` URL, in
     * place of the one picked before. It can load nothing else from the disk.
     *
     * @param path URL-encoded and without its first slash, as the page gets it; empty for none
     */
    void allowFile (const std::string& setting, const std::string& path, bool folder);

    void OnLoadEnd (CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) override;
    void OnLoadError (
	CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, ErrorCode errorCode, const CefString& errorText,
	const CefString& failedUrl
    ) override;

    /**
     * True only when the AUTHORED page loaded. See m_loadFailed for why this is not simply
     * "OnLoadEnd fired".
     */
    [[nodiscard]] bool isPageLoaded () const { return m_pageLoaded; }

    [[nodiscard]] bool didLoadFail () const { return m_loadFailed; }
    [[nodiscard]] int loadErrorCode () const { return m_loadErrorCode; }
    [[nodiscard]] const std::string& loadErrorText () const { return m_loadErrorText; }
    [[nodiscard]] const std::string& failedUrl () const { return m_failedUrl; }

    CefRefPtr<CefRenderHandler> m_renderHandler = nullptr;

private:
    /** shared by both callbacks; the FIRST verdict for the main frame is the one that sticks */
    void recordFailure (int errorCode, const std::string& errorText, const std::string& failedUrl);

    static inline int s_openBrowsers = 0;

    [[nodiscard]] bool isAllowed (const std::filesystem::path& file);

    /** What the user picked, by setting; CEF asks for files on another thread than settings arrive on */
    struct Picked {
	std::filesystem::path path;
	/** Everything in it too */
	bool folder;
    };
    std::map<std::string, Picked> m_allowed;
    std::mutex m_allowedMutex;

    bool m_pageLoaded = false;

    bool m_loadFailed = false;
    int m_loadErrorCode = 0;
    std::string m_loadErrorText;
    std::string m_failedUrl;

    IMPLEMENT_REFCOUNTING (BrowserClient);
};
} // namespace WallpaperEngine::WebBrowser::CEF
