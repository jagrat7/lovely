#include "input.h"

#include "WallpaperEngine/Data/Parsers/PackageParser.h"
#include "WallpaperEngine/FileSystem/Adapters/Package.h"

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size) {
    return refusalIsFine ([&] {
	const WallpaperEngine::FileSystem::Adapters::PackageAdapter package (
	    WallpaperEngine::Data::Parsers::PackageParser::parse (stream (data, size))
	);
	for (const auto& file : package.package->files) {
	    package.open (file->filename);
	}
    });
}
