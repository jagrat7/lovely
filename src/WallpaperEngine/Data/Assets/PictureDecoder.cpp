#include "PictureDecoder.h"
#include "SvgPicture.h"

#include "WallpaperEngine/Data/Parsers/PictureParser.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fstream>
#include <span>
#include <stdexcept>
#include <stop_token>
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
constexpr std::uintmax_t MAX_FILE_BYTES = 512 * 1024 * 1024;
constexpr uint32_t OPAQUE = 0xFF000000;
/** The longer side given to an SVG, larger than any screen so that its shape is exact. */
constexpr double SVG_SIZE = 16384;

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

std::string tooLarge (const int64_t maxPixels) {
    return "it is too large, more than " + std::to_string (maxPixels / 1'000'000) + " megapixels";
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

CodecPtr openCodec (const AVCodecID id, const int64_t maxPixels) {
    const AVCodec* decoder = avcodec_find_decoder (id);
    CodecPtr codec (decoder != nullptr ? avcodec_alloc_context3 (decoder) : nullptr);

    if (codec == nullptr) {
	return nullptr;
    }

    codec->max_pixels = maxPixels;
    codec->thread_count = 1;
    return avcodec_open2 (codec.get (), decoder, nullptr) < 0 ? nullptr : std::move (codec);
}

/** A picture whose whole file is one packet, null when it is broken. */
FramePtr decodeFile (const AVCodecID id, const Bytes file, const int64_t maxPixels) {
    const auto codec = openCodec (id, maxPixels);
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

uint32_t premultiply (const uint32_t pixel) {
    const uint32_t alpha = pixel >> 24;

    if (alpha == 255) {
	return pixel;
    }

    if (alpha == 0) {
	return 0;
    }

    uint32_t result = alpha << 24;

    for (const int shift : { 0, 8, 16 }) {
	result |= ((pixel >> shift & 0xFF) * alpha + 127) / 255 << shift;
    }

    return result;
}

uint32_t overPremultiplied (const uint32_t top, const uint32_t bottom) {
    const uint32_t alpha = top >> 24;

    if (alpha == 255) {
	return top;
    }

    if (alpha == 0) {
	return bottom;
    }

    const uint32_t inverse = 255 - alpha;
    uint32_t mixed = 0;

    for (const int shift : { 0, 8, 16, 24 }) {
	const uint32_t channel = (top >> shift & 0xFF) + ((bottom >> shift & 0xFF) * inverse + 127) / 255;
	mixed |= std::min<uint32_t> (channel, 255) << shift;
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
 * The whole frame as premultiplied BGRA pixels, and whether any pixel is see-through. Done before
 * any scaling, which would otherwise mix in the colours of see-through pixels.
 */
std::pair<FramePtr, bool> premultiplyFrame (const AVFrame& frame) {
    FramePtr result = toPixels (frame, frame.width, frame.height);
    bool seeThrough = false;

    for (int y = 0; y < result->height; y++) {
	std::ranges::transform (
	    std::span (row (*result, y), result->width), row (*result, y), [&seeThrough] (const uint32_t pixel) {
		seeThrough = seeThrough || (pixel >> 24) != 255;
		return premultiply (pixel);
	    }
	);
    }

    return { std::move (result), seeThrough };
}

/** See-through pixels, and formats without a whole byte per pixel, which can't be cut up. */
bool needsConversion (const AVFrame& frame) {
    const auto* description = av_pix_fmt_desc_get (static_cast<AVPixelFormat> (frame.format));
    return (description->flags & (AV_PIX_FMT_FLAG_ALPHA | AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BITSTREAM)) != 0;
}

/** One picture of an AVIF, put together from its tiles, null when it is broken. */
FramePtr decodeAvif (const AvifPicture& picture, const int64_t maxPixels) {
    if (picture.tiles.size () == 1) {
	return decodeFile (AV_CODEC_ID_AV1, picture.tiles.front (), maxPixels);
    }

    if (picture.tiles.empty () || picture.width == 0 || picture.height == 0
	|| static_cast<int64_t> (picture.width) * picture.height > maxPixels) {
	return nullptr;
    }

    FramePtr whole = newFrame (static_cast<int> (picture.width), static_cast<int> (picture.height), AV_PIX_FMT_BGRA);
    int tileWidth = 0, tileHeight = 0;

    for (size_t i = 0; i < picture.tiles.size (); i++) {
	const auto tile = decodeFile (AV_CODEC_ID_AV1, picture.tiles[i], maxPixels);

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

/** An AVIF with premultiplied alpha where it has an alpha plane, null when it is broken. */
std::pair<FramePtr, bool> decodeAvif (const Avif& avif, const int64_t maxPixels) {
    auto color = decodeAvif (avif.color, maxPixels);

    if (color == nullptr || !avif.alpha.has_value ()) {
	return { std::move (color), false };
    }

    const auto alpha = decodeAvif (*avif.alpha, maxPixels);

    if (alpha == nullptr) {
	return { nullptr, false };
    }

    color = toPixels (*color, color->width, color->height);
    const auto solid = toPixels (*alpha, color->width, color->height);
    bool seeThrough = false;

    for (int y = 0; y < color->height; y++) {
	std::ranges::transform (
	    std::span (row (*color, y), color->width), std::span (row (*solid, y), color->width), row (*color, y),
	    [&seeThrough] (const uint32_t pixel, const uint32_t grey) {
		seeThrough = seeThrough || (grey & 0xFF) != 255;
		return premultiply (pixel << 8 >> 8 | grey << 24);
	    }
	);
    }

    return { std::move (color), seeThrough };
}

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

struct Decoder {
    int64_t maxPixels = 0;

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
    std::pair<FramePtr, bool> nextGifFrame () {
	const PacketPtr packet (av_packet_alloc ());
	FramePtr decoded (av_frame_alloc ());

	if (this->gif == nullptr || packet == nullptr || decoded == nullptr
	    || av_read_frame (this->gif.get (), packet.get ()) < 0
	    || avcodec_send_packet (this->codec.get (), packet.get ()) < 0
	    || avcodec_receive_frame (this->codec.get (), decoded.get ()) < 0) {
	    return { nullptr, false };
	}

	// FFmpeg already gives a frame without a usable time the tenth of a second browsers give it
	this->seconds = static_cast<double> (packet->duration) * av_q2d (this->gif->streams[0]->time_base);
	return premultiplyFrame (*decoded);
    }

    bool rewindGif (const std::filesystem::path& path) {
	AVFormatContext* opened = nullptr;
	const std::string url = "file:" + path.string ();
	this->gif.reset ();
	this->codec = openCodec (AV_CODEC_ID_GIF, this->maxPixels);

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
	const auto decoded = decodeFile (AV_CODEC_ID_WEBP, webpFrameFile (next), this->maxPixels);

	if (decoded == nullptr || static_cast<uint32_t> (decoded->width) != next.width
	    || static_cast<uint32_t> (decoded->height) != next.height) {
	    return false;
	}

	const FramePtr pixels = toPixels (*decoded, decoded->width, decoded->height);

	for (int y = 0; y < pixels->height; y++) {
	    uint32_t* to = row (*this->frame, static_cast<int> (next.y) + y) + next.x;

	    for (int x = 0; x < pixels->width; x++) {
		const uint32_t src = premultiply (row (*pixels, y)[x]);
		to[x] = next.blend ? overPremultiplied (src, to[x]) : src;
	    }
	}

	return true;
    }

    void clear (const uint32_t x, const uint32_t y, const uint32_t width, const uint32_t height) {
	for (uint32_t line = y; line < y + height; line++) {
	    std::fill_n (row (*this->frame, static_cast<int> (line)) + x, width, 0);
	}
    }
};

class FFmpegPicture final : public PictureDecoder {
public:
    bool isVideo (const std::filesystem::path& path) const override { return ::isVideo (path); }
    std::string load (const std::filesystem::path& path, int64_t maxPixels) override;
    std::vector<uint32_t> draw (const PictureFile::Part& part, int width, int height) const override;
    void advance () override;
    double frameTime () const override;

private:
    std::filesystem::path m_path;
    std::unique_ptr<Decoder> m_decoder;
};
} // namespace

std::string FFmpegPicture::load (const std::filesystem::path& path, const int64_t maxPixels) {
    this->m_path = path;
    std::ifstream stream (this->m_path, std::ios::binary | std::ios::ate);
    const auto size = stream ? static_cast<std::uintmax_t> (stream.tellg ()) : 0;

    if (!stream) {
	return std::string ("it can't be read: ") + std::strerror (errno);
    }

    if (size > MAX_FILE_BYTES) {
	return "it is too large, more than " + std::to_string (MAX_FILE_BYTES / 1024 / 1024) + " MB";
    }

    auto decoder = std::make_unique<Decoder> ();
    decoder->maxPixels = maxPixels;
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
	this->width = std::max (1, static_cast<int> (std::lround ((*svg)->width () * size)));
	this->height = std::max (1, static_cast<int> (std::lround ((*svg)->height () * size)));
	this->scalable = true;
	this->hasAlpha = true;
	decoder->file = {};
	decoder->svg = std::move (*svg);
	this->m_decoder = std::move (decoder);
	return "";
    }

    auto header = pictureHeader (decoder->file, *type);

    if (static_cast<int64_t> (header.width) * header.height > maxPixels) {
	return tooLarge (maxPixels);
    }

    if (!header.complete) {
	return "the file is cut short";
    }

    bool animated = false;
    bool seeThrough = false;

    if (*type == PictureType::Gif) {
	decoder->file = {};

	if (decoder->rewindGif (this->m_path)) {
	    std::tie (decoder->frame, seeThrough) = decoder->nextGifFrame ();
	}

	animated = decoder->frame != nullptr && decoder->nextGifFrame ().first != nullptr;

	// looking for a second frame went past the first
	if (!animated) {
	    decoder->gif.reset ();
	    decoder->codec.reset ();
	} else if (!decoder->rewindGif (this->m_path) || decoder->nextGifFrame ().first == nullptr) {
	    return "the file is broken";
	}

	seeThrough = seeThrough || animated;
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

	    seeThrough = true;
	} else if (*type == PictureType::Avif) {
	    const auto avif = readAvif (decoder->file);
	    header.orientation = avif.orientation;
	    std::tie (decoder->frame, seeThrough) = decodeAvif (avif, maxPixels);
	} else {
	    decoder->frame = decodeFile (codecFor (*type), decoder->file, maxPixels);

	    if (decoder->frame != nullptr && needsConversion (*decoder->frame)) {
		std::tie (decoder->frame, seeThrough) = premultiplyFrame (*decoder->frame);
	    }
	}

	if (!animated) {
	    decoder->frames = {};
	    decoder->file = {};
	}
    }

    if (decoder->frame == nullptr) {
	return "the file is broken";
    }

    decoder->orientation = header.orientation;
    this->width = decoder->frame->width;
    this->height = decoder->frame->height;

    if (header.orientation > 4) {
	std::swap (this->width, this->height);
    }

    this->animated = animated;
    this->hasAlpha = seeThrough;
    this->m_decoder = std::move (decoder);
    return "";
}

std::vector<uint32_t> FFmpegPicture::draw (const PictureFile::Part& part, const int width, const int height) const {
    if (const auto& svg = this->m_decoder->svg; svg != nullptr) {
	std::vector<uint32_t> pixels (static_cast<size_t> (width) * height, 0);
	const double x = svg->width () / this->width;
	const double y = svg->height () / this->height;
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
    PictureFile::Part from = part;
    from.x = mirrorX ? this->width - part.x - part.width : part.x;
    from.y = mirrorY ? this->height - part.y - part.height : part.y;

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
	    pixels[static_cast<size_t> (y) * width + x] = this->hasAlpha ? pixel : (pixel | OPAQUE);
	}
    }

    return pixels;
}

void FFmpegPicture::advance () {
    auto& decoder = *this->m_decoder;

    if (!decoder.frames.empty ()) {
	const auto& last = decoder.frames[decoder.current];
	decoder.current = (decoder.current + 1) % decoder.frames.size ();

	if (decoder.current == 0) {
	    decoder.clear (0, 0, this->width, this->height);
	} else if (last.dispose) {
	    decoder.clear (last.x, last.y, last.width, last.height);
	}

	decoder.drawWebPFrame ();
	return;
    }

    auto [next, _] = decoder.nextGifFrame ();

    if (next == nullptr && decoder.rewindGif (this->m_path)) {
	std::tie (next, std::ignore) = decoder.nextGifFrame ();
    }

    // the file can change while it plays
    if (next != nullptr && next->width == this->width && next->height == this->height) {
	decoder.frame = std::move (next);
    }
}

double FFmpegPicture::frameTime () const {
    // never zero, which would leave no end to the frames that are due
    return std::max (this->m_decoder->seconds, 0.01);
}

extern "C" PictureDecoder* lweCreatePictureDecoder () { return new FFmpegPicture (); }

extern "C" void lweFetch (const std::string& url, const std::filesystem::path& to, const std::stop_token& stop) {
    // more than any cover, less than what would fill a disk
    constexpr size_t MOST = 16 * 1024 * 1024;
    const AVIOInterruptCB interrupt {
	.callback = [] (void* token) { return static_cast<const std::stop_token*> (token)->stop_requested () ? 1 : 0; },
	.opaque = const_cast<std::stop_token*> (&stop)
    };
    AVDictionary* options = nullptr;
    av_dict_set (&options, "rw_timeout", "10000000", 0);
    av_dict_set (&options, "protocol_whitelist", "http,https,httpproxy,tls,tcp,crypto,data", 0);
    AVIOContext* source = nullptr;
    const int error = avio_open2 (&source, url.c_str (), AVIO_FLAG_READ, &interrupt, &options);
    av_dict_free (&options);

    if (error < 0) {
	char reason[AV_ERROR_MAX_STRING_SIZE] = {};
	av_strerror (error, reason, sizeof (reason));
	throw std::runtime_error (reason);
    }

    std::ofstream file (to, std::ios::binary | std::ios::trunc);
    std::array<unsigned char, 32768> part {};
    size_t size = 0;
    int length = 0;

    while (size <= MOST && (length = avio_read (source, part.data (), part.size ())) > 0) {
	file.write (reinterpret_cast<const char*> (part.data ()), length);
	size += static_cast<size_t> (length);
    }

    avio_closep (&source);

    if (!file.flush () || size == 0 || length > 0) {
	throw std::runtime_error ("it did not arrive whole");
    }
}
