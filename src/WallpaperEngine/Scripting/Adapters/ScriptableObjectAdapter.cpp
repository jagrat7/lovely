#include "ScriptableObjectAdapter.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CRenderable.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/MotionFunctions.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Utils;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Scripting::Adapters;

#define SCRIPTABLE_OPAQUE_MAGIC 0xdeadbeef

namespace {
struct Opaque {
    unsigned int magic;
    ScriptableObjectAdapter& adapter;
    ScriptableObject* object;
};

Opaque* opaqueOf (const JSValueConst value) {
    JSClassID classId = 0;
    auto* opaque = static_cast<Opaque*> (JS_GetAnyOpaque (value, &classId));

    return opaque != nullptr && opaque->magic == SCRIPTABLE_OPAQUE_MAGIC ? opaque : nullptr;
}

ScriptableObject* objectOf (const JSValueConst value) {
    const auto* opaque = opaqueOf (value);
    return opaque != nullptr ? opaque->object : nullptr;
}

std::string textOf (JSContext* ctx, const JSValueConst value) {
    const char* text = JS_ToCString (ctx, value);
    std::string result = text != nullptr ? text : "";
    JS_FreeCString (ctx, text);
    return result;
}

using Operation = JSValue (JSContext*, JSValueConst, int, JSValueConst*, int, JSValue*);

/** Gives object the methods and values of an animation; magic is the place in the list and data goes to each call */
struct Member {
    const char* name;
    enum Kind { Method, Value, WritableValue } kind;
};

template <size_t count>
void addMembers (
    JSContext* ctx, const JSValue object, const Member (&members)[count], Operation* operation, const int length,
    JSValue* data
) {
    for (size_t i = 0; i < count; i++) {
	const auto& [name, kind] = members[i];
	const auto function = [&] (const int arguments) {
	    return JS_NewCFunctionData (ctx, operation, arguments, static_cast<int> (i), length, data);
	};

	if (kind == Member::Method) {
	    JS_DefinePropertyValueStr (ctx, object, name, function (1), JS_PROP_C_W_E);
	    continue;
	}

	const JSAtom atom = JS_NewAtom (ctx, name);
	JS_DefinePropertyGetSet (
	    ctx, object, atom, function (0), kind == Member::WritableValue ? function (1) : JS_UNDEFINED,
	    JS_PROP_ENUMERABLE
	);
	JS_FreeAtom (ctx, atom);
    }
}

double numberOf (JSContext* ctx, const int argc, JSValueConst* argv) {
    double number = 0.0;
    if (argc > 0) {
	JS_ToFloat64 (ctx, &number, argv[0]);
    }
    return std::isfinite (number) ? number : 0.0;
}

// ---- ITextureAnimation ----

enum {
    TexturePlay,
    TexturePause,
    TextureStop,
    TextureJoin,
    TextureIsPlaying,
    TextureGetFrame,
    TextureSetFrame,
    TextureGetFrameCount,
    TextureFrameCount,
    TextureDuration,
    TextureRate
};

constexpr Member TEXTURE_ANIMATION[] = {
    { "play", Member::Method },     { "pause", Member::Method },         { "stop", Member::Method },
    { "join", Member::Method },     { "isPlaying", Member::Method },     { "getFrame", Member::Method },
    { "setFrame", Member::Method }, { "getFrameCount", Member::Method }, { "frameCount", Member::Value },
    { "duration", Member::Value },  { "rate", Member::WritableValue },
};

JSValue
textureAnimation (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, const int magic, JSValue* data) {
    auto* layer = dynamic_cast<Objects::CRenderable*> (objectOf (data[0]));

    if (layer == nullptr) {
	return JS_UNDEFINED;
    }

    switch (magic) {
	case TexturePlay:
	    layer->playTextureAnimation ();
	    break;
	case TexturePause:
	    layer->pauseTextureAnimation ();
	    break;
	case TextureStop:
	    layer->stopTextureAnimation ();
	    break;
	case TextureJoin:
	    layer->joinTextureAnimation ();
	    break;
	case TextureIsPlaying:
	    return JS_NewBool (ctx, layer->isTextureAnimationPlaying ());
	case TextureGetFrame:
	    return JS_NewInt64 (ctx, static_cast<int64_t> (layer->getTextureAnimationFrame ()));
	case TextureSetFrame:
	    layer->setTextureAnimationFrame (static_cast<size_t> (std::max (0.0, numberOf (ctx, argc, argv))));
	    break;
	case TextureGetFrameCount:
	case TextureFrameCount:
	    return JS_NewInt64 (ctx, static_cast<int64_t> (layer->getTextureAnimationFrameCount ()));
	case TextureDuration:
	    return JS_NewFloat64 (ctx, layer->getAnimationTime ());
	case TextureRate:
	    if (argc == 0) {
		return JS_NewFloat64 (ctx, layer->getTextureAnimationPlayback ().rate);
	    }
	    layer->setTextureAnimationRate (numberOf (ctx, argc, argv));
	    break;
	default:
	    break;
    }

    return JS_UNDEFINED;
}

// ---- IAnimation ----

enum {
    AnimationPlay,
    AnimationPause,
    AnimationStop,
    AnimationIsPlaying,
    AnimationGetFrame,
    AnimationSetFrame,
    AnimationFps,
    AnimationFrameCount,
    AnimationDuration,
    AnimationName,
    AnimationRate
};

constexpr Member ANIMATION[] = {
    { "play", Member::Method },      { "pause", Member::Method },       { "stop", Member::Method },
    { "isPlaying", Member::Method }, { "getFrame", Member::Method },    { "setFrame", Member::Method },
    { "fps", Member::Value },        { "frameCount", Member::Value },   { "duration", Member::Value },
    { "name", Member::Value },       { "rate", Member::WritableValue },
};

DynamicValue* propertyOf (ScriptableObject* object, const std::string& name) {
    if (object == nullptr) {
	return nullptr;
    }
    const auto found = object->getProperties ().find (name);
    return found != object->getProperties ().end () ? &found->second.value : nullptr;
}

/** data is the layer and the name of the property that the timeline moves */
JSValue animation (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, const int magic, JSValue* data) {
    const auto* value = propertyOf (objectOf (data[0]), textOf (ctx, data[1]));
    auto* entry = value != nullptr ? opaqueOf (data[0])->object->getScene ().findAnimation (*value) : nullptr;

    if (entry == nullptr) {
	return JS_UNDEFINED;
    }

    const auto& timeline = *value->getAnimation ();
    const double duration = timeline.durationSeconds ();

    switch (magic) {
	case AnimationPlay:
	    if (entry->completed) {
		entry->completed = false;
		entry->started = false;
		entry->elapsedTime = 0.0;
	    }
	    entry->paused = false;
	    break;
	case AnimationPause:
	    entry->paused = true;
	    break;
	case AnimationStop:
	    entry->paused = true;
	    entry->completed = false;
	    entry->started = false;
	    entry->elapsedTime = 0.0;
	    Wallpapers::CScene::applyAnimation (*entry);
	    break;
	case AnimationIsPlaying:
	    return JS_NewBool (ctx, !entry->paused && !entry->completed);
	case AnimationGetFrame:
	    {
		const double seconds = timeline.mode == AnimationMode::Loop && duration > 0.0
		    ? std::fmod (entry->elapsedTime, duration)
		    : std::min (entry->elapsedTime, duration);
		return JS_NewFloat64 (ctx, seconds * timeline.fps);
	    }
	case AnimationSetFrame:
	    entry->elapsedTime = timeline.fps > 0.0f ? std::max (0.0, numberOf (ctx, argc, argv)) / timeline.fps : 0.0;
	    entry->completed = false;
	    Wallpapers::CScene::applyAnimation (*entry);
	    break;
	case AnimationFps:
	    return JS_NewFloat64 (ctx, timeline.fps);
	case AnimationFrameCount:
	    return JS_NewFloat64 (ctx, timeline.length);
	case AnimationDuration:
	    return JS_NewFloat64 (ctx, duration);
	case AnimationName:
	    return JS_NewString (ctx, timeline.name.c_str ());
	case AnimationRate:
	    if (argc == 0) {
		return JS_NewFloat64 (ctx, entry->rate);
	    }
	    entry->rate = numberOf (ctx, argc, argv);
	    break;
	default:
	    break;
    }

    return JS_UNDEFINED;
}

/** An animation by its own name or its property's, or without a name the one of the property the script is on */
JSValue getAnimation (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, int, JSValue* data) {
    auto* object = objectOf (data[0]);

    if (object == nullptr) {
	return JS_NULL;
    }

    const auto* running = opaqueOf (data[0])->adapter.getEngine ().getRunningModule ();
    // an effect's properties are the layer's, under a longer name
    const std::string prefix = textOf (ctx, data[1]);
    std::string property;

    if (argc > 0 && !JS_IsUndefined (argv[0])) {
	const std::string wanted = textOf (ctx, argv[0]);

	for (const auto& [name, entry] : object->getProperties ()) {
	    if (!name.starts_with (prefix) || !entry.value.getAnimation ().has_value ()) {
		continue;
	    }
	    if (entry.value.getAnimation ()->name == wanted) {
		property = name;
		break;
	    }
	    if (name == wanted || (!prefix.empty () && name.ends_with ("_" + wanted))) {
		property = name;
	    }
	}
    } else if (running != nullptr && running->object == object) {
	property = running->property;
    }

    const auto* value = propertyOf (object, property);

    if (value == nullptr || object->getScene ().findAnimation (*value) == nullptr) {
	return JS_NULL;
    }

    JSValue result = JS_NewObject (ctx);
    JSValue bound[] = { data[0], JS_NewString (ctx, property.c_str ()) };
    addMembers (ctx, result, ANIMATION, animation, 2, bound);
    JS_FreeValue (ctx, bound[1]);
    return result;
}

// ---- Layers ----

/** data is the layer and the place of the animation layer in it */
JSValue motion (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, const int magic, JSValue* data) {
    const auto* model = dynamic_cast<Objects::CModel*> (objectOf (data[0]));
    int index = 0;
    JS_ToInt32 (ctx, &index, data[1]);
    return callMotionFunction (ctx, model != nullptr ? model->getMotion (index) : nullptr, magic, argc, argv);
}

JSValue getAnimationLayer (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, int, JSValue* data) {
    const auto* model = dynamic_cast<Objects::CModel*> (objectOf (data[0]));

    if (model == nullptr || argc < 1) {
	return JS_NULL;
    }

    const auto index = JS_IsNumber (argv[0]) ? std::optional (static_cast<size_t> (numberOf (ctx, argc, argv)))
					     : model->findAnimationLayer (textOf (ctx, argv[0]));

    if (!index.has_value () || *index >= model->getAnimationLayerCount ()) {
	return JS_NULL;
    }

    JSValue result = JS_NewObject (ctx);
    JSValue bound[] = { data[0], JS_NewInt32 (ctx, static_cast<int> (*index)) };
    for (int function = 0; function < MOTION_FUNCTION_COUNT; function++) {
	JS_SetPropertyStr (
	    ctx, result, MOTION_FUNCTIONS[function], JS_NewCFunctionData (ctx, motion, 2, function, 2, bound)
	);
    }
    return result;
}

enum LayerMethod { GetTextureAnimation, GetParent, GetChildren, GetTransformMatrix, Play, Pause, Stop, IsPlaying };

JSValue layerMethod (JSContext* ctx, JSValueConst, int, JSValueConst*, const int magic, JSValue* data) {
    auto* opaque = opaqueOf (data[0]);
    auto* object = opaque != nullptr ? opaque->object : nullptr;

    if (object == nullptr) {
	return JS_UNDEFINED;
    }

    auto* sound = dynamic_cast<Objects::CSound*> (object);

    switch (magic) {
	case GetTextureAnimation:
	    {
		JSValue result = JS_NewObject (ctx);
		addMembers (ctx, result, TEXTURE_ANIMATION, textureAnimation, 1, data);
		return result;
	    }
	case GetParent:
	    {
		const auto parent = object->getObject ().parent;
		const auto* found = parent.has_value () ? object->getScene ().getObject (*parent) : nullptr;
		auto* layer = dynamic_cast<ScriptableObject*> (const_cast<CObject*> (found));
		return layer != nullptr ? opaque->adapter.instantiate (*layer) : JS_NULL;
	    }
	case GetChildren:
	    {
		JSValue result = JS_NewArray (ctx);
		uint32_t count = 0;
		for (auto* child : object->getScene ().getObjectsByRenderOrder ()) {
		    auto* layer = dynamic_cast<ScriptableObject*> (child);
		    if (layer != nullptr && child->getObject ().parent == object->getId ()) {
			JS_SetPropertyUint32 (ctx, result, count++, opaque->adapter.instantiate (*layer));
		    }
		}
		return result;
	    }
	case GetTransformMatrix:
	    {
		const glm::mat4 matrix = object->getTransformMatrix ();
		JSValue values = JS_NewArray (ctx);
		for (int i = 0; i < 16; i++) {
		    JS_SetPropertyUint32 (ctx, values, i, JS_NewFloat64 (ctx, matrix[i / 4][i % 4]));
		}
		JSValue global = JS_GetGlobalObject (ctx);
		JSValue constructor = JS_GetPropertyStr (ctx, global, "Mat4");
		JSValue result = JS_CallConstructor (ctx, constructor, 1, &values);
		JS_FreeValue (ctx, constructor);
		JS_FreeValue (ctx, global);
		JS_FreeValue (ctx, values);
		return result;
	    }
	case Play:
	    sound->play ();
	    break;
	case Pause:
	    sound->pause ();
	    break;
	case Stop:
	    sound->stop ();
	    break;
	case IsPlaying:
	    return JS_NewBool (ctx, sound->isPlaying ());
	default:
	    break;
    }

    return JS_UNDEFINED;
}

int methodNamed (const std::string_view name, const ScriptableObject& object) {
    static constexpr std::string_view NAMES[] = {
	"getTextureAnimation", "getParent", "getChildren", "getTransformMatrix", "play", "pause", "stop", "isPlaying"
    };
    const auto found = std::ranges::find (NAMES, name);
    const int method = static_cast<int> (found - std::begin (NAMES));

    if (found == std::end (NAMES) || (method >= Play && dynamic_cast<const Objects::CSound*> (&object) == nullptr)) {
	return -1;
    }

    return method;
}

/** The names of the settings that differ from the ones scripts use */
std::string settingNamed (const std::string& name) { return name == "pointsize" ? "pointSize" : name; }

JSValue layerGet (JSContext* ctx, JSValueConst self, const JSAtom atom, JSValueConst) {
    auto* opaque = opaqueOf (self);

    if (opaque == nullptr) {
	return JS_ThrowTypeError (ctx, "invalid object");
    }

    const char* text = JS_AtomToCString (ctx, atom);

    if (text == nullptr) {
	return JS_EXCEPTION;
    }

    const std::string name = text;
    JS_FreeCString (ctx, text);

    if (auto* object = opaque->object; object != nullptr) {
	auto& engine = opaque->adapter.getEngine ();

	if (name == "name") {
	    return JS_NewString (ctx, object->getObject ().name.c_str ());
	}

	if (const auto* image = dynamic_cast<const Objects::CImage*> (object); image != nullptr && name == "size") {
	    const DynamicValue size (image->getSize ());
	    return engine.copyToJs (size);
	}

	if (name == "getAnimation") {
	    JSValue data[] = { self, JS_NewString (ctx, "") };
	    JSValue result = JS_NewCFunctionData (ctx, getAnimation, 1, 0, 2, data);
	    JS_FreeValue (ctx, data[1]);
	    return result;
	}

	if (name == "getAnimationLayer" && dynamic_cast<const Objects::CModel*> (object) != nullptr) {
	    JSValue data = self;
	    return JS_NewCFunctionData (ctx, getAnimationLayer, 1, 0, 1, &data);
	}

	if (const int method = methodNamed (name, *object); method >= 0) {
	    JSValue data = self;
	    return JS_NewCFunctionData (ctx, layerMethod, 0, method, 1, &data);
	}

	if (const auto* value = propertyOf (object, settingNamed (name)); value != nullptr) {
	    // the engine keeps angles in radians
	    if (name == "angles") {
		const DynamicValue degrees (glm::degrees (value->getVec3 ()));
		return engine.copyToJs (degrees);
	    }
	    return engine.copyToJs (*value);
	}
    }

    // something a script keeps on the layer
    JSPropertyDescriptor own;

    if (JS_GetOwnProperty (ctx, &own, self, atom) > 0) {
	JS_FreeValue (ctx, own.getter);
	JS_FreeValue (ctx, own.setter);
	return own.value;
    }

    return JS_UNDEFINED;
}

int layerSet (JSContext* ctx, JSValueConst self, const JSAtom atom, JSValueConst value, JSValueConst, int) {
    const auto* opaque = opaqueOf (self);

    if (opaque == nullptr) {
	JS_ThrowTypeError (ctx, "invalid object");
	return -1;
    }

    const char* text = JS_AtomToCString (ctx, atom);

    if (text == nullptr) {
	return -1;
    }

    const std::string name = text;
    JS_FreeCString (ctx, text);
    auto* setting = propertyOf (opaque->object, settingNamed (name));

    if (setting == nullptr) {
	return JS_DefinePropertyValue (ctx, self, atom, JS_DupValue (ctx, value), JS_PROP_C_W_E) < 0 ? -1 : 1;
    }

    if (name == "angles") {
	DynamicValue degrees (glm::degrees (setting->getVec3 ()));
	if (ScriptEngine::assign (ctx, value, degrees)) {
	    setting->update (glm::radians (degrees.getVec3 ()), DynamicValue::UpdateSource::Script);
	}
    } else {
	ScriptEngine::assign (ctx, value, *setting);
    }

    return 1;
}

void layerFinalizer (JSRuntime*, const JSValueConst value) { delete opaqueOf (value); }

/** The visibility of the effect a script is on; data is the layer and the start of its properties' names */
JSValue effectVisible (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, int, JSValue* data) {
    auto* value = propertyOf (objectOf (data[0]), textOf (ctx, data[1]) + "visible");

    if (value == nullptr) {
	return JS_UNDEFINED;
    }
    if (argc == 0) {
	return JS_NewBool (ctx, value->getBool ());
    }

    ScriptEngine::assign (ctx, argv[0], *value);
    return JS_UNDEFINED;
}
} // namespace

ScriptableObjectAdapter::ScriptableObjectAdapter (ScriptEngine& engine, std::string name) :
    ObjectAdapter (engine), m_exoticMethods (), m_name (std::move (name)) {
    m_exoticMethods.get_property = layerGet;
    m_exoticMethods.set_property = layerSet;
    this->registerType (
	{
	    .class_name = m_name.c_str (),
	    .finalizer = layerFinalizer,
	    .exotic = &m_exoticMethods,
	}
    );
}

ScriptableObjectAdapter::~ScriptableObjectAdapter () {
    for (const auto& [object, layer] : this->m_layers) {
	opaqueOf (layer)->object = nullptr;
	JS_FreeValue (this->getEngine ().getContext (), layer);
    }
}

JSValue ScriptableObjectAdapter::instantiate (ScriptableObject& object) {
    auto* ctx = this->getEngine ().getContext ();

    if (const auto found = this->m_layers.find (&object); found != this->m_layers.end ()) {
	return JS_DupValue (ctx, found->second);
    }

    JSValue result = this->ObjectAdapter::instantiate (object);
    JS_SetOpaque (result, new Opaque { .magic = SCRIPTABLE_OPAQUE_MAGIC, .adapter = *this, .object = &object });
    this->m_layers.emplace (&object, JS_DupValue (ctx, result));
    return result;
}

JSValue ScriptableObjectAdapter::boundObject (ScriptableObject& object, const std::string& property) {
    JSValue layer = this->instantiate (object);

    // effect_<id>_visible and effect_<id>_<pass>_<constant>, which CImage registers
    if (!property.starts_with ("effect_")) {
	return layer;
    }

    auto* ctx = this->getEngine ().getContext ();
    const std::string prefix = property.substr (0, property.find ('_', std::string_view ("effect_").size ()) + 1);
    JSValue data[] = { layer, JS_NewString (ctx, prefix.c_str ()) };
    static constexpr Member VISIBLE[] = { { "visible", Member::WritableValue } };
    JSValue result = JS_NewObject (ctx);
    addMembers (ctx, result, VISIBLE, effectVisible, 2, data);
    JS_DefinePropertyValueStr (
	ctx, result, "getAnimation", JS_NewCFunctionData (ctx, getAnimation, 1, 0, 2, data), JS_PROP_C_W_E
    );
    JS_FreeValue (ctx, data[1]);
    JS_FreeValue (ctx, layer);
    return result;
}

void ScriptableObjectAdapter::forget (const ScriptableObject& object) {
    const auto found = this->m_layers.find (&object);

    if (found == this->m_layers.end ()) {
	return;
    }

    opaqueOf (found->second)->object = nullptr;
    JS_FreeValue (this->getEngine ().getContext (), found->second);
    this->m_layers.erase (found);
}

JSValue ScriptableObjectAdapter::instantiate (DynamicValue& value) {
    throw std::runtime_error ("Cannot create a ScriptableObject instance from a DynamicValue");
}
