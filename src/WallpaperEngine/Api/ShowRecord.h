#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace WallpaperEngine::Api {
// What the daemon remembers about the wallpaper on screen, as plain data with no application
// or GL dependency so a unit test can build it.

/** The show on screen: the wallpaper id or the path of a file, the client's UI id, and the args it was shown with. */
struct ShowRecord {
    std::string id;
    /** set instead of the id for a `show` by path */
    std::string path;
    std::string uiId;
    nlohmann::json args = nlohmann::json::object ();
};

/** 0xRRGGBB */
using Color = uint32_t;

/** The color written as #rrggbb, none for any other text */
std::optional<Color> colorFromHex (const std::string& text);
std::string colorToHex (Color color);

/** The wallpaper layer of the fit window, from the show's fit arg or set-fit. */
struct Fit {
    float zoom = 1.0f;
    float panX = 0.0f;
    float panY = 0.0f;

    bool operator== (const Fit&) const = default;
};

nlohmann::json toJson (const ShowRecord& record);
/** A record from a state file: {id, path, ui_id, args}, or a bare show-args object; an old res word
 *  in the args loads as the two clamp numbers. */
ShowRecord showRecordFromJson (const nlohmann::json& j);
/** a fit from a state-file or show-arg object: missing keys default, bad types default, values clamp */
Fit fitFromJson (const nlohmann::json& j);
nlohmann::json toJson (const Fit& fit);
} // namespace WallpaperEngine::Api
