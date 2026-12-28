#pragma once

#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>

#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/Data/Utils/MemoryStream.h"

inline std::shared_ptr<WallpaperEngine::Data::Utils::MemoryStream> stream (const uint8_t* data, size_t size) {
    auto bytes = std::make_unique<char[]> (size);
    if (size > 0) {
	std::memcpy (bytes.get (), data, size);
    }
    return std::make_shared<WallpaperEngine::Data::Utils::MemoryStream> (std::move (bytes), size);
}

/** A broken file may be refused with an exception. Crashes and memory errors are the bugs. */
template <typename Read> int refusalIsFine (Read read) {
    try {
	read ();
    } catch (const std::exception&) { }
    return 0;
}
