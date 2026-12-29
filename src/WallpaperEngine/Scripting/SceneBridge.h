#pragma once

#include "quickjs.h"

namespace WallpaperEngine::Data::Model {
class Property;
}

namespace WallpaperEngine::Scripting {
class ScriptEngine;

/**
 * What resources/scene-api.js reaches the scene through. It knows layers by their ids, with 0 for the
 * scene itself, and leaves every object scripts see to the script side.
 */
class SceneBridge {
public:
    static JSValue create (JSContext* ctx);
    /** A user property as scripts get it */
    static JSValue userProperty (const ScriptEngine& engine, const Data::Model::Property& property);
};
} // namespace WallpaperEngine::Scripting
