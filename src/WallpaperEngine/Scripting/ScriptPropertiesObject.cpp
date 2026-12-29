#include "ScriptPropertiesObject.h"

#include "EngineObject.h"
#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <unordered_map>

using namespace WallpaperEngine::Scripting;

static uint32_t ScriptPropertiesObjectInstanceId = 0;
std::map<uint32_t, ScriptPropertiesObject&> scriptPropertiesObjectInstances;

struct OpaqueScriptPropertiesInstance {
    ScriptPropertiesObject& object;
    /** Null once the script ended: another one may still hold the object, and the value goes with its layer */
    DynamicValue* value;
    JSValue defaults;
};

static std::unordered_multimap<const DynamicValue*, OpaqueScriptPropertiesInstance*> livingProperties;

struct OpaqueScriptProperties {
    ScriptPropertiesObject& object;
    JSValue defaults;
};

JSValue scriptproperties_property_get (JSContext* ctx, JSValueConst obj_val, JSAtom atom, JSValueConst receiver) {
    JSClassID classId = 0;

    auto* container = static_cast<OpaqueScriptPropertiesInstance*> (JS_GetAnyOpaque (obj_val, &classId));

    const char* name = JS_AtomToCString (ctx, atom);

    if (name == nullptr) {
	return JS_EXCEPTION;
    }

    ScopeGuard guard ([=] { JS_FreeCString (ctx, name); });

    if (container->value == nullptr) {
	return JS_GetProperty (ctx, container->defaults, atom);
    }

    try {
	auto& properties = container->value->getProperties ();
	const auto it = properties.find (name);

	if (it == properties.end ()) {
	    return JS_GetProperty (ctx, container->defaults, atom);
	}

	return container->object.getEngine ().dynamicToJs (*it->second->value);
    } catch (const std::exception& e) {
	return JS_ThrowTypeError (ctx, "scriptProperties.%s: %s", name, e.what ());
    }
}

int scriptproperties_property_set (
    JSContext* ctx, JSValueConst obj_val, JSAtom atom, JSValueConst val, JSValueConst receiver, int flags
) {
    // A script's own copy to change: it lasts until the wallpaper starts again
    JSClassID classId = 0;
    auto* container = static_cast<OpaqueScriptPropertiesInstance*> (JS_GetAnyOpaque (obj_val, &classId));
    const char* name = JS_AtomToCString (ctx, atom);
    if (name == nullptr) {
	return -1;
    }
    ScopeGuard guard ([=] { JS_FreeCString (ctx, name); });

    if (container->value != nullptr) {
	auto& properties = container->value->getProperties ();
	if (const auto it = properties.find (name); it != properties.end ()) {
	    return ScriptEngine::jsToDynamic (ctx, val, *it->second->value) ? 1 : 0;
	}
    }
    return JS_SetProperty (ctx, container->defaults, atom, JS_DupValue (ctx, val));
}

enum Control { SliderControl, CheckboxControl, TextControl, ComboControl, ColorControl };

JSValue scriptpropertiescreator_add (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int control) {
    JSClassID classId = 0;
    const auto container = static_cast<OpaqueScriptProperties*> (JS_GetAnyOpaque (this_val, &classId));

    if (container != nullptr && argc > 0 && JS_IsObject (argv[0])) {
	JSValue name = JS_GetPropertyStr (ctx, argv[0], "name");
	const JSAtom atom = JS_ValueToAtom (ctx, name);
	JS_FreeValue (ctx, name);
	JSValue fallback = JS_GetPropertyStr (ctx, argv[0], "value");
	if (control == ComboControl && JS_IsUndefined (fallback)) {
	    JSValue options = JS_GetPropertyStr (ctx, argv[0], "options");
	    if (JS_IsArray (options)) {
		JSValue first = JS_GetPropertyUint32 (ctx, options, 0);
		if (JS_IsObject (first)) {
		    fallback = JS_GetPropertyStr (ctx, first, "value");
		}
		JS_FreeValue (ctx, first);
	    }
	    JS_FreeValue (ctx, options);
	}
	JS_SetProperty (ctx, container->defaults, atom, fallback);
	auto* module = container->object.getEngine ().getRunningModule ();
	if (module && control == ColorControl) {
	    // Text and dropdown strings may look exactly like vectors. Only a declared colour
	    // converts its stored string to a Vec3.
	    const char* key = JS_AtomToCString (ctx, atom);
	    auto& values = module->value.getProperties ();
	    if (key && values.contains (key)) {
		auto& value = *values.at (key)->value;
		glm::vec3 rgb;
		if (value.getType () == DynamicValue::String
		    && (std::istringstream (value.getString ()) >> rgb.x >> rgb.y >> rgb.z)) {
		    value.update (rgb, DynamicValue::UpdateSource::Initialization);
		}
	    }
	    JS_FreeCString (ctx, key);
	}
	if (module && getenv ("LWE_SCRIPT_CONSOLE")) {
	    static constexpr const char* kinds[] = { "slider", "bool", "text", "combo", "color" };
	    JSValue json = JS_JSONStringify (ctx, argv[0], JS_UNDEFINED, JS_UNDEFINED);
	    if (JS_IsException (json)) {
		JS_FreeValue (ctx, JS_GetException (ctx));
	    } else if (JS_IsString (json)) {
		const char* str = JS_ToCString (ctx, json);
		if (str && strlen (str) < 16384) {
		    sLog.error ("ScriptProperty [", module->key, "] ", kinds[control], ": ", str);
		}
		JS_FreeCString (ctx, str);
	    }
	    JS_FreeValue (ctx, json);
	}
	JS_FreeAtom (ctx, atom);
    }

    return JS_DupValue (ctx, this_val);
}

JSValue scriptpropertiescreator_finish (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    JSClassID classId = 0;
    const auto container = static_cast<OpaqueScriptProperties*> (JS_GetAnyOpaque (this_val, &classId));
    if (container == nullptr) {
	return JS_UNDEFINED;
    }

    // get all the properties and set the right values
    const auto* module = container->object.getEngine ().getRunningModule ();

    if (module == nullptr) {
	return JS_UNDEFINED;
    }

    // create a new object based off the properties in the dynamic value and call it a day
    JSValue result = JS_NewObjectClass (ctx, container->object.getPropertiesClassId ());
    auto* properties = new OpaqueScriptPropertiesInstance { .object = container->object,
							    .value = &module->value,
							    .defaults = JS_DupValue (ctx, container->defaults) };
    livingProperties.emplace (properties->value, properties);
    JS_SetOpaque (result, properties);

    return result;
}

void scriptpropertiescreator_finalizer (JSRuntime* rt, JSValueConst val) {
    JSClassID classId = 0;

    const auto container = static_cast<OpaqueScriptProperties*> (JS_GetAnyOpaque (val, &classId));
    if (container != nullptr) {
	JS_FreeValueRT (rt, container->defaults);
	delete container;
    }
}

void scriptproperties_finalizer (JSRuntime* rt, JSValueConst val) {
    JSClassID classId = 0;

    const auto container = static_cast<OpaqueScriptPropertiesInstance*> (JS_GetAnyOpaque (val, &classId));
    if (container != nullptr) {
	std::erase_if (livingProperties, [container] (const auto& entry) { return entry.second == container; });
	JS_FreeValueRT (rt, container->defaults);
	delete container;
    }
}

void ScriptPropertiesObject::forget (const DynamicValue& value) {
    const auto [first, last] = livingProperties.equal_range (&value);
    for (auto it = first; it != last; ++it) {
	it->second->value = nullptr;
    }
    livingProperties.erase (first, last);
}

JSValue
scriptpropertiescreator_create (JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic) {
    const auto instance = scriptPropertiesObjectInstances.find (magic);

    if (instance == scriptPropertiesObjectInstances.end ()) {
	return JS_UNDEFINED;
    }

    JSValue creator = JS_NewObjectClass (ctx, instance->second.getCreatorClassId ());

    // setup the current script properties creator
    JS_SetOpaque (creator, new OpaqueScriptProperties { .object = instance->second, .defaults = JS_NewObject (ctx) });

    return creator;
}

ScriptPropertiesObject::ScriptPropertiesObject (ScriptEngine& engine, Render::Wallpapers::CScene& scene) :
    m_scene (scene), m_engine (engine), m_instanceId (++ScriptPropertiesObjectInstanceId), m_creatorClassId (0),
    m_propertiesClassId (0) {
    scriptPropertiesObjectInstances.emplace (this->m_instanceId, *this);

    this->m_exoticMethods = {
	.get_property = scriptproperties_property_get,
	.set_property = scriptproperties_property_set,
    };
    this->m_creatorDefinition = {
	.class_name = "IScriptPropertiesCreator",
	.finalizer = scriptpropertiescreator_finalizer,
    };
    JS_NewClassID (this->m_engine.getRuntime (), &this->m_creatorClassId);
    JS_NewClass (this->m_engine.getRuntime (), this->m_creatorClassId, &this->m_creatorDefinition);
    this->m_creatorPrototype = JS_NewObject (this->m_engine.getContext ());

    this->m_propertiesDefinition = {
	.class_name = "IScriptProperties",
	.finalizer = scriptproperties_finalizer,
	.exotic = &this->m_exoticMethods,
    };
    JS_NewClassID (this->m_engine.getRuntime (), &this->m_propertiesClassId);
    JS_NewClass (this->m_engine.getRuntime (), this->m_propertiesClassId, &this->m_propertiesDefinition);
    this->m_propertiesPrototype = JS_NewObject (this->m_engine.getContext ());

    JS_DupValue (this->m_engine.getContext (), this->m_propertiesPrototype);
    JS_DupValue (this->m_engine.getContext (), this->m_creatorPrototype);

    // set properties
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addSlider",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addSlider", 0, JS_CFUNC_generic_magic,
	    SliderControl
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addCheckbox",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addCheckbox", 0, JS_CFUNC_generic_magic,
	    CheckboxControl
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addText",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addText", 0, JS_CFUNC_generic_magic, TextControl
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addCombo",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addCombo", 0, JS_CFUNC_generic_magic,
	    ComboControl
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "addColor",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_add, "addColor", 0, JS_CFUNC_generic_magic,
	    ColorControl
	),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_creatorPrototype, "finish",
	JS_NewCFunction (this->m_engine.getContext (), scriptpropertiescreator_finish, "finish", 0), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_engine.getContext (), this->m_engine.getGlobalThis (), "createScriptProperties",
	JS_NewCFunctionMagic (
	    this->m_engine.getContext (), scriptpropertiescreator_create, "createScriptProperties", 0,
	    JS_CFUNC_generic_magic, m_instanceId
	),
	JS_PROP_ENUMERABLE
    );

    JS_SetClassProto (this->m_engine.getContext (), this->m_propertiesClassId, this->m_propertiesPrototype);
    JS_SetClassProto (this->m_engine.getContext (), this->m_creatorClassId, this->m_creatorPrototype);
}

ScriptPropertiesObject::~ScriptPropertiesObject () {
    scriptPropertiesObjectInstances.erase (m_instanceId);
    JS_FreeValue (this->m_engine.getContext (), this->m_creatorPrototype);
    JS_FreeValue (this->m_engine.getContext (), this->m_propertiesPrototype);
}