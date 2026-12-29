#pragma once

#include <map>

#include "ObjectAdapter.h"

namespace WallpaperEngine::Scripting::Adapters {
/** Layers as scripts see them, after ILayer and what extends it in Wallpaper Engine's lib.sceneScript.d.ts */
class ScriptableObjectAdapter : public ObjectAdapter {
public:
    explicit ScriptableObjectAdapter (ScriptEngine& engine, std::string name);
    ~ScriptableObjectAdapter () override;

    /** The one JavaScript object of a layer, so scripts can compare layers and keep values of their own on them */
    JSValue instantiate (ScriptableObject& object) override;
    JSValue instantiate (Data::Model::DynamicValue& value) override;

    /**
     * What a script on this property calls thisObject: the layer, or for a property of an effect an object with the
     * effect's visibility and animations
     */
    JSValue boundObject (ScriptableObject& object, const std::string& property);

    /** A script may hold on to the JavaScript object of a layer that is gone; it is empty from then on */
    void forget (const ScriptableObject& object);

private:
    JSClassExoticMethods m_exoticMethods;
    std::string m_name;
    std::map<const ScriptableObject*, JSValue> m_layers;
};
}
