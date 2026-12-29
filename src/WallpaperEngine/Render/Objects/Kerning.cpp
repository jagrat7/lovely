#include "Kerning.h"

#include <cmath>
#include <iterator>

#include <hb-ft.h>
#include <hb.h>

using namespace WallpaperEngine::Render::Objects;

Kerning::Kerning (const FT_Face face) : m_font (hb_ft_font_create_referenced (face)), m_buffer (hb_buffer_create ()) { }

Kerning::~Kerning () {
    hb_buffer_destroy (m_buffer);
    hb_font_destroy (m_font);
}

void Kerning::resized () {
    hb_ft_font_changed (m_font);
    m_known.clear ();
}

int Kerning::advance (const char32_t before, const char32_t after, const bool kerned) const {
    const uint32_t pair[] = { before, after };
    hb_buffer_clear_contents (m_buffer);
    hb_buffer_add_utf32 (m_buffer, pair, 2, 0, 2);
    hb_buffer_guess_segment_properties (m_buffer);
    // Characters are placed one by one, so none may join into another glyph
    const hb_feature_t features[] = {
	{ HB_TAG ('k', 'e', 'r', 'n'), kerned, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
	{ HB_TAG ('l', 'i', 'g', 'a'), 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
	{ HB_TAG ('c', 'l', 'i', 'g'), 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
    };
    hb_shape (m_font, m_buffer, features, std::size (features));
    unsigned int count = 0;
    const auto* positions = hb_buffer_get_glyph_positions (m_buffer, &count);
    int total = 0;
    for (unsigned int i = 0; i < count; i++) {
	total += positions[i].x_advance;
    }
    return total;
}

float Kerning::between (const char32_t before, const char32_t after) {
    if (before == 0) {
	return 0.0f;
    }
    const uint64_t key = static_cast<uint64_t> (before) << 32 | after;
    const auto [known, isNew] = m_known.try_emplace (key, 0.0f);
    if (isNew) {
	// In 26.6 fixed point, like FreeType's metrics
	const int difference = this->advance (before, after, true) - this->advance (before, after, false);
	known->second = std::round (static_cast<float> (difference) / 64.0f);
    }
    return known->second;
}
