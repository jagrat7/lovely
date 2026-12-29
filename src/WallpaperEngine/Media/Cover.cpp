#include "Cover.h"

#include "WallpaperEngine/Data/Assets/PictureFile.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <stdexcept>
#include <unistd.h>

using namespace WallpaperEngine::Media;

namespace {
/** More than a wallpaper shows of it */
constexpr int MAX_LENGTH = 1024;
/** Room for 5000 x 5000, larger than shops sell them; a small download can hold far more */
constexpr int64_t MAX_PIXELS = int64_t { 1 } << 25;

/** The path of a file:// address, whose spaces and such are written as %20 */
std::filesystem::path pathOf (const std::string_view url) {
    std::string path;

    for (size_t i = 0; i < url.size (); i++) {
	int byte = 0;
	const auto digits = url.substr (std::min (i + 1, url.size ()), 2);

	if (url[i] == '%' && digits.size () == 2
	    && std::from_chars (digits.data (), digits.data () + 2, byte, 16).ptr == digits.data () + 2) {
	    path += static_cast<char> (byte);
	    i += 2;
	} else {
	    path += url[i];
	}
    }

    return path;
}

std::shared_ptr<const Cover> read (const std::filesystem::path& path) {
    auto picture = WallpaperEngine::Data::Assets::PictureFile::open (path, MAX_PIXELS);

    if (!picture.has_value () || *picture == nullptr) {
	throw std::runtime_error (picture.has_value () ? "it is a video" : picture.error ());
    }

    const int width = (*picture)->width ();
    const int height = (*picture)->height ();
    const int longest = std::max ({ width, height, MAX_LENGTH });
    auto cover = std::make_shared<Cover> ();
    cover->width = std::max (1, static_cast<int> (static_cast<int64_t> (width) * MAX_LENGTH / longest));
    cover->height = std::max (1, static_cast<int> (static_cast<int64_t> (height) * MAX_LENGTH / longest));

    for (const uint32_t pixel : (*picture)->draw ({ 0, 0, width, height }, cover->width, cover->height)) {
	for (const int shift : { 16, 8, 0, 24 }) {
	    cover->pixels.push_back (static_cast<uint8_t> (pixel >> shift));
	}
    }

    cover->colors = coverColors (cover->pixels);
    return cover;
}
} // namespace

std::shared_ptr<const Cover> WallpaperEngine::Media::loadCover (const std::string& url, const std::stop_token& stop) {
    try {
	if (url.starts_with ("file://")) {
	    return read (pathOf (std::string_view (url).substr (7)));
	}

	if (url.starts_with ('/')) {
	    return read (url);
	}

	std::string saved = (std::filesystem::temp_directory_path () / "lwe-cover-XXXXXX").string ();
	const int file = mkstemp (saved.data ());

	if (file < 0) {
	    throw std::runtime_error ("no room for it");
	}

	close (file);
	Data::Utils::ScopeGuard guard ([&saved] {
	    std::error_code ignored;
	    std::filesystem::remove (saved, ignored);
	});
	fetch (url, saved, stop);
	return read (saved);
    } catch (const std::exception& e) {
	if (!stop.stop_requested ()) {
	    sLog.error ("Cannot show the cover of the song that plays: ", e.what ());
	}
	return nullptr;
    }
}
