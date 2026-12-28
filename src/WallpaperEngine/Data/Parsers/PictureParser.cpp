#include "PictureParser.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Parsers::PictureParser;

namespace {
bool matches (const Bytes bytes, const size_t at, const std::string_view text) {
    return bytes.size () >= at + text.size ()
	&& std::equal (text.begin (), text.end (), bytes.begin () + at, [] (const char c, const uint8_t b) {
	       return static_cast<uint8_t> (c) == b;
	   });
}

/** `count` bytes at `at` as a number, 0 past the end */
uint32_t number (const Bytes bytes, const size_t at, const size_t count, const bool bigEndian) {
    if (at > bytes.size () || bytes.size () - at < count) {
	return 0;
    }

    uint32_t value = 0;

    for (size_t i = 0; i < count; i++) {
	value = value << 8 | bytes[at + (bigEndian ? i : count - 1 - i)];
    }

    return value;
}

int exifOrientation (Bytes exif) {
    if (matches (exif, 0, { "Exif\0\0", 6 })) {
	exif = exif.subspan (6);
    }

    const bool bigEndian = matches (exif, 0, "MM");

    if (!bigEndian && !matches (exif, 0, "II")) {
	return 1;
    }

    const size_t directory = number (exif, 4, 4, bigEndian);
    const size_t entries = number (exif, directory, 2, bigEndian);

    for (size_t i = 0; i < entries; i++) {
	const size_t entry = directory + 2 + i * 12;

	if (number (exif, entry, 2, bigEndian) == 0x0112) {
	    const auto value = number (exif, entry + 8, 2, bigEndian);
	    return value >= 1 && value <= 8 ? static_cast<int> (value) : 1;
	}
    }

    return 1;
}

PictureHeader jpegHeader (const Bytes file) {
    PictureHeader header { .complete = false };

    for (size_t at = 2; at + 4 <= file.size () && file[at] == 0xFF;) {
	const uint8_t marker = file[at + 1];

	// a marker may be padded with extra FF bytes
	if (marker == 0xFF) {
	    at++;
	    continue;
	}

	const size_t length = number (file, at + 2, 2, true);

	if (marker == 0xE1 && matches (file, at + 4, { "Exif\0\0", 6 })) {
	    const auto segment = file.subspan (at + 4);
	    header.orientation = exifOrientation (segment.first (std::min (segment.size (), length)));
	} else if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
	    header.height = number (file, at + 5, 2, true);
	    header.width = number (file, at + 7, 2, true);
	} else if (marker == 0xDA) {
	    // the pixels follow, where only the end of the picture is written as FF D9
	    constexpr uint8_t END[] = { 0xFF, 0xD9 };
	    header.complete = !std::ranges::search (file.subspan (at), END).empty ();
	    return header;
	}

	at += 2 + length;
    }

    return header;
}

/** Calls `each` with the id and content of every chunk until one doesn't fit. */
template <typename Each> void webpChunks (const Bytes bytes, size_t at, const Each& each) {
    while (at + 8 <= bytes.size ()) {
	const size_t length = number (bytes, at + 4, 4, false);

	if (length > bytes.size () - at - 8) {
	    return;
	}

	each (bytes.subspan (at, 4), bytes.subspan (at + 8, length));
	at += 8 + length + (length & 1);
    }
}

void append (std::vector<uint8_t>& out, const std::string_view text) {
    out.insert (out.end (), text.begin (), text.end ());
}

void append (std::vector<uint8_t>& out, const uint32_t value, const int count) {
    for (int i = 0; i < count; i++) {
	out.push_back (static_cast<uint8_t> (value >> 8 * i));
    }
}
} // namespace

std::optional<PictureType> PictureParser::pictureType (const Bytes file) {
    if (matches (file, 0, "\xFF\xD8\xFF")) {
	return PictureType::Jpeg;
    }

    if (matches (file, 0, "\x89PNG\r\n\x1A\n")) {
	return PictureType::Png;
    }

    if (matches (file, 0, "GIF87a") || matches (file, 0, "GIF89a")) {
	return PictureType::Gif;
    }

    if (matches (file, 0, "RIFF") && matches (file, 8, "WEBP")) {
	return PictureType::WebP;
    }

    // two letters start plenty of text files; the reserved bytes are always zero in a bitmap
    if (matches (file, 0, "BM") && file.size () >= 26 && number (file, 6, 4, false) == 0) {
	return PictureType::Bmp;
    }

    return std::nullopt;
}

PictureHeader PictureParser::pictureHeader (const Bytes file, const PictureType type) {
    switch (type) {
	case PictureType::Jpeg:
	    return jpegHeader (file);
	case PictureType::Png:
	    return { .width = number (file, 16, 4, true), .height = number (file, 20, 4, true) };
	case PictureType::Gif:
	    return { .width = number (file, 6, 2, false), .height = number (file, 8, 2, false) };
	case PictureType::Bmp:
	    {
		// the oldest header has 16 bit sizes; a negative height marks a picture stored top down
		if (number (file, 14, 4, false) == 12) {
		    return { .width = number (file, 18, 2, false), .height = number (file, 20, 2, false) };
		}

		const auto height = static_cast<int64_t> (static_cast<int32_t> (number (file, 22, 4, false)));
		return { .width = number (file, 18, 4, false), .height = static_cast<uint32_t> (std::abs (height)) };
	    }
	case PictureType::WebP:
	    {
		PictureHeader header;

		webpChunks (file, 12, [&header] (const Bytes id, const Bytes chunk) {
		    if (matches (id, 0, "VP8X")) {
			header.width = number (chunk, 4, 3, false) + 1;
			header.height = number (chunk, 7, 3, false) + 1;
		    } else if (matches (id, 0, "EXIF")) {
			header.orientation = exifOrientation (chunk);
		    }
		});
		return header;
	    }
    }

    return {};
}

std::vector<WebPFrame> PictureParser::webpFrames (const Bytes file) {
    std::vector<WebPFrame> frames;

    webpChunks (file, 12, [&frames] (const Bytes id, const Bytes chunk) {
	if (!matches (id, 0, "ANMF") || chunk.size () < 16) {
	    return;
	}

	frames.push_back (
	    { .x = number (chunk, 0, 3, false) * 2,
	      .y = number (chunk, 3, 3, false) * 2,
	      .width = number (chunk, 6, 3, false) + 1,
	      .height = number (chunk, 9, 3, false) + 1,
	      .milliseconds = number (chunk, 12, 3, false),
	      .blend = (chunk[15] & 2) == 0,
	      .dispose = (chunk[15] & 1) != 0,
	      .data = chunk.subspan (16) }
	);
    });
    return frames;
}

std::vector<uint8_t> PictureParser::webpFrameFile (const WebPFrame& frame) {
    constexpr uint32_t ALPHA_FLAG = 0x10;
    std::vector<uint8_t> file;
    file.reserve (frame.data.size () + 30);
    append (file, "RIFF");
    append (file, static_cast<uint32_t> (frame.data.size () + 22), 4);
    append (file, "WEBPVP8X");
    append (file, 10, 4);
    append (file, ALPHA_FLAG, 4);
    append (file, frame.width - 1, 3);
    append (file, frame.height - 1, 3);
    file.insert (file.end (), frame.data.begin (), frame.data.end ());
    return file;
}
