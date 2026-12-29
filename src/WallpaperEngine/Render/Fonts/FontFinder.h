#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

/** Which font to draw with, when a wallpaper asks for one of Windows' or for one that can't be read */
namespace WallpaperEngine::Render::Fonts {
struct FontStyle {
    bool mono = false;
    bool serif = false;
    bool bold = false;
    bool italic = false;
};

/** What a scene's font reference asks for: "systemfont_arial", or the path of a file that is missing */
struct FontRequest {
    /** The families to look for, the best first */
    std::vector<std::string> families;
    FontStyle style;
};

struct FontFile {
    std::string path;
    int index = 0;
    std::string family;
};

[[nodiscard]] FontRequest parseFontReference (const std::string& reference);

/**
 * The first of the request's families that is installed, or else what fontconfig finds closest in the same style.
 * Nothing when the system has no fonts or no fontconfig. Answers are kept for as long as the engine runs.
 */
[[nodiscard]] std::optional<FontFile> findFont (const FontRequest& request);
/** An installed font that can draw a character, in the same style if there is one. Never one of colour pictures. */
[[nodiscard]] std::optional<FontFile> findFontWith (char32_t character, const FontStyle& style);

/** A font that is always there */
[[nodiscard]] std::span<const unsigned char> builtInFont ();
} // namespace WallpaperEngine::Render::Fonts
