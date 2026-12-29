#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

namespace WallpaperEngine::Data::Assets {
/**
 * An SVG, drawn by librsvg, which is only loaded when one is read. It never opens another file or
 * the network: librsvg refuses every address in an SVG that didn't come from one itself.
 */
class SvgPicture {
public:
    /** A part of the SVG, in its own units. */
    struct Part {
	double x;
	double y;
	double width;
	double height;
    };

    /** The error says why it can't be shown. */
    static std::expected<std::unique_ptr<SvgPicture>, std::string> read (std::span<const uint8_t> file);

    ~SvgPicture ();
    SvgPicture (const SvgPicture&) = delete;
    SvgPicture& operator= (const SvgPicture&) = delete;

    /** The size it was drawn for, which on a screen only gives its shape */
    [[nodiscard]] double width () const { return this->m_width; }
    [[nodiscard]] double height () const { return this->m_height; }

    /** Draws the part scaled to width x height over what `pixels` holds; throws when it can't be drawn. */
    void draw (const Part& part, std::span<uint32_t> pixels, int width, int height) const;

private:
    explicit SvgPicture (void* handle) : m_handle (handle) { }

    void* m_handle;
    double m_width = 0;
    double m_height = 0;
};
} // namespace WallpaperEngine::Data::Assets
