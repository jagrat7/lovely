#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/**
 * What the engine reads itself from picture files: the type, the size, the way up, and the
 * frames of an animated WebP, which older FFmpeg can't split. FFmpeg decodes the pixels.
 */
namespace WallpaperEngine::Data::Parsers::PictureParser {
using Bytes = std::span<const uint8_t>;

enum class PictureType { Jpeg, Png, Bmp, Gif, WebP };

/** The type by the file's first bytes, none when it isn't a picture this engine reads. */
std::optional<PictureType> pictureType (Bytes file);

struct PictureHeader {
    /** Zero when the header doesn't say; the decoder decides then. */
    uint32_t width = 0;
    uint32_t height = 0;
    /** The EXIF orientation, 1 to 8. */
    int orientation = 1;
    /** False for a JPEG without an end, which decodes to a half grey picture. */
    bool complete = true;
};

PictureHeader pictureHeader (Bytes file, PictureType type);

/** One frame of an animated WebP and how it goes onto the picture. */
struct WebPFrame {
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t milliseconds = 0;
    /** Drawn over what is there, else replaces it. */
    bool blend = true;
    /** Cleared to the background before the next frame. */
    bool dispose = false;
    Bytes data;
};

/** The frames in order, pointing into `file`; empty for a still picture. */
std::vector<WebPFrame> webpFrames (Bytes file);

/** The frame as a still WebP file of its own. */
std::vector<uint8_t> webpFrameFile (const WebPFrame& frame);
} // namespace WallpaperEngine::Data::Parsers::PictureParser
