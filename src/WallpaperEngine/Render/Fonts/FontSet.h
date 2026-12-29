#pragma once

#include "FontFinder.h"
#include "WallpaperEngine/Assets/AssetLocator.h"

#include <ft2build.h>
#include <map>
#include <memory>
#include <vector>
#include FT_FREETYPE_H

namespace WallpaperEngine::Render::Fonts {
/**
 * The faces one text is drawn with: the font it asks for, and others for the characters that font lacks. Opening one
 * never leaves a text without a font.
 */
class FontSet {
public:
    struct Face {
	FT_Face face = nullptr;
	/** The size text has, and the one distance fields are made at */
	FT_Size text = nullptr;
	FT_Size field = nullptr;
	std::shared_ptr<const std::vector<uint8_t>> data;
    };

    /** @param fieldPixels The height of an em in the distance fields */
    FontSet (const Assets::AssetLocator& locator, const std::string& reference, int fieldSpread, int fieldPixels);
    ~FontSet ();
    FontSet (const FontSet&) = delete;
    FontSet& operator= (const FontSet&) = delete;

    /** False only when FreeType itself doesn't work */
    [[nodiscard]] bool ready () const { return !this->m_faces.empty (); }
    void setSize (float points, int dpi);
    /** The font the text asks for, whose measures space the lines */
    [[nodiscard]] const Face& main () const { return *this->m_faces.front (); }
    /** The font that draws a character: the main one, or another when that one lacks it */
    [[nodiscard]] const Face& faceFor (char32_t character);

    /** Reads a font the wallpaper ships; texts that name the same one share its bytes */
    static std::shared_ptr<const std::vector<uint8_t>>
    readFont (const Assets::AssetLocator& locator, const std::string& path);

private:
    bool openMain (const std::string& reference);
    bool openAsset (const std::string& path);
    bool openFile (const FontFile& file);
    bool openBuiltIn ();
    bool add (FT_Face face, std::shared_ptr<const std::vector<uint8_t>> data);
    [[nodiscard]] size_t findFaceFor (char32_t character);

    const Assets::AssetLocator& m_locator;
    FontStyle m_style;
    FT_Library m_library = nullptr;
    std::vector<std::unique_ptr<Face>> m_faces;
    /** the place in m_faces of the face for each character the main one lacks */
    std::map<char32_t, size_t> m_others;
    int m_fieldPixels;
    float m_points = 0.0f;
    int m_dpi = 0;
};
} // namespace WallpaperEngine::Render::Fonts
