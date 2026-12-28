#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Data/Assets/PictureFile.h"
#include "WallpaperEngine/Render/StillPicture.h"

using Catch::Matchers::WithinAbs;
using namespace WallpaperEngine::Data::Assets;
using WallpaperEngine::Render::drawStillPicture;

namespace {
// the four quarters of photo.jpg, left to right and top to bottom, are red, green, blue and yellow
constexpr uint32_t RED = 0xFFDC2828;
constexpr uint32_t GREEN = 0xFF28B43C;
constexpr uint32_t BLUE = 0xFF2846D2;
constexpr uint32_t YELLOW = 0xFFF0C828;
constexpr uint32_t WHITE = 0xFFFFFFFF;
constexpr uint32_t BLACK = 0xFF000000;

std::filesystem::path file (const std::string& name) {
    return std::filesystem::path (LWE_SOURCE_DIR) / "test" / "engine" / "files" / name;
}

std::shared_ptr<PictureFile> open (const std::filesystem::path& path) {
    auto opened = PictureFile::open (path);
    INFO (path << ": " << opened.error_or (""));
    REQUIRE (opened.has_value ());
    REQUIRE (*opened != nullptr);
    return *opened;
}

/** the letter of the colour, as JPEG only keeps it roughly */
char letter (const uint32_t pixel) {
    const std::pair<uint32_t, char> colors[]
	= { { RED, 'r' }, { GREEN, 'g' }, { BLUE, 'b' }, { YELLOW, 'y' }, { WHITE, 'w' }, { BLACK, '.' } };

    for (const auto& [color, name] : colors) {
	const auto near = [&] (const int shift) {
	    return std::abs (static_cast<int> (pixel >> shift & 0xFF) - static_cast<int> (color >> shift & 0xFF)) < 12;
	};

	if (near (0) && near (8) && near (16) && near (24)) {
	    return name;
	}
    }

    return '?';
}

/** the colour in the middle of every 10 by 10 pixels, clear of the blur where two meet */
std::string sample (const std::vector<uint32_t>& pixels, const size_t width) {
    std::string result;

    for (size_t y = 5; y * width < pixels.size (); y += 10) {
	for (size_t x = 5; x < width; x += 10) {
	    result += letter (pixels[y * width + x]);
	}
    }

    return result;
}

std::string look (PictureFile& picture, const PictureFile::Part& part) {
    return sample (picture.draw (part, 40, 20), 40);
}

std::string look (PictureFile& picture) {
    return look (picture, { .x = 0, .y = 0, .width = picture.width (), .height = picture.height () });
}

struct TemporaryFile {
    std::filesystem::path path
	= std::filesystem::temp_directory_path () / ("lovely-picture-" + std::to_string (getpid ()));

    explicit TemporaryFile (const std::string& content) { std::ofstream (this->path, std::ios::binary) << content; }

    ~TemporaryFile () { std::filesystem::remove (this->path); }
};

std::string read (const std::filesystem::path& path) {
    std::ifstream stream (path, std::ios::binary);
    return { std::istreambuf_iterator<char> (stream), {} };
}
} // namespace

TEST_CASE ("what decodes a picture is only in memory while it does, and mpv never is", "[picture]") {
    const auto loaded = [] () -> std::string {
	const auto maps = read ("/proc/self/maps");
	std::string names;

	for (const std::string name : { "lwe-picture", "libavcodec", "libjxl", "libdav1d", "librsvg", "libmpv" }) {
	    names += maps.contains ("/" + name) ? name + " " : "";
	}

	return names;
    };
    // GLib can't let go of librsvg, nor of what that needs, and another case may have drawn an SVG
    const auto before = loaded ();
    CHECK_FALSE (before.contains ("lwe-picture"));
    CHECK_FALSE (before.contains ("libavcodec"));
    CHECK_FALSE (before.contains ("libjxl"));

    for (const auto* name : { "photo.jpg", "photo.avif", "photo.jxl", "photo.svg" }) {
	INFO (name);
	const auto picture = open (file (name));
	CHECK (loaded () == "lwe-picture libavcodec libjxl libdav1d librsvg ");

	for (int i = 0; i < 2; i++) {
	    picture->dropPixels ();
	    CHECK ((picture->scalable () || loaded () == before));
	    CHECK_FALSE (loaded ().contains ("libavcodec"));
	    CHECK (look (*picture) == "rrggbbyy");
	}

	picture->dropPixels ();
    }
}

TEST_CASE ("every picture type is read by its content", "[picture]") {
    for (const auto* name : { "photo.jpg", "rotated.jpg", "photo.bmp", "photo.gif", "photo.webp", "photo.avif",
			      "rotated.avif", "photo.jxl", "rotated.jxl" }) {
	INFO (name);
	const TemporaryFile copy (read (file (name)));
	const auto picture = open (copy.path);
	CHECK (picture->width () == 96);
	CHECK (picture->height () == 64);
	CHECK_FALSE (picture->animated ());
	CHECK (look (*picture) == "rrggbbyy");
    }

    // green is half see-through over black, blue wholly so
    for (const auto* name : { "see-through.png", "see-through.webp", "see-through.avif", "see-through.jxl" }) {
	INFO (name);
	const auto pixels = open (file (name))->draw ({ .x = 0, .y = 0, .width = 96, .height = 64 }, 96, 64);
	CHECK (letter (pixels[10 * 96 + 10]) == 'r');
	CHECK_THAT (static_cast<double> (pixels[10 * 96 + 80] >> 8 & 0xFF), WithinAbs (90, 4));
	CHECK (letter (pixels[50 * 96 + 10]) == '.');
	CHECK (letter (pixels[50 * 96 + 80]) == 'y');
    }
}

TEST_CASE ("a JPEG is shown the way up its EXIF data says", "[picture]") {
    auto content = read (file ("rotated.jpg"));
    // the entry: tag 0x0112, type 3, count 1, value 6
    const auto entry = content.find (std::string ("\x01\x12\x00\x03\x00\x00\x00\x01\x00\x06", 10));
    REQUIRE (entry != std::string::npos);

    const std::string looks[]
	= { "ggyyrrbb", "yyggbbrr", "bbrryygg", "rrbbggyy", "ggrryybb", "rrggbbyy", "bbyyrrgg", "yybbggrr" };

    for (int orientation = 1; orientation <= 8; orientation++) {
	INFO ("orientation " << orientation);
	content[entry + 9] = static_cast<char> (orientation);
	const TemporaryFile turned (content);
	const auto picture = open (turned.path);
	const auto& expected = looks[orientation - 1];
	CHECK (picture->width () == (orientation > 4 ? 96 : 64));
	CHECK (look (*picture) == expected);

	// a part is a part of the upright picture
	const int width = picture->width () / 2 - 9, height = picture->height () / 2 - 9;
	CHECK (look (*picture, { .x = 5, .y = 5, .width = width, .height = height }) == std::string (8, expected[0]));
	CHECK (
	    look (*picture, { .x = width + 13, .y = height + 13, .width = width, .height = height })
	    == std::string (8, expected[7])
	);
    }
}

TEST_CASE ("an animated picture plays its frames for their time, over and over", "[picture]") {
    for (const auto* name : { "moving.gif", "moving.webp" }) {
	INFO (name);
	const auto picture = open (file (name));
	REQUIRE (picture->animated ());

	for (int round = 0; round < 3; round++) {
	    CHECK (look (*picture) == "rrggbbyy");
	    CHECK_THAT (picture->frameTime (), WithinAbs (0.2, 1e-6));
	    picture->advance ();
	    const auto pixels = picture->draw ({ .x = 0, .y = 0, .width = 96, .height = 64 }, 96, 64);
	    CHECK (letter (pixels[30 * 96 + 30]) == 'w');
	    CHECK (letter (pixels[10 * 96 + 10]) == 'r');
	    CHECK_THAT (picture->frameTime (), WithinAbs (2.0, 1e-6));
	    picture->advance ();
	    CHECK (look (*picture) == "........");
	    picture->advance ();
	}
    }
}

TEST_CASE ("a file that can't be shown is refused with the reason", "[picture]") {
    const auto reason = [] (const std::filesystem::path& path) {
	const auto opened = PictureFile::open (path);
	return opened.has_value () ? "" : opened.error ();
    };
    const auto broken = [&reason] (const std::string& content) { return reason (TemporaryFile (content).path); };

    CHECK (reason (file ("gone.png")) == "there is no such file");
    CHECK (reason (file ("")) == "it is a folder, not a file");
    CHECK (reason ("/dev/zero") == "it is not a regular file");
    CHECK (broken ("") == "the file is empty");
    CHECK (broken ("just some text\n").starts_with ("it is not a JPG"));

    for (const auto* name : { "photo.jpg", "large.png", "photo.webp", "moving.webp", "photo.bmp", "photo.avif",
			      "tiles.avif", "see-through.avif", "photo.jxl", "photo.svg" }) {
	INFO (name);
	const auto content = read (file (name));
	CHECK (broken (content.substr (0, content.size () / 2)) != "");
    }

    // FFmpeg fills what is missing with grey and calls it a picture
    const auto photo = read (file ("photo.jpg"));
    CHECK (broken (photo.substr (0, photo.size () - 20)) == "the file is cut short");

    auto huge = read (file ("large.png"));
    huge.replace (16, 8, std::string ("\x00\x10\x00\x00\x00\x10\x00\x00", 8));
    CHECK (broken (huge).starts_with ("it is too large"));

    // a video is for mpv, whatever its name
    const auto video = PictureFile::open (file ("video.jpg"));
    REQUIRE (video.has_value ());
    CHECK (*video == nullptr);
}

TEST_CASE ("a picture whose pixels were dropped reads its file again", "[picture]") {
    const TemporaryFile copy (read (file ("photo.bmp")));
    const auto picture = open (copy.path);
    picture->dropPixels ();
    CHECK (look (*picture) == "rrggbbyy");

    picture->dropPixels ();
    std::filesystem::remove (copy.path);
    CHECK_THROWS (look (*picture));
}

TEST_CASE ("an AVIF is put together from its tiles, turned and mirrored", "[picture]") {
    const auto picture = open (file ("tiles.avif"));
    CHECK (picture->width () == 192);
    CHECK (picture->height () == 128);
    CHECK (look (*picture) == "rrggbbyy");

    // the last byte of its irot is how many quarter turns to the left it takes
    auto content = read (file ("rotated.avif"));
    const auto turn = content.find ("irot");
    REQUIRE (turn != std::string::npos);
    CHECK (content[turn + 4] == 3);

    for (const auto& [turns, looks] :
	 { std::pair ('\0', "ggyyrrbb"), std::pair ('\1', "yybbggrr"), std::pair ('\2', "bbrryygg") }) {
	content[turn + 4] = turns;
	CHECK (look (*open (TemporaryFile (content).path)) == looks);
    }

    // a sequence is a video
    const auto moving = PictureFile::open (file ("moving.avif"));
    REQUIRE (moving.has_value ());
    CHECK (*moving == nullptr);
}

TEST_CASE ("an SVG is known by its first element and has its shape", "[picture]") {
    const auto shape = [] (const std::string& content) -> std::string {
	const auto opened = PictureFile::open (TemporaryFile (content).path);

	if (!opened.has_value ()) {
	    return opened.error ();
	}

	CHECK ((*opened)->scalable ());
	return std::to_string (std::lround (100.0 * (*opened)->width () / (*opened)->height ()));
    };
    const std::string space = " xmlns=\"http://www.w3.org/2000/svg\"";

    CHECK (look (*open (file ("photo.svg"))) == "rrggbbyy");
    CHECK (shape ("<svg" + space + " width=\"1.6\" height=\"0.9\"/>") == "178");
    CHECK (shape ("\xEF\xBB\xBF\n<svg" + space + " viewBox=\"5 5 400 100\"/>") == "400");
    CHECK (shape ("<svg" + space + " width=\"100%\" viewBox=\"0 0 400 100\"/>") == "400");
    CHECK (shape ("<svg" + space + "/>") == "200");
    CHECK (shape ("<a:svg xmlns:a=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1 1\"/>") == "100");
    CHECK (shape ("<!--" + std::string (2000, 'x') + "<svg>--><svg" + space + " viewBox=\"0 0 1 1\"/>") == "100");

    CHECK (shape ("<svg" + space + " viewBox=\"0 0 0 0\"/>") == "the picture is empty");
    CHECK (shape ("<svg" + space + "><rect>").starts_with ("the file is broken"));
    CHECK (shape ("<html><svg" + space + "/></html>").starts_with ("it is not a JPG"));
    CHECK (shape ("<!-- <svg> -->").starts_with ("it is not a JPG"));
}

TEST_CASE ("sharp pixels are copied, never blended", "[picture]") {
    const auto picture = open (file ("pixels.png"));
    std::vector<uint32_t> pixels (60 * 50);
    const auto draw = [&] (const WallpaperEngine::Render::WallpaperState::TextureUVs& window, const uint32_t clamp) {
	drawStillPicture (
	    *picture, window, clamp | TextureFlags_NoInterpolation, 0, { 1.0f, 1.0f, 1.0f, 0.0f }, pixels, 60, 50
	);
	return sample (pixels, 60);
    };

    // six by five pixels, on ten times as many
    CHECK (draw ({ 0.0f, 1.0f, 0.0f, 1.0f }, TextureFlags_ClampUVs) == "rgbyrgybw.wbrw.g.wg.r.b.bw.g.w");
    CHECK (pixels[9] == RED);
    CHECK (pixels[10] == GREEN);
    // one pixel to the right, and what fills the column that leaves
    CHECK (draw ({ -1.0f / 6, 5.0f / 6, 0.0f, 1.0f }, TextureFlags_ClampUVsBorder) == ".rgbyr.ybw.w.rw.g..g.r.b.bw.g.");
    CHECK (draw ({ -1.0f / 6, 5.0f / 6, 0.0f, 1.0f }, TextureFlags_NoFlags) == "grgbyrbybw.wwrw.g..g.r.bwbw.g.");
}

TEST_CASE ("a still picture is placed and corrected like one OpenGL draws", "[picture]") {
    const auto picture = open (file ("photo.bmp"));
    std::vector<uint32_t> pixels (80 * 20);
    const auto draw = [&] (const float left, const float right, const uint32_t clamp, const glm::vec4& cc) {
	drawStillPicture (
	    *picture, { .ustart = left, .uend = right, .vstart = 0.0f, .vend = 1.0f }, clamp, 0xFFFFFF, cc, pixels, 80,
	    20
	);
	return sample (pixels, 80);
    };
    const glm::vec4 plain (1.0f, 1.0f, 1.0f, 0.0f);

    // the picture in the middle half of the screen, and what fills the rest
    CHECK (draw (-0.5f, 1.5f, TextureFlags_ClampUVsBorder, plain) == "wwrrggwwwwbbyyww");
    CHECK (draw (-0.5f, 1.5f, TextureFlags_ClampUVs, plain) == "rrrrggggbbbbyyyy");
    CHECK (draw (-0.5f, 1.5f, TextureFlags_NoFlags, plain) == "ggrrggrryybbyybb");
    // zoomed in on the right half
    CHECK (draw (0.5f, 1.0f, TextureFlags_ClampUVs, plain) == "ggggggggyyyyyyyy");
    // no brightness is black, and no colour is grey
    CHECK (draw (0.0f, 1.0f, TextureFlags_ClampUVs, { 0.0f, 1.0f, 1.0f, 0.0f }) == "................");
    draw (0.0f, 1.0f, TextureFlags_ClampUVs, { 1.0f, 1.0f, 0.0f, 0.0f });
    CHECK ((pixels[0] & 0xFF) == (pixels[0] >> 8 & 0xFF));
    CHECK ((pixels[0] & 0xFF) == (pixels[0] >> 16 & 0xFF));
}
