#pragma once

#include <vector>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Data::Parsers {
using JSON = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class CameraParser {
public:
    static std::unique_ptr<CameraObject> parse (const JSON& it, const Project& project, ObjectData base);
    /** The `paths` of a file under scripts/; empty when it is missing or broken. */
    static std::vector<CameraPath> parsePaths (const std::string& file, const Project& project);
    /** One path: keyed channels, or the timed transforms of scenes from before camera layers. */
    static std::optional<CameraPath> parsePath (const JSON& it);
};
} // namespace WallpaperEngine::Data::Parsers
