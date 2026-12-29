#pragma once

#include <map>
#include <memory>
#include <string>

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Render/MotionPlayer.h"

namespace WallpaperEngine::Render::Objects {
class PuppetModel;
}

namespace WallpaperEngine::Data::Parsers {
using JSON = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class MotionParser {
public:
    /** A model object's `lwemotion`: its blends, markers, state machines and root bone. Null without. */
    static std::unique_ptr<Render::ModelMotion> parse (const JSON& it, const Render::Objects::PuppetModel& model);
    /** An animation layer's `parameters`: [{ id, value }]. */
    static std::map<std::string, UserSettingUniquePtr> parseParameters (const JSON& it, const Properties& properties);
};
} // namespace WallpaperEngine::Data::Parsers
