#pragma once

#include "PictureFile.h"

namespace WallpaperEngine::Data::Assets {
/**
 * The part of PictureFile that needs FFmpeg, or librsvg. It lives in lwe-picture.so, which is loaded while a
 * decoder exists and unloaded with the last one, so a still picture on screen holds none of it
 */
class PictureDecoder {
public:
    virtual ~PictureDecoder () = default;

    /** Whether FFmpeg finds a video in the file, by its content and without its name. */
    virtual bool isVideo (const std::filesystem::path& path) const = 0;
    /** decodes the first frame unless it has too many pixels; empty on success, else why not */
    virtual std::string load (const std::filesystem::path& path, int64_t maxPixels) = 0;

    /** the rest needs a loaded picture; see PictureFile */
    virtual std::vector<uint32_t> draw (const PictureFile::Part& part, int width, int height) const = 0;
    virtual void advance () = 0;
    [[nodiscard]] virtual double frameTime () const = 0;

    int width = 0;
    int height = 0;
    bool animated = false;
    bool scalable = false;
    bool hasAlpha = false;
};

/** Loads lwe-picture.so if no other decoder has */
std::shared_ptr<PictureDecoder> createPictureDecoder ();
} // namespace WallpaperEngine::Data::Assets
