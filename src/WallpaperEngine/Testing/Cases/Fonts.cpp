#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Render/Fonts/FontSet.h"

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::Render::Fonts;

namespace {
/** test/fonts/OneLetter.ttf draws A and nothing else */
const std::filesystem::path ONE_LETTER = LWE_SOURCE_DIR "/test/fonts/OneLetter.ttf";

/**
 * A system with one font installed, Roboto Mono, and a wallpaper. fontconfig reads its configuration once in a process,
 * so every case here has the same one, and none of what the computer has installed.
 */
struct System {
    System () : root (std::filesystem::temp_directory_path () / ("lwe-fonts-" + std::to_string (::getpid ()))) {
	std::filesystem::create_directories (this->root / "installed");
	std::filesystem::create_directories (this->root / "wallpaper" / "fonts");
	const auto font = builtInFont ();
	std::ofstream (this->root / "installed" / "RobotoMono.ttf", std::ios::binary)
	    .write (reinterpret_cast<const char*> (font.data ()), static_cast<std::streamsize> (font.size ()));
	std::ofstream (this->root / "fonts.conf")
	    << "<?xml version=\"1.0\"?><!DOCTYPE fontconfig SYSTEM \"fonts.dtd\"><fontconfig><dir>"
	    << (this->root / "installed").string () << "</dir><cachedir>" << (this->root / "cache").string ()
	    << "</cachedir></fontconfig>";
	setenv ("FONTCONFIG_FILE", (this->root / "fonts.conf").c_str (), 1);
	std::filesystem::copy_file (
	    ONE_LETTER, this->root / "wallpaper" / "fonts" / "OneLetter.ttf",
	    std::filesystem::copy_options::overwrite_existing
	);
	std::ofstream (this->root / "wallpaper" / "fonts" / "broken.ttf") << "this is no font";
    }
    ~System () { std::filesystem::remove_all (this->root); }

    [[nodiscard]] AssetLocator wallpaper () const {
	auto container = std::make_unique<Container> ();
	container->mount (this->root / "wallpaper", "/");
	return AssetLocator (std::move (container));
    }

    const std::filesystem::path root;
};

std::string family (const FontSet::Face& face) { return face.face->family_name; }
} // namespace

TEST_CASE ("a font reference tells the families to look for and the style", "[fonts]") {
    CHECK (parseFontReference ("systemfont_arial").families.at (1) == "Liberation Sans");
    CHECK (parseFontReference ("systemfont_consolas").style.mono);
    CHECK (parseFontReference ("systemfont_cambria").style.serif);
    CHECK_FALSE (parseFontReference ("systemfont_sansserif").style.serif);

    const auto file = parseFontReference ("fonts/workshop/123/SourceCodePro-BoldItalic.otf");
    CHECK (file.families == std::vector<std::string> { "Source Code Pro" });
    CHECK (file.style.mono);
    CHECK (file.style.bold);
    CHECK (file.style.italic);
    CHECK (parseFontReference ("fonts/arial_bold.ttf").families.front () == "Arial");
    CHECK (parseFontReference ("fonts/VCR_OSD_MONO.ttf").families == std::vector<std::string> { "VCR OSD MONO" });
}

TEST_CASE ("a font that is installed is found by its name", "[fonts]") {
    const System system;
    const auto found = findFont ({ .families = { "Nobody Has This", "Roboto Mono" }, .style = {} });

    REQUIRE (found.has_value ());
    CHECK (found->family == "Roboto Mono");
}

// Regression: a text whose font wasn't in a fixed list of four files wasn't drawn at all, so a wallpaper that asks for
// Consolas showed no clock.
TEST_CASE ("a text always has a font", "[fonts]") {
    const System system;
    const auto wallpaper = system.wallpaper ();
    const std::string reference = GENERATE (
	"systemfont_consolas", "systemfont_madeupsans", "systemfont_madeupmono", "systemfont_%&()", "",
	"fonts/missing.ttf", "fonts/broken.ttf"
    );
    CAPTURE (reference);
    FontSet fonts (wallpaper, reference, 8, 48);

    REQUIRE (fonts.ready ());
    CHECK (family (fonts.main ()) == "Roboto Mono");
}

TEST_CASE ("only the characters a font lacks come from another one", "[fonts]") {
    const System system;
    const auto wallpaper = system.wallpaper ();
    FontSet fonts (wallpaper, "fonts/OneLetter.ttf", 8, 48);
    fonts.setSize (10.0f, 300);

    REQUIRE (fonts.ready ());
    CHECK (family (fonts.faceFor (U'A')) == "One Letter");
    const auto& cyrillic = fonts.faceFor (U'Ж');
    CHECK (family (cyrillic) == "Roboto Mono");
    // it has the text's size, whenever it was opened
    CHECK (cyrillic.text->metrics.y_ppem == fonts.main ().text->metrics.y_ppem);
    CHECK (&fonts.faceFor (U'z') == &cyrillic);
    // no font here has this one, which leaves it to the main font's empty box
    CHECK (family (fonts.faceFor (U'漢')) == "One Letter");
    // spaces keep the widths of the text's own font
    CHECK (family (fonts.faceFor (U' ')) == "One Letter");
}
