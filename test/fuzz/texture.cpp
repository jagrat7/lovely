#include "input.h"

#include "WallpaperEngine/Data/Parsers/TextureParser.h"

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size) {
    return refusalIsFine ([&] {
	WallpaperEngine::Data::Parsers::TextureParser::parse (
	    WallpaperEngine::Data::Utils::BinaryReader (stream (data, size))
	);
    });
}
