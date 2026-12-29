#include "FontSet.h"

#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <set>
#include FT_MODULE_H
#include FT_SIZES_H

using namespace WallpaperEngine::Render::Fonts;

namespace {
/** Many texts of a scene share a font, and one line about it is enough */
void sayOnce (const std::string& line) {
    // a wallpaper can make up any number of names
    constexpr size_t MOST = 1000;
    static std::set<std::string> said;

    if (said.size () >= MOST) {
	said.clear ();
    }

    if (said.insert (line).second) {
	sLog.out (line);
    }
}
} // namespace

FontSet::FontSet (
    const Assets::AssetLocator& locator, const std::string& reference, const int fieldSpread, const int fieldPixels
) : m_locator (locator), m_fieldPixels (fieldPixels) {
    if (FT_Init_FreeType (&this->m_library) != 0) {
	this->m_library = nullptr;
	sLog.error ("Cannot draw text: FreeType did not start");
	return;
    }

    const FT_Int spread = fieldSpread;
    FT_Property_Set (this->m_library, "bsdf", "spread", &spread);

    if (!this->openMain (reference)) {
	sLog.error ("Cannot draw text: no font opens, not even the engine's own");
    }
}

FontSet::~FontSet () {
    for (const auto& face : this->m_faces) {
	FT_Done_Face (face->face);
    }

    if (this->m_library != nullptr) {
	FT_Done_FreeType (this->m_library);
    }
}

bool FontSet::openMain (const std::string& reference) {
    const auto request = parseFontReference (reference);
    const bool file = !reference.empty () && !reference.starts_with ("systemfont_");
    this->m_style = request.style;

    if (file && this->openAsset (reference)) {
	return true;
    }

    const std::string name = reference.empty () ? "a font" : "the font " + reference;

    if (const auto found = findFont (request); found.has_value () && this->openFile (*found)) {
	if (request.families.empty () || found->family != request.families.front ()) {
	    sayOnce ("Text asks for " + name + ", which is not here: using " + found->family);
	}
	return true;
    }

    // in every Wallpaper Engine installation
    for (const char* asset : { this->m_style.mono ? "fonts/RobotoMono-Regular.ttf" : "fonts/NotoSans-Regular.ttf",
			       "fonts/NotoSans-Regular.ttf" }) {
	if (this->openAsset (asset)) {
	    sayOnce ("Text asks for " + name + " and this system has no fonts: using Wallpaper Engine's " + asset);
	    return true;
	}
    }

    sayOnce ("Text asks for " + name + " and this system has no fonts: using the one in the engine");
    return this->openBuiltIn ();
}

bool FontSet::openBuiltIn () {
    const auto bytes = builtInFont ();
    FT_Face face = nullptr;
    return FT_New_Memory_Face (this->m_library, bytes.data (), static_cast<FT_Long> (bytes.size ()), 0, &face) == 0
	&& this->add (face, nullptr);
}

bool FontSet::openAsset (const std::string& path) {
    try {
	auto data = readFont (this->m_locator, path);
	FT_Face face = nullptr;

	if (FT_New_Memory_Face (this->m_library, data->data (), static_cast<FT_Long> (data->size ()), 0, &face) == 0) {
	    return this->add (face, std::move (data));
	}

	sayOnce ("The font " + path + " is broken");
    } catch (const std::exception&) {
	// not there: what is used instead gets a line of its own
    }

    return false;
}

bool FontSet::openFile (const FontFile& file) {
    FT_Face face = nullptr;
    return FT_New_Face (this->m_library, file.path.c_str (), file.index, &face) == 0 && this->add (face, nullptr);
}

bool FontSet::add (const FT_Face face, std::shared_ptr<const std::vector<uint8_t>> data) {
    auto added = std::make_unique<Face> ();
    added->face = face;
    added->text = face->size;
    added->data = std::move (data);

    if (FT_IS_SCALABLE (face) && FT_New_Size (face, &added->field) == 0) {
	FT_Activate_Size (added->field);
	FT_Set_Pixel_Sizes (face, 0, this->m_fieldPixels);
	FT_Activate_Size (added->text);
    }

    if (this->m_dpi > 0) {
	FT_Set_Char_Size (face, 0, static_cast<FT_F26Dot6> (this->m_points * 64.0f), this->m_dpi, this->m_dpi);
    }

    this->m_faces.push_back (std::move (added));
    return true;
}

void FontSet::setSize (const float points, const int dpi) {
    this->m_points = points;
    this->m_dpi = dpi;

    for (const auto& face : this->m_faces) {
	FT_Set_Char_Size (face->face, 0, static_cast<FT_F26Dot6> (points * 64.0f), dpi, dpi);
    }
}

const FontSet::Face& FontSet::faceFor (const char32_t character) {
    const auto& main = this->main ();

    // a font of symbols numbers its characters its own way
    if (character <= U' ' || main.face->charmap == nullptr || main.face->charmap->encoding != FT_ENCODING_UNICODE
	|| FT_Get_Char_Index (main.face, character) != 0) {
	return main;
    }

    const auto known = this->m_others.find (character);
    const size_t place
	= known != this->m_others.end () ? known->second : this->m_others[character] = this->findFaceFor (character);

    return *this->m_faces[place];
}

size_t FontSet::findFaceFor (const char32_t character) {
    const auto has = [character] (const auto& face) { return FT_Get_Char_Index (face->face, character) != 0; };

    // one opened for another character of the same script
    if (const auto open = std::ranges::find_if (this->m_faces, has); open != this->m_faces.end ()) {
	return static_cast<size_t> (open - this->m_faces.begin ());
    }

    const auto tried = [this, &has] (const bool opened) {
	if (opened && has (this->m_faces.back ())) {
	    return true;
	}
	if (opened) {
	    FT_Done_Face (this->m_faces.back ()->face);
	    this->m_faces.pop_back ();
	}
	return false;
    };

    // Wallpaper Engine takes emoji from this one too, when Windows has none
    const bool emoji = character >= 0x1F000;

    if (emoji && tried (this->openAsset ("fonts/TwemojiMozilla.ttf"))) {
	return this->m_faces.size () - 1;
    }

    if (const auto found = findFontWith (character, this->m_style);
	found.has_value () && tried (this->openFile (*found))) {
	return this->m_faces.size () - 1;
    }

    for (const char* asset : { "fonts/NotoSans-Regular.ttf", "fonts/TwemojiMozilla.ttf" }) {
	if (tried (this->openAsset (asset))) {
	    return this->m_faces.size () - 1;
	}
    }

    if (tried (this->openBuiltIn ())) {
	return this->m_faces.size () - 1;
    }

    char code[16];
    std::snprintf (code, sizeof (code), "U+%04X", static_cast<unsigned int> (character));
    sayOnce (std::string ("No font has the character ") + code);
    return 0;
}

std::shared_ptr<const std::vector<uint8_t>>
FontSet::readFont (const Assets::AssetLocator& locator, const std::string& path) {
    // keyed by the locator's id, not its address: a later locator can reuse the address while text
    // objects of the old wallpaper still hold its fonts
    static std::map<std::pair<uint64_t, std::string>, std::weak_ptr<const std::vector<uint8_t>>> shared;
    const auto key = std::make_pair (locator.getId (), path);

    if (const auto found = shared.find (key); found != shared.end ()) {
	if (auto font = found->second.lock ()) {
	    return font;
	}
    }

    const auto stream = locator.read (path);
    stream->seekg (0, std::ios::end);
    const auto size = stream->tellg ();
    stream->seekg (0, std::ios::beg);
    auto font = std::make_shared<std::vector<uint8_t>> (static_cast<size_t> (size));
    stream->read (reinterpret_cast<char*> (font->data ()), size);

    std::erase_if (shared, [] (const auto& entry) { return entry.second.expired (); });
    shared[key] = font;
    return font;
}
