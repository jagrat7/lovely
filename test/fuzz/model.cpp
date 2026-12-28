#include "input.h"

#include <string>
#include <vector>

#include "WallpaperEngine/Render/Objects/PuppetModel.h"

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size) {
    const std::vector<char> bytes (data, data + size);
    return refusalIsFine ([&] {
	for (const bool model3D : { false, true }) {
	    std::string error;
	    WallpaperEngine::Render::Objects::PuppetModel::parse (bytes, error, model3D);
	}
    });
}
