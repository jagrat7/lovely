#pragma once
#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Render/CObject.h"

#include <map>
#include <optional>
#include <string>

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
class ClipPlayer;
}

namespace WallpaperEngine::Scripting {
/** An object whose properties scripts, timelines and other scripts' `thisScene.getLayer()` reach. */
class ScriptableObject : virtual public CObject {
public:
    ScriptableObject (Wallpapers::CScene& scene, const Object& object);
    virtual ~ScriptableObject ();

    /**
     * The value behind a name in the script API, or null. Effects and particle instances have names of their
     * own: `effect:<index>:<material, -1 for the effect>:<name>` and `instance:<name>`.
     */
    [[nodiscard]] DynamicValue* findProperty (const std::string& name) const;
    void registerProperty (const std::string& name, DynamicValue& value) { this->registerProperty (name, value, name); }
    /** @param key Names the property's script in messages, along with the layer's id */
    void registerProperty (const std::string& key, DynamicValue& value, const std::string& name);

    /** Where a point of the scene is on the layer, in its own pixels from the middle; nothing when beside it */
    [[nodiscard]] virtual std::optional<glm::vec3> cursorLocalPosition (const glm::vec3&) const { return std::nullopt; }

    /** The size scripts read, before the layer's scale */
    [[nodiscard]] virtual glm::vec2 getLayerSize () const { return {}; }
    /** The animation layers of a puppet or model, or null */
    [[nodiscard]] virtual Render::Objects::ClipPlayer* getClips () const { return nullptr; }

    /** Whether the cursor meets the layer, and whether it goes no further down */
    [[nodiscard]] bool takesCursor () const { return m_solid == nullptr || m_solid->getBool (); }
    [[nodiscard]] bool stopsCursor () const { return m_stops != nullptr && m_stops->getBool (); }

    /** An entry of scene.json with the values this layer has now */
    [[nodiscard]] Data::JSON::JSON describe (Data::JSON::JSON entry) const;

    /** Gives a pass of an effect a value the scene has none for. False when there is no such pass */
    bool addEffectValue (size_t effect, size_t pass, const std::string& name);

protected:
    /** The passes of the layer's effects have to be set up again */
    virtual void effectsChanged () { }
    /** The settings of a layer that bends along a path, which pictures and texts share */
    void registerPathDeform (const Data::Model::PathDeform& bend);
    /** The values of a layer's effects, and whether each shows */
    void registerEffects (const Data::Model::Image& image);
    /** The place on a flat layer of this size around its origin, turned and scaled as the layer is */
    [[nodiscard]] std::optional<glm::vec3>
    onPlane (const glm::vec3& position, const glm::vec2& center, const glm::vec2& size) const;

private:
    std::map<std::string, DynamicValue*> m_properties;
    const DynamicValue* m_solid = nullptr;
    const DynamicValue* m_stops = nullptr;
};
}
