#pragma once

#include "CoverColors.h"

#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

namespace WallpaperEngine::Media {
/** The picture of the song that plays */
struct Cover {
    int width = 0;
    int height = 0;
    /** Bytes in red, green, blue, alpha order, the top row first */
    std::vector<uint8_t> pixels;
    CoverColors colors;
};

/**
 * Reads the picture an MPRIS player gives as mpris:artUrl: a file, or an address on the web such as Spotify's. Takes as
 * long as the web does, so it is not for the thread that draws. Null when there is none, with a line in the log.
 */
std::shared_ptr<const Cover> loadCover (const std::string& url, const std::stop_token& stop = {});

/** Saves what a web or data address holds; throws when it can't. Lives in lwe-picture.so, beside FFmpeg */
void fetch (const std::string& url, const std::filesystem::path& to, const std::stop_token& stop);
} // namespace WallpaperEngine::Media
