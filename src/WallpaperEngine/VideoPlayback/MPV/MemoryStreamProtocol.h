#pragma once
#include "WallpaperEngine/Data/Utils/MemoryStream.h"

#include <mpv/client.h>

#include <memory>

namespace WallpaperEngine::VideoPlayback::MPV {
class GLPlayer;
struct MemoryStreamProtocol : Data::Utils::MemoryStream {
    MemoryStreamProtocol (std::unique_ptr<char[]> video, const size_t size) :
	MemoryStream (std::move (video), size), m_size (size) { }

    void registerReadCallback (mpv_handle* handle);

    size_t m_size;
};

using MemoryStreamProtocolUniquePtr = std::unique_ptr<MemoryStreamProtocol>;
using MemoryStreamProtocolSharedPtr = std::shared_ptr<MemoryStreamProtocol>;
};
