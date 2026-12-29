#include "BrowserClient.h"
#include "MimeTypes.h"

#include "include/cef_parser.h"
#include "include/wrapper/cef_stream_resource_handler.h"

#include <algorithm>

using namespace WallpaperEngine::WebBrowser::CEF;

namespace {
/**
 * Chromium's own network-error document. It is served in place of the page, in the same
 * frame, and it ends with a perfectly ordinary OnLoadEnd - which is exactly why the URL has
 * to be inspected rather than trusted.
 */
constexpr const char* ERROR_PAGE_SCHEME = "chrome-error:";

std::filesystem::path decodePath (const std::string& encoded) {
    const auto rules = static_cast<cef_uri_unescape_rule_t> (
	UU_SPACES | UU_PATH_SEPARATORS | UU_URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS
    );
    const std::string path = CefURIDecode (encoded, true, rules).ToString ();
    // one slash, however many the page put between `file:` and the path
    const auto normal
	= std::filesystem::path ("/" + path.substr (std::min (path.find_first_not_of ('/'), path.size ())))
	      .lexically_normal ();
    // a folder reads the same with or without a slash at its end
    return normal.has_filename () ? normal : normal.parent_path ();
}
} // namespace

BrowserClient::BrowserClient (CefRefPtr<CefRenderHandler> ptr) : m_renderHandler (std::move (ptr)) { }

CefRefPtr<CefRenderHandler> BrowserClient::GetRenderHandler () { return m_renderHandler; }

CefRefPtr<CefLoadHandler> BrowserClient::GetLoadHandler () { return this; }

CefRefPtr<CefRequestHandler> BrowserClient::GetRequestHandler () { return this; }

CefRefPtr<CefResourceRequestHandler> BrowserClient::GetResourceRequestHandler (
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request, const bool isNavigation, bool,
    const CefString&, bool&
) {
    return !isNavigation && request->GetURL ().ToString ().starts_with ("file:") ? this : nullptr;
}

CefRefPtr<CefResourceHandler>
BrowserClient::GetResourceHandler (CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request) {
    CefURLParts parts;

    if (!CefParseURL (request->GetURL (), parts)) {
	return nullptr;
    }

    const auto file = decodePath (CefString (&parts.path));
    std::error_code error;

    if (!this->isAllowed (file) || !std::filesystem::is_regular_file (file, error)) {
	return nullptr;
    }

    const char* mime = MimeTypes::getType (file.c_str ());
    const auto stream = CefStreamReader::CreateForFile (file.string ());

    return stream != nullptr
	? new CefStreamResourceHandler (mime != nullptr ? mime : "application/octet-stream", stream)
	: nullptr;
}

void BrowserClient::allowFile (const std::string& setting, const std::string& path, const bool folder) {
    const std::lock_guard lock (this->m_allowedMutex);

    if (path.empty ()) {
	this->m_allowed.erase (setting);
    } else {
	this->m_allowed.insert_or_assign (setting, Picked { .path = decodePath (path), .folder = folder });
    }
}

bool BrowserClient::isAllowed (const std::filesystem::path& file) {
    const std::lock_guard lock (this->m_allowedMutex);

    return std::ranges::any_of (this->m_allowed, [&file] (const auto& entry) {
	const auto& [path, folder] = entry.second;
	return folder ? std::ranges::mismatch (path, file).in1 == path.end () : path == file;
    });
}

void BrowserClient::recordFailure (const int errorCode, const std::string& errorText, const std::string& failedUrl) {
    if (m_loadFailed) {
	return;
    }

    m_loadFailed = true;
    m_loadErrorCode = errorCode;
    m_loadErrorText = errorText;
    m_failedUrl = failedUrl;
    // a failure can arrive after a previous success on the same instance (a navigation that
    // went wrong); the instance is not loaded any more either way
    m_pageLoaded = false;
}

void BrowserClient::OnLoadEnd (CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const int httpStatusCode) {
    if (!frame->IsMain ()) {
	return;
    }

    const std::string url = frame->GetURL ().ToString ();

    if (url.rfind (ERROR_PAGE_SCHEME, 0) == 0) {
	// OnLoadError normally arrives first and has the real reason; this branch is the
	// backstop for an error document committed without one
	recordFailure (0, "the main frame committed Chromium's error page", url);
	return;
    }

    // Custom-scheme responses carry whatever status WPSchemeHandler set (200 today), and a
    // successful load of a 404 body is still not the wallpaper. 0 means "no HTTP status",
    // which is the normal answer for a data: URL and for some custom-scheme responses, so it
    // is explicitly NOT treated as a failure.
    if (httpStatusCode != 0 && (httpStatusCode < 200 || httpStatusCode >= 400)) {
	recordFailure (
	    httpStatusCode, "the main frame loaded with HTTP status " + std::to_string (httpStatusCode), url
	);
	return;
    }

    if (m_loadFailed) {
	return;
    }

    m_pageLoaded = true;
}

void BrowserClient::OnLoadError (
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const ErrorCode errorCode, const CefString& errorText,
    const CefString& failedUrl
) {
    if (!frame->IsMain ()) {
	return;
    }

    // ERR_ABORTED is what a navigation that was replaced or canceled reports; it is not a
    // wallpaper that failed to load, and treating it as one would make a normal in-page
    // navigation look like a dead instance.
    if (errorCode == ERR_ABORTED) {
	return;
    }

    recordFailure (static_cast<int> (errorCode), errorText.ToString (), failedUrl.ToString ());
}
