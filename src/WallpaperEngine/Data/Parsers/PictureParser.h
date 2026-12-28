#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/**
 * What the engine reads itself from picture files: the type, the size, the way up, the frames of an
 * animated WebP and the parts of an AVIF, which older FFmpeg can't split. FFmpeg decodes the pixels.
 */
namespace WallpaperEngine::Data::Parsers::PictureParser {
using Bytes = std::span<const uint8_t>;

enum class PictureType { Jpeg, Png, Bmp, Gif, WebP, Avif, JpegXl, Svg };

/** How much of a file pictureType needs: an SVG can start with a long comment. */
constexpr size_t TYPE_BYTES = 4096;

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

/** A picture inside an AVIF: AV1 tiles of one size, from left to right and top to bottom. */
struct AvifPicture {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t columns = 1;
    /** Empty when the file has no such picture, or a broken one. */
    std::vector<std::vector<uint8_t>> tiles;
};

struct Avif {
    AvifPicture color;
    /** How solid the picture is, white for solid. */
    std::optional<AvifPicture> alpha;
    /** As in EXIF, 1 to 8, but from the AVIF's own turn and mirror. */
    int orientation = 1;
};

Avif readAvif (Bytes file);
} // namespace WallpaperEngine::Data::Parsers::PictureParser
