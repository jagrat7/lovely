#include "input.h"

#include "WallpaperEngine/Data/Parsers/PictureParser.h"

using namespace WallpaperEngine::Data::Parsers::PictureParser;

// FFmpeg decodes the pixels; this is what the engine reads from the file itself
extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size) {
    const Bytes file (data, size);
    const auto type = pictureType (file);

    if (!type.has_value ()) {
	return 0;
    }

    pictureHeader (file, *type);

    for (const auto& frame : webpFrames (file)) {
	webpFrameFile (frame);
    }

    if (*type == PictureType::Avif) {
	readAvif (file);
    }

    return 0;
}
