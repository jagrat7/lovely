#include "WallpaperEngine/FreezeProbe.h"
#include "PictureFile.h"

#include "PictureDecoder.h"
#include "WallpaperEngine/Data/Parsers/PictureParser.h"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <stdexcept>

using namespace WallpaperEngine::Data::Assets;
using namespace WallpaperEngine::Data::Parsers::PictureParser;

PictureFile::PictureFile (std::filesystem::path path) : m_path (std::move (path)) { }

std::expected<std::shared_ptr<PictureFile>, std::string> PictureFile::open (const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::status (path, error);

    if (!std::filesystem::exists (status)) {
	return std::unexpected (
	    status.type () == std::filesystem::file_type::not_found ? "there is no such file" : error.message ()
	);
    }

    if (std::filesystem::is_directory (status)) {
	return std::unexpected ("it is a folder, not a file");
    }

    if (!std::filesystem::is_regular_file (status)) {
	return std::unexpected ("it is not a regular file");
    }

    freeze::Span sniff {"sniff"};
    std::ifstream file (path, std::ios::binary);

    if (!file) {
	return std::unexpected (std::string ("it can't be read: ") + std::strerror (errno));
    }

    std::vector<uint8_t> start (TYPE_BYTES);
    file.read (reinterpret_cast<char*> (start.data ()), static_cast<std::streamsize> (start.size ()));
    start.resize (static_cast<size_t> (file.gcount ()));

    if (start.empty ()) {
	return std::unexpected ("the file is empty");
    }

    // everything below needs FFmpeg, which may not load
    try {
	if (!pictureType (start).has_value ()) {
	    if (!createPictureDecoder ()->isVideo (path)) {
		return std::unexpected (
		    "it is not a JPG, PNG, BMP, GIF, WebP, AVIF, JPEG XL, SVG or video file, or it is broken"
		);
	    }

	    return nullptr;
	}

	const std::shared_ptr<PictureFile> picture (new PictureFile (path));

	if (const auto reason = picture->load (); !reason.empty ()) {
	    return std::unexpected (reason);
	}

	return picture;
    } catch (const std::exception& e) {
	return std::unexpected (e.what ());
    }
}

std::string PictureFile::load () {
    freeze::Span probe {"decode"};
    auto decoder = createPictureDecoder ();
    freeze::Span codec {"codec"};
    auto reason = decoder->load (this->m_path);

    if (reason.empty ()) {
	this->m_width = decoder->width;
	this->m_height = decoder->height;
	this->m_animated = decoder->animated;
	this->m_scalable = decoder->scalable;
	this->m_decoder = std::move (decoder);
    }

    return reason;
}

std::vector<uint32_t> PictureFile::draw (const Part& part, const int width, const int height) {
    freeze::Span probe {"scale"};
    if (this->m_decoder == nullptr) {
	const int previousWidth = this->m_width;
	const int previousHeight = this->m_height;

	if (const auto reason = this->load (); !reason.empty ()) {
	    throw std::runtime_error (reason);
	}

	if (this->m_width != previousWidth || this->m_height != previousHeight) {
	    throw std::runtime_error ("the file changed to a picture of another size");
	}
    }

    return this->m_decoder->draw (part, width, height);
}

void PictureFile::advance () { this->m_decoder->advance (); }

double PictureFile::frameTime () const { return this->m_decoder->frameTime (); }

void PictureFile::dropPixels () { this->m_decoder.reset (); }
