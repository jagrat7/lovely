#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace WallpaperEngine::Data::Assets {
class PictureDecoder;

/**
 * A picture shown straight from its file: JPEG, PNG, BMP, GIF, WebP, AVIF, JPEG XL or SVG, still or
 * animated. Decoded on the CPU; positions and sizes are those of the picture the right way up.
 */
class PictureFile {
public:
    /** Room for a 200 megapixel photo; more would take gigabytes to decode. */
    static constexpr int64_t MAX_PIXELS = int64_t { 1 } << 28;

    /** A part of the picture, in its own pixels. */
    struct Part {
	int x;
	int y;
	int width;
	int height;
    };

    /**
     * Reads the file by its content, never by its name. Null for a video, which mpv plays;
     * the error says why a file can't be shown. One with more than maxPixels is refused before it is decoded.
     */
    static std::expected<std::shared_ptr<PictureFile>, std::string>
    open (const std::filesystem::path& path, int64_t maxPixels = MAX_PIXELS);

    [[nodiscard]] const std::filesystem::path& path () const { return this->m_path; }
    [[nodiscard]] int width () const { return this->m_width; }
    [[nodiscard]] int height () const { return this->m_height; }
    [[nodiscard]] bool animated () const { return this->m_animated; }
    /** Whether it has no pixels of its own and is drawn sharp at any size; its size then only gives its shape */
    [[nodiscard]] bool scalable () const { return this->m_scalable; }
    /** Whether any pixel can be see-through */
    [[nodiscard]] bool hasAlpha () const { return this->m_hasAlpha; }

    /**
     * The part of the picture scaled to width x height, one 0xAARRGGBB per pixel with premultiplied
     * colour (0xFFRRGGBB when opaque). Decodes again after dropPixels, and throws when the file
     * can't be read any more.
     */
    [[nodiscard]] std::vector<uint32_t> draw (const Part& part, int width, int height);

    /** Moves on to the next frame, or from the last one to the first. */
    void advance ();
    /** @return How long the frame on show stays, in seconds; only for an animated picture */
    [[nodiscard]] double frameTime () const;

    /** Frees the decoded picture; drawing it again reads the file again. */
    void dropPixels ();

private:
    PictureFile (std::filesystem::path path, int64_t maxPixels);
    /** decodes the first frame; empty on success, else why not */
    std::string load ();

    std::filesystem::path m_path;
    int64_t m_maxPixels;
    std::shared_ptr<PictureDecoder> m_decoder;
    int m_width = 0;
    int m_height = 0;
    bool m_animated = false;
    bool m_scalable = false;
    bool m_hasAlpha = false;
};
} // namespace WallpaperEngine::Data::Assets
