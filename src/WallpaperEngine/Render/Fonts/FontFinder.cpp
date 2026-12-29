#include "FontFinder.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <dlfcn.h>
#include <filesystem>
#include <map>
#include <string_view>

using namespace WallpaperEngine::Render::Fonts;

extern "C" {
extern const unsigned char lweBuiltInFont[];
extern const unsigned char lweBuiltInFontEnd[];
}

namespace {
/**
 * What stands in for Windows' fonts. The first eight are all that Wallpaper Engine offers as system fonts
 * (wallpaper64.exe has their files' names); the others are for files a scene names but doesn't bring. The real one is
 * first, then free fonts with the same letter widths, then ones that only look alike.
 */
struct Alias {
    std::string_view name;
    std::array<const char*, 4> families;
};
constexpr Alias ALIASES[] = {
    { "arial", { "Arial", "Liberation Sans", "Arimo", "Nimbus Sans" } },
    { "calibri", { "Calibri", "Carlito" } },
    { "cambria", { "Cambria", "Caladea" } },
    { "comicsans", { "Comic Sans MS", "Comic Relief", "Comic Neue" } },
    // no free font has the widths of Consolas; these are as close as fixed-width fonts get
    { "consolas", { "Consolas", "Inconsolata", "Liberation Mono", "DejaVu Sans Mono" } },
    { "sansserif", { "Microsoft Sans Serif", "Liberation Sans", "Arimo", "Nimbus Sans" } },
    { "segoe", { "Segoe UI", "Selawik", "Open Sans", "Noto Sans" } },
    { "verdana", { "Verdana", "DejaVu Sans", "Bitstream Vera Sans" } },
    { "couriernew", { "Courier New", "Liberation Mono", "Cousine", "Nimbus Mono PS" } },
    { "georgia", { "Georgia", "Gelasio" } },
    { "segoeui", { "Segoe UI", "Selawik", "Open Sans", "Noto Sans" } },
    { "tahoma", { "Tahoma", "Wine Tahoma", "DejaVu Sans Condensed" } },
    { "timesnewroman", { "Times New Roman", "Liberation Serif", "Tinos", "Nimbus Roman" } },
};

bool isLetter (const char c) { return std::isalpha (static_cast<unsigned char> (c)) != 0; }
bool isUpper (const char c) { return std::isupper (static_cast<unsigned char> (c)) != 0; }

std::string lowercase (std::string text) {
    std::ranges::transform (text, text.begin (), [] (const unsigned char c) { return std::tolower (c); });
    return text;
}

/** "SourceCodePro-BoldIt" is Source, Code, Pro, Bold and It */
std::vector<std::string> wordsOf (const std::string& name) {
    std::vector<std::string> words;
    bool within = false;

    for (size_t i = 0; i < name.size (); i++) {
	const char c = name[i];

	if (c == ' ' || c == '-' || c == '_' || c == '.') {
	    within = false;
	    continue;
	}

	const bool starts = i > 0 && isUpper (c)
	    && ((isLetter (name[i - 1]) && !isUpper (name[i - 1]))
		|| (i + 1 < name.size () && isUpper (name[i - 1]) && isLetter (name[i + 1]) && !isUpper (name[i + 1])));

	if (!within || starts) {
	    words.emplace_back ();
	}

	words.back () += c;
	within = true;
    }

    return words;
}

/** The part of fontconfig used here, opened by name so the engine also starts where it isn't installed */
struct Fontconfig {
    struct Pattern;
    struct Characters;

    void* library = dlopen ("libfontconfig.so.1", RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    bool ready = this->library != nullptr;

    int (*init) () = this->find ("FcInit");
    Pattern* (*newPattern) () = this->find ("FcPatternCreate");
    void (*freePattern) (Pattern*) = this->find ("FcPatternDestroy");
    int (*addText) (Pattern*, const char*, const unsigned char*) = this->find ("FcPatternAddString");
    int (*addNumber) (Pattern*, const char*, int) = this->find ("FcPatternAddInteger");
    int (*addSwitch) (Pattern*, const char*, int) = this->find ("FcPatternAddBool");
    int (*addCharacters) (Pattern*, const char*, const Characters*) = this->find ("FcPatternAddCharSet");
    int (*text) (const Pattern*, const char*, int, unsigned char**) = this->find ("FcPatternGetString");
    int (*number) (const Pattern*, const char*, int, int*) = this->find ("FcPatternGetInteger");
    int (*toggle) (const Pattern*, const char*, int, int*) = this->find ("FcPatternGetBool");
    int (*characters) (const Pattern*, const char*, int, Characters**) = this->find ("FcPatternGetCharSet");
    Characters* (*newCharacters) () = this->find ("FcCharSetCreate");
    void (*freeCharacters) (Characters*) = this->find ("FcCharSetDestroy");
    int (*addCharacter) (Characters*, unsigned int) = this->find ("FcCharSetAddChar");
    int (*hasCharacter) (const Characters*, unsigned int) = this->find ("FcCharSetHasChar");
    int (*substitute) (void*, Pattern*, int) = this->find ("FcConfigSubstitute");
    void (*fillIn) (Pattern*) = this->find ("FcDefaultSubstitute");
    Pattern* (*match) (void*, Pattern*, int*) = this->find ("FcFontMatch");

    /** the symbol as whatever function it is assigned to */
    struct Symbol {
	void* address;
	template <typename Function> operator Function*() const { return reinterpret_cast<Function*> (this->address); }
    };

    Symbol find (const char* name) {
	void* symbol = this->library != nullptr ? dlsym (this->library, name) : nullptr;
	this->ready = this->ready && symbol != nullptr;
	return { symbol };
    }

    static const Fontconfig& get () {
	static const Fontconfig instance = [] {
	    Fontconfig fontconfig;
	    fontconfig.ready = fontconfig.ready && fontconfig.init () != 0;
	    return fontconfig;
	}();
	return instance;
    }
};

const unsigned char* bytes (const char* text) { return reinterpret_cast<const unsigned char*> (text); }

/**
 * What fontconfig finds closest to a family (none for any), and to a character unless it is 0. The user's rules can put
 * another font in the place of an installed one, so a family that has to be that very one is asked for without them.
 */
std::optional<FontFile>
closest (const std::string& family, const FontStyle& style, const char32_t character, const bool byName = false) {
    const auto& fc = Fontconfig::get ();

    if (!fc.ready) {
	return std::nullopt;
    }

    auto* wanted = fc.newPattern ();

    if (!family.empty ()) {
	fc.addText (wanted, "family", bytes (family.c_str ()));
    }

    if (!byName) {
	fc.addText (wanted, "family", bytes (style.mono ? "monospace" : style.serif ? "serif" : "sans-serif"));
    }

    if (style.mono) {
	fc.addNumber (wanted, "spacing", 100);
    }

    fc.addNumber (wanted, "weight", style.bold ? 200 : 80);
    fc.addNumber (wanted, "slant", style.italic ? 100 : 0);
    fc.addSwitch (wanted, "scalable", 1);
    fc.addSwitch (wanted, "color", 0);

    if (character != 0) {
	auto* characters = fc.newCharacters ();
	fc.addCharacter (characters, character);
	fc.addCharacters (wanted, "charset", characters);
	fc.freeCharacters (characters);
    }

    if (!byName) {
	fc.substitute (nullptr, wanted, 0);
    }

    fc.fillIn (wanted);
    int outcome = 0;
    auto* found = fc.match (nullptr, wanted, &outcome);
    fc.freePattern (wanted);

    if (found == nullptr) {
	return std::nullopt;
    }

    std::optional<FontFile> result;
    unsigned char* path = nullptr;
    int color = 0;
    int scalable = 1;
    Fontconfig::Characters* characters = nullptr;
    fc.toggle (found, "color", 0, &color);
    fc.toggle (found, "scalable", 0, &scalable);
    fc.characters (found, "charset", 0, &characters);

    if (fc.text (found, "file", 0, &path) == 0 && scalable != 0 && color == 0
	&& (character == 0 || (characters != nullptr && fc.hasCharacter (characters, character) != 0))) {
	result = FontFile { .path = reinterpret_cast<const char*> (path) };
	fc.number (found, "index", 0, &result->index);
	unsigned char* name = nullptr;

	// a font has its name in several languages; the one that was asked for shows that this is it
	for (int i = 0; fc.text (found, "family", i, &name) == 0; i++) {
	    const std::string current = reinterpret_cast<const char*> (name);
	    if (i == 0 || lowercase (current) == lowercase (family)) {
		result->family = current;
	    }
	}
    }

    fc.freePattern (found);
    return result;
}
} // namespace

FontRequest WallpaperEngine::Render::Fonts::parseFontReference (const std::string& reference) {
    constexpr std::string_view SYSTEM = "systemfont_";
    const std::string name = reference.starts_with (SYSTEM) ? reference.substr (SYSTEM.size ())
							    : std::filesystem::path (reference).stem ().string ();
    FontRequest request;
    std::string family;
    std::string key;

    for (const auto& word : wordsOf (name)) {
	const std::string lower = lowercase (word);

	if (lower == "bold" || lower == "bd" || lower == "black" || lower == "heavy" || lower == "semibold") {
	    request.style.bold = true;
	} else if (lower == "italic" || lower == "it" || lower == "oblique") {
	    request.style.italic = true;
	} else if (lower != "regular" && lower != "rg" && lower != "book" && lower != "medium" && lower != "light") {
	    family += (family.empty () ? "" : " ") + word;
	    key += lower;
	}
    }

    const auto has = [&key] (const std::initializer_list<const char*> parts) {
	return std::ranges::any_of (parts, [&key] (const char* part) { return key.contains (part); });
    };
    request.style.mono = has ({ "mono", "consol", "courier", "code", "terminal", "typewriter", "fixed" });
    request.style.serif = !request.style.mono && !has ({ "sans" })
	&& has ({ "serif", "times", "cambria", "georgia", "garamond", "palatino", "roman", "bodoni", "didot", "slab" });

    for (const auto& [alias, families] : ALIASES) {
	if (alias == key) {
	    for (const char* known : families) {
		if (known != nullptr) {
		    request.families.emplace_back (known);
		}
	    }
	    return request;
	}
    }

    if (!family.empty ()) {
	request.families.push_back (family);
    }

    return request;
}

std::optional<FontFile> WallpaperEngine::Render::Fonts::findFont (const FontRequest& request) {
    // more than any wallpapers ask for, so only one that makes names up has them looked up again
    constexpr size_t MOST = 256;
    static std::map<std::string, std::optional<FontFile>> known;
    std::string key = std::to_string (request.style.bold) + std::to_string (request.style.italic);

    for (const auto& family : request.families) {
	key += family + '\n';
    }

    if (const auto found = known.find (key); found != known.end ()) {
	return found->second;
    }

    std::optional<FontFile> result;

    for (const auto& family : request.families) {
	auto found = closest (family, request.style, 0, true);

	if (found.has_value () && lowercase (found->family) == lowercase (family)) {
	    result = std::move (found);
	    break;
	}
    }

    if (!result.has_value ()) {
	result = closest (request.families.empty () ? "" : request.families.front (), request.style, 0);
    }

    if (known.size () >= MOST) {
	known.clear ();
    }

    return known.emplace (key, std::move (result)).first->second;
}

std::optional<FontFile>
WallpaperEngine::Render::Fonts::findFontWith (const char32_t character, const FontStyle& style) {
    return closest ("", style, character);
}

std::span<const unsigned char> WallpaperEngine::Render::Fonts::builtInFont () {
    return { lweBuiltInFont, lweBuiltInFontEnd };
}
