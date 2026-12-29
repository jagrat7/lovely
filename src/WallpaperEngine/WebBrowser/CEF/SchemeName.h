#pragma once

#include <format>
#include <string>

#define WPENGINE_SCHEME "wp"

namespace WallpaperEngine::WebBrowser::CEF {
[[nodiscard]] inline std::string generateSchemeName (const std::string& workshopId) {
    return std::string (WPENGINE_SCHEME) + workshopId;
}

/**
 * The id a web wallpaper is served under: its workshop id, or its folder's name when it has none. A URL scheme
 * takes few characters and ignores case, so every other byte becomes a dash and its hex code
 */
[[nodiscard]] inline std::string schemeId (const std::string& name) {
    std::string id;

    for (const unsigned char byte : name) {
	if ((byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9')) {
	    id += static_cast<char> (byte);
	} else {
	    id += std::format ("-{:02x}", byte);
	}
    }

    return id;
}
} // namespace WallpaperEngine::WebBrowser::CEF
