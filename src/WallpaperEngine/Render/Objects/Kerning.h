#pragma once

#include <cstdint>
#include <unordered_map>

typedef struct FT_FaceRec_* FT_Face;
struct hb_font_t;
struct hb_buffer_t;

namespace WallpaperEngine::Render::Objects {
/** The space a font takes out or puts in between two characters, which Wallpaper Engine 2.9 gets from HarfBuzz */
class Kerning {
public:
    explicit Kerning (FT_Face face);
    ~Kerning ();
    Kerning (const Kerning&) = delete;
    Kerning& operator= (const Kerning&) = delete;

    /** Pixels the pen moves on between them, at the size the face has now. 0 without a character before */
    [[nodiscard]] float between (char32_t before, char32_t after);
    /** The face has another size */
    void resized ();

private:
    [[nodiscard]] int advance (char32_t before, char32_t after, bool kerned) const;

    hb_font_t* m_font;
    hb_buffer_t* m_buffer;
    std::unordered_map<uint64_t, float> m_known = {};
};
} // namespace WallpaperEngine::Render::Objects
