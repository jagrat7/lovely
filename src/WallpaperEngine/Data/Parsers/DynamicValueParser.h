#pragma once

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Types.h"

namespace WallpaperEngine::Data::Parsers {
using json = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class DynamicValueParser {
public:
    static Model::DynamicValueUniquePtr
    parse (const json& data, const Properties& properties, bool expectColor, bool expectText = false);

    /** The clock settings of an animation, which a scene's global animations have on their own */
    static void parseOptions (const json& options, Model::AnimationTimeline& timeline);

private:
    static Model::AnimationTimeline parseAnimation (const json& data, const glm::vec4& baseValue);
};
}