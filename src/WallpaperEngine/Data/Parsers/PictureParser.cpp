#include "PictureParser.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <ranges>
#include <string>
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

/** Reads numbers one after another, zeros past the end. */
struct Reader {
    Bytes bytes;
    size_t at = 0;

    [[nodiscard]] bool done () const { return this->at >= this->bytes.size (); }

    uint64_t take (const size_t count) {
	uint64_t value = 0;

	for (size_t i = 0; i < count; i++, this->at++) {
	    value = value << 8 | (this->done () ? 0 : this->bytes[this->at]);
	}

	return value;
    }
};

/** Calls `each` with the type and content of every box of an MP4-like file until one doesn't fit. */
template <typename Each> void boxes (const Bytes bytes, const Each& each) {
    for (size_t at = 0; at + 8 <= bytes.size ();) {
	Reader reader { bytes, at };
	uint64_t length = reader.take (4);
	const Bytes type = bytes.subspan (at + 4, 4);
	reader.take (4);

	if (length == 1) {
	    length = reader.take (8);
	} else if (length == 0) {
	    length = bytes.size () - at;
	}

	if (length < reader.at - at || length > bytes.size () - at) {
	    return;
	}

	each (type, bytes.subspan (reader.at, length - (reader.at - at)));
	at += length;
    }
}

/** An entry of an AVIF: a picture, a tile, or how tiles go together. */
struct AvifItem {
    struct Extent {
	uint64_t start;
	uint64_t length;
    };

    std::string type;
    std::vector<Extent> extents;
    /** whether it is in the file or in the box beside the list */
    bool inFile = true;
    std::vector<size_t> properties;
    /** the entries it refers to, by the kind of reference */
    std::map<std::string, std::vector<uint32_t>> references;
};

struct AvifMeta {
    uint32_t primary = 0;
    std::map<uint32_t, AvifItem> items;
    std::vector<std::pair<std::string, Bytes>> properties;
    Bytes data;
};

std::string text (const Bytes bytes) { return { bytes.begin (), bytes.end () }; }

void readLocations (const Bytes box, AvifMeta& meta) {
    Reader reader { box };
    const auto version = reader.take (1);
    reader.take (3);
    const auto sizes = reader.take (2);
    const size_t offsetSize = sizes >> 12, lengthSize = sizes >> 8 & 15, baseSize = sizes >> 4 & 15;
    const size_t indexSize = version > 0 ? sizes & 15 : 0;

    for (auto count = reader.take (version < 2 ? 2 : 4); count > 0 && !reader.done (); count--) {
	auto& item = meta.items[static_cast<uint32_t> (reader.take (version < 2 ? 2 : 4))];
	item.inFile = version == 0 || (reader.take (2) & 15) == 0;
	reader.take (2);
	const auto base = reader.take (baseSize);

	for (auto extents = reader.take (2); extents > 0 && !reader.done (); extents--) {
	    reader.take (indexSize);
	    const auto start = base + reader.take (offsetSize);
	    item.extents.push_back ({ .start = start, .length = reader.take (lengthSize) });

	    // parts without a place or a length are all the same
	    if (indexSize + offsetSize + lengthSize == 0) {
		break;
	    }
	}
    }
}

void readProperties (const Bytes box, AvifMeta& meta) {
    boxes (box, [&meta] (const Bytes type, const Bytes content) {
	if (matches (type, 0, "ipco")) {
	    boxes (content, [&meta] (const Bytes name, const Bytes value) {
		meta.properties.emplace_back (text (name), value);
	    });
	} else if (matches (type, 0, "ipma")) {
	    Reader reader { content };
	    const auto version = reader.take (1);
	    const bool wide = (reader.take (3) & 1) != 0;

	    for (auto count = reader.take (4); count > 0 && !reader.done (); count--) {
		auto& item = meta.items[static_cast<uint32_t> (reader.take (version < 1 ? 2 : 4))];

		for (auto uses = reader.take (1); uses > 0; uses--) {
		    // the first bit says that a reader must know the property
		    item.properties.push_back (reader.take (wide ? 2 : 1) & (wide ? 0x7FFF : 0x7F));
		}
	    }
	}
    });
}

AvifMeta readMeta (const Bytes box) {
    AvifMeta meta;

    boxes (box.subspan (std::min<size_t> (4, box.size ())), [&meta] (const Bytes type, const Bytes content) {
	Reader reader { content };

	if (matches (type, 0, "idat")) {
	    meta.data = content;
	} else if (matches (type, 0, "iloc")) {
	    readLocations (content, meta);
	} else if (matches (type, 0, "iprp")) {
	    readProperties (content, meta);
	} else if (matches (type, 0, "pitm")) {
	    const auto version = reader.take (4) >> 24;
	    meta.primary = static_cast<uint32_t> (reader.take (version == 0 ? 2 : 4));
	} else if (matches (type, 0, "iinf")) {
	    const auto version = reader.take (4) >> 24;
	    reader.take (version == 0 ? 2 : 4);

	    boxes (content.subspan (std::min (reader.at, content.size ())), [&meta] (const Bytes, const Bytes entry) {
		Reader info { entry };
		const size_t idSize = info.take (4) >> 24 < 3 ? 2 : 4;
		const auto id = static_cast<uint32_t> (info.take (idSize));

		if (entry.size () >= 4 + idSize + 6) {
		    meta.items[id].type = text (entry.subspan (4 + idSize + 2, 4));
		}
	    });
	} else if (matches (type, 0, "iref") && content.size () >= 4) {
	    const size_t idSize = reader.take (4) >> 24 == 0 ? 2 : 4;

	    boxes (content.subspan (4), [&meta, idSize] (const Bytes kind, const Bytes reference) {
		Reader ids { reference };
		auto& to = meta.items[static_cast<uint32_t> (ids.take (idSize))].references[text (kind)];

		for (auto count = ids.take (2); count > 0 && !ids.done (); count--) {
		    to.push_back (static_cast<uint32_t> (ids.take (idSize)));
		}
	    });
	}
    });
    return meta;
}

/** Gives the entries of an AVIF, and no more bytes in all than the file has. */
class AvifItems {
public:
    AvifItems (const Bytes file, const AvifMeta& meta) : m_file (file), m_meta (meta), m_left (file.size ()) { }

    /** The property of this name, empty when the entry has none */
    [[nodiscard]] Bytes property (const AvifItem& item, const std::string_view name) const {
	for (const size_t index : item.properties) {
	    if (index > 0 && index <= this->m_meta.properties.size ()
		&& this->m_meta.properties[index - 1].first == name) {
		return this->m_meta.properties[index - 1].second;
	    }
	}

	return {};
    }

    /** Without tiles when any of it is missing */
    AvifPicture picture (const AvifItem& item) {
	const auto size = this->property (item, "ispe");
	AvifPicture picture { .width = number (size, 4, 4, true), .height = number (size, 8, 4, true) };

	if (item.type != "grid") {
	    this->addTile (item, picture);
	    return picture;
	}

	const auto layout = this->content (item);
	const auto tiles = item.references.find ("dimg");
	const size_t rows = number (layout, 2, 1, true) + 1;
	picture.columns = number (layout, 3, 1, true) + 1;

	if (layout.size () < 8 || tiles == item.references.end () || tiles->second.size () != rows * picture.columns) {
	    return picture;
	}

	for (const uint32_t id : tiles->second) {
	    if (const auto tile = this->m_meta.items.find (id);
		tile == this->m_meta.items.end () || !this->addTile (tile->second, picture)) {
		picture.tiles.clear ();
		break;
	    }
	}

	return picture;
    }

private:
    bool addTile (const AvifItem& item, AvifPicture& picture) {
	auto tile = item.type == "av01" ? this->content (item) : std::vector<uint8_t> ();
	return !tile.empty () && (picture.tiles.push_back (std::move (tile)), true);
    }

    /** Empty when some of it is missing */
    std::vector<uint8_t> content (const AvifItem& item) {
	const Bytes from = item.inFile ? this->m_file : this->m_meta.data;
	std::vector<uint8_t> content;

	for (const auto& [start, length] : item.extents) {
	    // no length means the rest
	    const uint64_t count = length == 0 && start < from.size () ? from.size () - start : length;

	    if (start > from.size () || count > from.size () - start || count > this->m_left) {
		return {};
	    }

	    const auto part = from.subspan (start, count);
	    content.insert (content.end (), part.begin (), part.end ());
	    this->m_left -= count;
	}

	return content;
    }

    Bytes m_file;
    const AvifMeta& m_meta;
    size_t m_left;
};

/** Whether the file is XML whose first element is an svg. */
bool isSvg (const Bytes file) {
    std::string_view text (reinterpret_cast<const char*> (file.data ()), file.size ());
    const auto skip = [&text] (const std::string_view start, const std::string_view end) -> bool {
	if (!text.starts_with (start)) {
	    return false;
	}

	const auto at = text.find (end);
	text.remove_prefix (at == std::string_view::npos ? text.size () : at + end.size ());
	return true;
    };

    skip ("\xEF\xBB\xBF", "\xBF");

    do {
	text.remove_prefix (std::min (text.find_first_not_of (" \t\r\n"), text.size ()));

	// the entities of a doctype have a > of their own
	if (text.starts_with ("<!DOCTYPE") && text.substr (0, text.find ('>')).contains ('[')) {
	    skip ("<", "]");
	    text.remove_prefix (std::min (text.find_first_not_of (" \t\r\n>"), text.size ()));
	}
    } while (skip ("<?", "?>") || skip ("<!--", "-->") || skip ("<!DOCTYPE", ">"));

    if (!text.starts_with ('<')) {
	return false;
    }

    const auto name = text.substr (1, std::min (text.find_first_of (" \t\r\n/>"), text.size ()) - 1);
    return name.substr (name.find (':') + 1) == "svg";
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

    if (matches (file, 0, "\xFF\x0A") || matches (file, 0, { "\0\0\0\x0CJXL \r\n\x87\n", 12 })) {
	return PictureType::JpegXl;
    }

    // the brands a file can be read as; one that is first of all a sequence plays as a video
    if (matches (file, 4, "ftyp") && !matches (file, 8, "avis")) {
	const size_t end = std::min<size_t> (number (file, 0, 4, true), file.size ());

	for (size_t at = 8; at + 4 <= end; at += 4) {
	    if (matches (file, at, "avif")) {
		return PictureType::Avif;
	    }
	}
    }

    return isSvg (file) ? std::optional (PictureType::Svg) : std::nullopt;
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
	case PictureType::Avif:
	case PictureType::JpegXl:
	case PictureType::Svg:
	    break;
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

Avif PictureParser::readAvif (const Bytes file) {
    Avif avif;

    boxes (file, [&] (const Bytes type, const Bytes content) {
	if (!matches (type, 0, "meta") || !avif.color.tiles.empty ()) {
	    return;
	}

	const auto meta = readMeta (content);
	const auto primary = meta.items.find (meta.primary);

	if (primary == meta.items.end ()) {
	    return;
	}

	AvifItems items (file, meta);
	avif.color = items.picture (primary->second);

	for (const auto& item : meta.items | std::views::values) {
	    const auto of = item.references.find ("auxl");

	    // also written as urn:mpeg:hevc:2015:auxid:1
	    if (of != item.references.end () && std::ranges::contains (of->second, meta.primary)) {
		const auto use = text (items.property (item, "auxC"));

		if (use.contains (":alpha") || use.contains (":auxid:1")) {
		    avif.alpha = items.picture (item);
		}
	    }
	}

	// a quarter turn to the left as often as irot says, then a mirror by imir: top to bottom, or left to right
	constexpr int ORIENTATIONS[3][4] = { { 1, 8, 3, 6 }, { 4, 5, 2, 7 }, { 2, 7, 4, 5 } };
	const auto mirror = items.property (primary->second, "imir");
	avif.orientation = ORIENTATIONS[mirror.empty () ? 0 : 1 + (mirror[0] & 1)]
				       [number (items.property (primary->second, "irot"), 0, 1, true) & 3];
    });
    return avif;
}
