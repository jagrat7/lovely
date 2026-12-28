#include "PictureFile.h"
#include "SvgPicture.h"

#include "WallpaperEngine/Data/Parsers/PictureParser.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string_view>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

using namespace WallpaperEngine::Data::Assets;
using namespace WallpaperEngine::Data::Parsers::PictureParser;

namespace {
/** Room for a 200 megapixel photo; more would take gigabytes to decode. */
constexpr int64_t MAX_PIXELS = int64_t { 1 } << 28;
constexpr std::uintmax_t MAX_FILE_BYTES = 512 * 1024 * 1024;
constexpr uint32_t OPAQUE = 0xFF000000;
/** The longer side given to an SVG, larger than any screen so that its shape is exact. */
constexpr double SVG_SIZE = 16384;
/** What shows through a transparent picture. */
constexpr uint32_t BACKGROUND = 0x000000;

struct Free {
    void operator() (AVFrame* frame) const { av_frame_free (&frame); }
    void operator() (AVPacket* packet) const { av_packet_free (&packet); }
    void operator() (AVCodecContext* codec) const { avcodec_free_context (&codec); }
    void operator() (AVFormatContext* format) const { avformat_close_input (&format); }
    void operator() (SwsContext* scaler) const { sws_freeContext (scaler); }
};

using FramePtr = std::unique_ptr<AVFrame, Free>;
using PacketPtr = std::unique_ptr<AVPacket, Free>;
using CodecPtr = std::unique_ptr<AVCodecContext, Free>;
using FormatPtr = std::unique_ptr<AVFormatContext, Free>;
using ScalerPtr = std::unique_ptr<SwsContext, Free>;

std::string tooLarge () {
    return "it is too large, more than " + std::to_string (MAX_PIXELS / 1'000'000) + " megapixels";
}

AVCodecID codecFor (const PictureType type) {
    switch (type) {
	case PictureType::Jpeg:
	    return AV_CODEC_ID_MJPEG;
	case PictureType::Png:
	    return AV_CODEC_ID_PNG;
	case PictureType::Bmp:
	    return AV_CODEC_ID_BMP;
	case PictureType::Gif:
	    return AV_CODEC_ID_GIF;
	case PictureType::WebP:
	    return AV_CODEC_ID_WEBP;
	case PictureType::Avif:
	    return AV_CODEC_ID_AV1;
	case PictureType::JpegXl:
	    return AV_CODEC_ID_JPEGXL;
	case PictureType::Svg:
	    break;
    }

    return AV_CODEC_ID_NONE;
}

CodecPtr openCodec (const AVCodecID id) {
    const AVCodec* decoder = avcodec_find_decoder (id);
    CodecPtr codec (decoder != nullptr ? avcodec_alloc_context3 (decoder) : nullptr);

    if (codec == nullptr) {
	return nullptr;
    }

    codec->max_pixels = MAX_PIXELS;
    codec->thread_count = 1;
    return avcodec_open2 (codec.get (), decoder, nullptr) < 0 ? nullptr : std::move (codec);
}

/** A picture whose whole file is one packet, null when it is broken. */
FramePtr decodeFile (const AVCodecID id, const Bytes file) {
    const auto codec = openCodec (id);
    const PacketPtr packet (av_packet_alloc ());
    FramePtr frame (av_frame_alloc ());

    if (codec == nullptr || packet == nullptr || frame == nullptr
	|| av_new_packet (packet.get (), static_cast<int> (file.size ())) < 0) {
	return nullptr;
    }

    std::ranges::copy (file, packet->data);

    if (avcodec_send_packet (codec.get (), packet.get ()) < 0 || avcodec_send_packet (codec.get (), nullptr) < 0
	|| avcodec_receive_frame (codec.get (), frame.get ()) < 0 || frame->decode_error_flags != 0) {
	return nullptr;
    }

    return frame;
}

FramePtr newFrame (const int width, const int height, const AVPixelFormat format) {
    FramePtr frame (av_frame_alloc ());

    if (frame != nullptr) {
	frame->width = width;
	frame->height = height;
	frame->format = format;
    }

    if (frame == nullptr || av_frame_get_buffer (frame.get (), 0) < 0) {
	throw std::runtime_error ("not enough memory for a picture of this size");
    }

    return frame;
}

/** The format without its range, which the scaler wants to be told apart. */
AVPixelFormat withoutRange (const AVPixelFormat format) {
    switch (format) {
	case AV_PIX_FMT_YUVJ420P:
	    return AV_PIX_FMT_YUV420P;
	case AV_PIX_FMT_YUVJ422P:
	    return AV_PIX_FMT_YUV422P;
	case AV_PIX_FMT_YUVJ444P:
	    return AV_PIX_FMT_YUV444P;
	case AV_PIX_FMT_YUVJ440P:
	    return AV_PIX_FMT_YUV440P;
	case AV_PIX_FMT_YUVJ411P:
	    return AV_PIX_FMT_YUV411P;
	default:
	    return format;
    }
}

uint32_t* row (const AVFrame& frame, const int y) {
    return reinterpret_cast<uint32_t*> (frame.data[0] + static_cast<ptrdiff_t> (y) * frame.linesize[0]);
}

/** Scales the part of `from` starting at x, y into the whole of `to`. */
void scale (const AVFrame& from, const PictureFile::Part& part, AVFrame& to) {
    const auto format = withoutRange (static_cast<AVPixelFormat> (from.format));
    const bool fullRange = from.color_range == AVCOL_RANGE_JPEG || format != from.format;
    ScalerPtr scaler;

    // the sharper filter reads more pixels at once than the scaler allows when shrinking a lot
    for (const int filter : { SWS_LANCZOS, SWS_BILINEAR }) {
	if (scaler == nullptr) {
	    scaler.reset (sws_getContext (
		part.width, part.height, format, to.width, to.height, static_cast<AVPixelFormat> (to.format),
		filter | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT | SWS_FULL_CHR_H_INP, nullptr, nullptr, nullptr
	    ));
	}
    }

    if (scaler == nullptr) {
	throw std::runtime_error ("cannot scale a picture of this shape");
    }

    const auto* description = av_pix_fmt_desc_get (format);
    // the matrix a file names is for its YUV; the scaler wants its own for RGB
    const bool rgb = (description->flags & AV_PIX_FMT_FLAG_RGB) != 0;
    int* fromTable = nullptr;
    int* toTable = nullptr;
    int fromRange = 0, toRange = 0, brightness = 0, contrast = 0, saturation = 0;

    if (sws_getColorspaceDetails (
	    scaler.get (), &fromTable, &fromRange, &toTable, &toRange, &brightness, &contrast, &saturation
	)
	>= 0) {
	sws_setColorspaceDetails (
	    scaler.get (), rgb ? fromTable : sws_getCoefficients (from.colorspace), fromRange != 0 || fullRange,
	    toTable, toRange, brightness, contrast, saturation
	);
    }

    const uint8_t* source[4] = {};

    std::ranges::copy (std::span (from.data, 4), source);

    for (int i = 0; i < description->nb_components; i++) {
	const auto& component = description->comp[i];
	// each plane is named by its first component
	if (component.offset != 0 || source[component.plane] != from.data[component.plane]) {
	    continue;
	}

	const bool chroma = component.plane == 1 || component.plane == 2;
	const int x = part.x >> (chroma ? description->log2_chroma_w : 0);
	const int y = part.y >> (chroma ? description->log2_chroma_h : 0);
	source[component.plane] += static_cast<ptrdiff_t> (y) * from.linesize[component.plane]
	    + static_cast<ptrdiff_t> (x) * component.step;
    }

    if (sws_scale (scaler.get (), source, from.linesize, 0, part.height, to.data, to.linesize) != to.height) {
	throw std::runtime_error ("the picture could not be scaled");
    }
}

uint32_t over (const uint32_t top, const uint32_t bottom) {
    const uint32_t alpha = top >> 24;
    uint32_t mixed = OPAQUE;

    for (const int shift : { 0, 8, 16 }) {
	const uint32_t sum = (top >> shift & 0xFF) * alpha + (bottom >> shift & 0xFF) * (255 - alpha);
	mixed |= (sum + 127) / 255 << shift;
    }

    return mixed;
}

/** The whole frame as pixels, scaled to width x height. */
FramePtr toPixels (const AVFrame& frame, const int width, const int height) {
    FramePtr pixels = newFrame (width, height, AV_PIX_FMT_BGRA);
    scale (frame, { .x = 0, .y = 0, .width = frame.width, .height = frame.height }, *pixels);
    return pixels;
}

/**
 * The whole frame as pixels over the background colour. Done before any scaling, which would
 * otherwise mix in the colours of see-through pixels.
 */
FramePtr flatten (const AVFrame& frame) {
    FramePtr flat = toPixels (frame, frame.width, frame.height);

    for (int y = 0; y < flat->height; y++) {
	std::ranges::transform (std::span (row (*flat, y), flat->width), row (*flat, y), [] (const uint32_t pixel) {
	    return over (pixel, BACKGROUND);
	});
    }

    return flat;
}

/** See-through pixels, and formats without a whole byte per pixel, which can't be cut up. */
bool needsFlattening (const AVFrame& frame) {
    const auto* description = av_pix_fmt_desc_get (static_cast<AVPixelFormat> (frame.format));
    return (description->flags & (AV_PIX_FMT_FLAG_ALPHA | AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BITSTREAM)) != 0;
}

/** One picture of an AVIF, put together from its tiles, null when it is broken. */
FramePtr decodeAvif (const AvifPicture& picture) {
    if (picture.tiles.size () == 1) {
	return decodeFile (AV_CODEC_ID_AV1, picture.tiles.front ());
    }

    if (picture.tiles.empty () || picture.width == 0 || picture.height == 0
	|| static_cast<int64_t> (picture.width) * picture.height > MAX_PIXELS) {
	return nullptr;
    }

    FramePtr whole = newFrame (static_cast<int> (picture.width), static_cast<int> (picture.height), AV_PIX_FMT_BGRA);
    int tileWidth = 0, tileHeight = 0;

    for (size_t i = 0; i < picture.tiles.size (); i++) {
	const auto tile = decodeFile (AV_CODEC_ID_AV1, picture.tiles[i]);

	if (i == 0 && tile != nullptr) {
	    tileWidth = tile->width;
	    tileHeight = tile->height;
	}

	const int64_t rows = static_cast<int64_t> (picture.tiles.size ()) / picture.columns;

	if (tile == nullptr || tile->width != tileWidth || tile->height != tileHeight
	    || static_cast<int64_t> (tileWidth) * picture.columns < whole->width || tileHeight * rows < whole->height) {
	    return nullptr;
	}

	const auto x = static_cast<int64_t> (i % picture.columns) * tileWidth;
	const auto y = static_cast<int64_t> (i / picture.columns) * tileHeight;

	// the last tiles can reach past the picture
	if (x < whole->width && y < whole->height) {
	    const auto pixels = toPixels (*tile, tileWidth, tileHeight);
	    const auto width = std::min<int64_t> (tileWidth, whole->width - x);

	    for (int line = 0; line < std::min<int64_t> (tileHeight, whole->height - y); line++) {
		std::copy_n (row (*pixels, line), width, row (*whole, static_cast<int> (y) + line) + x);
	    }
	}
    }

    return whole;
}

/** An AVIF over the background colour where it is see-through, null when it is broken. */
FramePtr decodeAvif (const Avif& avif) {
    auto color = decodeAvif (avif.color);

    if (color == nullptr || !avif.alpha.has_value ()) {
	return color;
    }

    const auto alpha = decodeAvif (*avif.alpha);

    if (alpha == nullptr) {
	return nullptr;
    }

    color = toPixels (*color, color->width, color->height);
    const auto solid = toPixels (*alpha, color->width, color->height);

    for (int y = 0; y < color->height; y++) {
	std::ranges::transform (
	    std::span (row (*color, y), color->width), std::span (row (*solid, y), color->width), row (*color, y),
	    [] (const uint32_t pixel, const uint32_t grey) { return over (pixel << 8 >> 8 | grey << 24, BACKGROUND); }
	);
    }

    return color;
}

/** Whether FFmpeg finds a video in the file, by its content and without its name. */
bool isVideo (const std::filesystem::path& path) {
    AVIOContext* file = nullptr;
    const std::string url = "file:" + path.string ();

    if (avio_open (&file, url.c_str (), AVIO_FLAG_READ) < 0) {
	return false;
    }

    const AVInputFormat* container = nullptr;
    const bool known = av_probe_input_buffer2 (file, &container, "", nullptr, 0, 0) >= 0 && container != nullptr;
    avio_closep (&file);

    // FFmpeg also plays plain text and pictures of other types as if they were videos
    if (!known || std::string_view (container->name) == "tty" || strstr (container->name, "_pipe") != nullptr) {
	return false;
    }

    AVFormatContext* opened = nullptr;
    AVDictionary* options = nullptr;
    // a playlist must not send the engine to the network
    av_dict_set (&options, "protocol_whitelist", "file", 0);
    const bool open = avformat_open_input (&opened, url.c_str (), container, &options) >= 0;
    av_dict_free (&options);

    if (!open) {
	return false;
    }

    const FormatPtr format (opened);

    if (avformat_find_stream_info (format.get (), nullptr) < 0) {
	return false;
    }

    return std::ranges::any_of (std::span (format->streams, format->nb_streams), [] (const AVStream* stream) {
	// the cover of a song is a video stream too
	return stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && stream->codecpar->width > 0
	    && (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0
	    && avcodec_find_decoder (stream->codecpar->codec_id) != nullptr;
    });
}
} // namespace

struct PictureFile::Decoder {
    /** instead of a frame */
    std::unique_ptr<SvgPicture> svg;

    /** the frame on show, and the way up it is stored */
    FramePtr frame;
    int orientation = 1;
    /** how long the frame stays */
    double seconds = 0;

    /** an animated WebP: the file, its frames and the one on show */
    std::vector<uint8_t> file;
    std::vector<WebPFrame> frames;
    size_t current = 0;

    /** a GIF */
    FormatPtr gif;
    CodecPtr codec;

    /** null at the end of the file, and for a frame that can't be decoded */
    FramePtr nextGifFrame () {
	const PacketPtr packet (av_packet_alloc ());
	FramePtr decoded (av_frame_alloc ());

	if (this->gif == nullptr || packet == nullptr || decoded == nullptr
	    || av_read_frame (this->gif.get (), packet.get ()) < 0
	    || avcodec_send_packet (this->codec.get (), packet.get ()) < 0
	    || avcodec_receive_frame (this->codec.get (), decoded.get ()) < 0) {
	    return nullptr;
	}

	// FFmpeg already gives a frame without a usable time the tenth of a second browsers give it
	this->seconds = static_cast<double> (packet->duration) * av_q2d (this->gif->streams[0]->time_base);
	return flatten (*decoded);
    }

    bool rewindGif (const std::filesystem::path& path) {
	AVFormatContext* opened = nullptr;
	const std::string url = "file:" + path.string ();
	this->gif.reset ();
	this->codec = openCodec (AV_CODEC_ID_GIF);

	if (this->codec == nullptr
	    || avformat_open_input (&opened, url.c_str (), av_find_input_format ("gif"), nullptr) < 0) {
	    return false;
	}

	this->gif.reset (opened);
	return this->gif->nb_streams > 0;
    }

    /** puts the current WebP frame on the picture; false when it can't be decoded */
    bool drawWebPFrame () {
	const auto& next = this->frames[this->current];
	// browsers take a time this short as unset
	this->seconds = next.milliseconds <= 10 ? 0.1 : next.milliseconds / 1000.0;
	const auto decoded = decodeFile (AV_CODEC_ID_WEBP, webpFrameFile (next));

	if (decoded == nullptr || static_cast<uint32_t> (decoded->width) != next.width
	    || static_cast<uint32_t> (decoded->height) != next.height) {
	    return false;
	}

	const FramePtr pixels = toPixels (*decoded, decoded->width, decoded->height);

	for (int y = 0; y < pixels->height; y++) {
	    uint32_t* to = row (*this->frame, static_cast<int> (next.y) + y) + next.x;

	    for (int x = 0; x < pixels->width; x++) {
		to[x] = over (row (*pixels, y)[x], next.blend ? to[x] : BACKGROUND);
	    }
	}

	return true;
    }

    void clear (const uint32_t x, const uint32_t y, const uint32_t width, const uint32_t height) {
	for (uint32_t line = y; line < y + height; line++) {
	    std::fill_n (row (*this->frame, static_cast<int> (line)) + x, width, OPAQUE | BACKGROUND);
	}
    }
};

PictureFile::PictureFile (std::filesystem::path path) : m_path (std::move (path)) { }

PictureFile::~PictureFile () = default;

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

    std::ifstream file (path, std::ios::binary);

    if (!file) {
	return std::unexpected (std::string ("it can't be read: ") + std::strerror (errno));
    }

    std::vector<uint8_t> start (TYPE_BYTES);
    file.read (reinterpret_cast<char*> (start.data ()), static_cast<std::streamsize> (start.size ()));
    start.resize (static_cast<size_t> (file.gcount ()));

    if (!pictureType (start).has_value ()) {
	if (start.empty ()) {
	    return std::unexpected ("the file is empty");
	}

	if (!isVideo (path)) {
	    return std::unexpected (
		"it is not a JPG, PNG, BMP, GIF, WebP, AVIF, JPEG XL, SVG or video file, or it is broken"
	    );
	}

	return nullptr;
    }

    const std::shared_ptr<PictureFile> picture (new PictureFile (path));

    try {
	if (const auto reason = picture->load (); !reason.empty ()) {
	    return std::unexpected (reason);
	}
    } catch (const std::exception& e) {
	return std::unexpected (e.what ());
    }

    return picture;
}

std::string PictureFile::load () {
    std::ifstream stream (this->m_path, std::ios::binary | std::ios::ate);
    const auto size = stream ? static_cast<std::uintmax_t> (stream.tellg ()) : 0;

    if (!stream) {
	return std::string ("it can't be read: ") + std::strerror (errno);
    }

    if (size > MAX_FILE_BYTES) {
	return "it is too large, more than " + std::to_string (MAX_FILE_BYTES / 1024 / 1024) + " MB";
    }

    auto decoder = std::make_unique<Decoder> ();
    decoder->file.resize (size);
    stream.seekg (0);

    if (!stream.read (reinterpret_cast<char*> (decoder->file.data ()), static_cast<std::streamsize> (size))) {
	return std::string ("it can't be read: ") + std::strerror (errno);
    }

    const auto type = pictureType (decoder->file);

    if (!type.has_value ()) {
	return "it is not a picture any more";
    }

    if (*type == PictureType::Svg) {
	auto svg = SvgPicture::read (decoder->file);

	if (!svg.has_value ()) {
	    return svg.error ();
	}

	// some of what is wrong with an SVG only shows when it is drawn
	std::vector<uint32_t> trial (64 * 64);
	(*svg)->draw ({ .x = 0, .y = 0, .width = (*svg)->width (), .height = (*svg)->height () }, trial, 64, 64);

	const double size = SVG_SIZE / std::max ((*svg)->width (), (*svg)->height ());
	this->m_width = std::max (1, static_cast<int> (std::lround ((*svg)->width () * size)));
	this->m_height = std::max (1, static_cast<int> (std::lround ((*svg)->height () * size)));
	this->m_scalable = true;
	decoder->file = {};
	decoder->svg = std::move (*svg);
	this->m_decoder = std::move (decoder);
	return "";
    }

    auto header = pictureHeader (decoder->file, *type);

    if (static_cast<int64_t> (header.width) * header.height > MAX_PIXELS) {
	return tooLarge ();
    }

    if (!header.complete) {
	return "the file is cut short";
    }

    bool animated = false;

    if (*type == PictureType::Gif) {
	decoder->file = {};

	if (decoder->rewindGif (this->m_path)) {
	    decoder->frame = decoder->nextGifFrame ();
	}

	animated = decoder->frame != nullptr && decoder->nextGifFrame () != nullptr;

	// looking for a second frame went past the first
	if (!animated) {
	    decoder->gif.reset ();
	    decoder->codec.reset ();
	} else if (!decoder->rewindGif (this->m_path) || decoder->nextGifFrame () == nullptr) {
	    return "the file is broken";
	}
    } else {
	if (*type == PictureType::WebP) {
	    decoder->frames = webpFrames (decoder->file);
	}

	if (!decoder->frames.empty ()) {
	    for (const auto& frame : decoder->frames) {
		if (static_cast<uint64_t> (frame.x) + frame.width > header.width
		    || static_cast<uint64_t> (frame.y) + frame.height > header.height) {
		    return "the file is broken";
		}
	    }

	    decoder->frame
		= newFrame (static_cast<int> (header.width), static_cast<int> (header.height), AV_PIX_FMT_BGRA);
	    decoder->clear (0, 0, header.width, header.height);
	    animated = decoder->frames.size () > 1;

	    if (!decoder->drawWebPFrame ()) {
		return "the file is broken";
	    }
	} else if (*type == PictureType::Avif) {
	    const auto avif = readAvif (decoder->file);
	    header.orientation = avif.orientation;
	    decoder->frame = decodeAvif (avif);
	} else {
	    decoder->frame = decodeFile (codecFor (*type), decoder->file);
	}

	if (!animated) {
	    decoder->frames = {};
	    decoder->file = {};
	}
    }

    if (decoder->frame == nullptr) {
	return "the file is broken";
    }

    if (needsFlattening (*decoder->frame)) {
	decoder->frame = flatten (*decoder->frame);
    }

    decoder->orientation = header.orientation;
    this->m_width = decoder->frame->width;
    this->m_height = decoder->frame->height;

    if (header.orientation > 4) {
	std::swap (this->m_width, this->m_height);
    }

    this->m_animated = animated;
    this->m_decoder = std::move (decoder);
    return "";
}

std::vector<uint32_t> PictureFile::draw (const Part& part, const int width, const int height) {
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

    if (const auto& svg = this->m_decoder->svg; svg != nullptr) {
	std::vector<uint32_t> pixels (static_cast<size_t> (width) * height, OPAQUE | BACKGROUND);
	const double x = svg->width () / this->m_width;
	const double y = svg->height () / this->m_height;
	svg->draw (
	    { .x = part.x * x, .y = part.y * y, .width = part.width * x, .height = part.height * y }, pixels, width,
	    height
	);
	return pixels;
    }

    // the stored picture is the upright one turned a quarter first, then mirrored either way
    const AVFrame& stored = *this->m_decoder->frame;
    const int orientation = this->m_decoder->orientation;
    const bool turned = orientation > 4;
    const bool mirrorX = orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7;
    const bool mirrorY = orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8;
    Part from = part;
    from.x = mirrorX ? this->m_width - part.x - part.width : part.x;
    from.y = mirrorY ? this->m_height - part.y - part.height : part.y;

    if (turned) {
	std::swap (from.x, from.y);
	std::swap (from.width, from.height);
    }

    // a part can only start where the colour planes have a pixel; what that adds is cut off below
    const auto* description = av_pix_fmt_desc_get (static_cast<AVPixelFormat> (stored.format));
    const int extraX = from.x & ((1 << description->log2_chroma_w) - 1);
    const int extraY = from.y & ((1 << description->log2_chroma_h) - 1);
    const int toWidth = turned ? height : width;
    const int toHeight = turned ? width : height;
    const auto cutX = static_cast<int> (std::lround (static_cast<double> (extraX) * toWidth / from.width));
    const auto cutY = static_cast<int> (std::lround (static_cast<double> (extraY) * toHeight / from.height));
    from = { .x = from.x - extraX, .y = from.y - extraY, .width = from.width + extraX, .height = from.height + extraY };

    const FramePtr scaled = newFrame (toWidth + cutX, toHeight + cutY, AV_PIX_FMT_BGRA);
    scale (stored, from, *scaled);

    std::vector<uint32_t> pixels (static_cast<size_t> (width) * height);

    for (int y = 0; y < height; y++) {
	const int fromY = mirrorY ? height - 1 - y : y;

	for (int x = 0; x < width; x++) {
	    const int fromX = mirrorX ? width - 1 - x : x;
	    const uint32_t pixel
		= turned ? row (*scaled, fromX + cutY)[fromY + cutX] : row (*scaled, fromY + cutY)[fromX + cutX];
	    pixels[static_cast<size_t> (y) * width + x] = pixel | OPAQUE;
	}
    }

    return pixels;
}

void PictureFile::advance () {
    auto& decoder = *this->m_decoder;

    if (!decoder.frames.empty ()) {
	const auto& last = decoder.frames[decoder.current];
	decoder.current = (decoder.current + 1) % decoder.frames.size ();

	if (decoder.current == 0) {
	    decoder.clear (0, 0, this->m_width, this->m_height);
	} else if (last.dispose) {
	    decoder.clear (last.x, last.y, last.width, last.height);
	}

	decoder.drawWebPFrame ();
	return;
    }

    auto next = decoder.nextGifFrame ();

    if (next == nullptr && decoder.rewindGif (this->m_path)) {
	next = decoder.nextGifFrame ();
    }

    // the file can change while it plays
    if (next != nullptr && next->width == this->m_width && next->height == this->m_height) {
	decoder.frame = std::move (next);
    }
}

double PictureFile::frameTime () const {
    // never zero, which would leave no end to the frames that are due
    return std::max (this->m_decoder->seconds, 0.01);
}

void PictureFile::dropPixels () { this->m_decoder.reset (); }
