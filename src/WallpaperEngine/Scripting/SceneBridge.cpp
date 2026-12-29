#include "SceneBridge.h"

#include "MotionFunctions.h"
#include "ScriptEngine.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Render/CTexture.h"
#include "WallpaperEngine/Render/Objects/CCamera.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CLight.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

extern float g_Time;

namespace {
/** The arguments of a call, read as the types they should be */
class Call {
public:
    Call (JSContext* ctx, const int argc, JSValueConst* argv) :
	ctx (ctx), engine (*static_cast<ScriptEngine*> (JS_GetContextOpaque (ctx))), scene (engine.getScene ()),
	m_count (argc), m_values (argv) { }

    [[nodiscard]] bool has (const int index) const { return index < m_count && !JS_IsUndefined (m_values[index]); }
    [[nodiscard]] JSValueConst value (const int index) const { return has (index) ? m_values[index] : JS_UNDEFINED; }
    [[nodiscard]] int count () const { return m_count; }
    [[nodiscard]] JSValueConst* from (const int index) const { return m_values + index; }
    [[nodiscard]] double number (const int index) const {
	double number = 0.0;
	if (has (index) && JS_ToFloat64 (ctx, &number, m_values[index]) < 0) {
	    JS_FreeValue (ctx, JS_GetException (ctx));
	}
	return std::isfinite (number) ? number : 0.0;
    }
    [[nodiscard]] int integer (const int index) const {
	return static_cast<int> (std::clamp (this->number (index), -2147483648.0, 2147483647.0));
    }
    [[nodiscard]] bool truth (const int index) const { return has (index) && JS_ToBool (ctx, m_values[index]) > 0; }
    [[nodiscard]] std::string text (const int index) const {
	const char* text = has (index) ? JS_ToCString (ctx, m_values[index]) : nullptr;
	std::string result = text == nullptr ? "" : text;
	JS_FreeCString (ctx, text);
	return result;
    }
    /** The layer whose id is the first argument */
    [[nodiscard]] ScriptableObject* layer () const { return scene.getLayer (this->integer (0)); }
    template <typename T> [[nodiscard]] T* layerAs () const { return dynamic_cast<T*> (this->layer ()); }

    JSContext* ctx;
    ScriptEngine& engine;
    Wallpapers::CScene& scene;

private:
    int m_count;
    JSValueConst* m_values;
};

JSValue text (const Call& call, const std::string& value) {
    return JS_NewStringLen (call.ctx, value.data (), value.size ());
}

template <typename Range, typename Make> JSValue list (const Call& call, const Range& range, const Make& make) {
    JSValue result = JS_NewArray (call.ctx);
    uint32_t index = 0;
    for (const auto& item : range) {
	JS_SetPropertyUint32 (call.ctx, result, index++, make (item));
    }
    return result;
}

JSValue ids (const Call& call, const std::vector<int>& layers) {
    return list (call, layers, [&] (const int id) { return JS_NewInt32 (call.ctx, id); });
}

// ---- Scripts ---------------------------------------------------------------------------------------------

/** The running script, for callbacks that have to run as it later */
JSValue owner (const Call& call) {
    const auto* running = call.engine.getRunningModule ();
    return running == nullptr ? JS_UNDEFINED : text (call, running->key);
}
JSValue enter (const Call& call) { return JS_NewBool (call.ctx, call.engine.activate (call.text (0))); }
JSValue owns (const Call& call) { return JS_NewBool (call.ctx, call.engine.hasScript (call.text (0))); }
JSValue report (const Call& call) {
    JS_Throw (call.ctx, JS_DupValue (call.ctx, call.value (1)));
    ScriptEngine::logException (call.ctx, call.text (0).c_str ());
    return JS_UNDEFINED;
}
/** The property the running script is on */
JSValue property (const Call& call) {
    const auto* running = call.engine.getRunningModule ();
    return running == nullptr ? JS_UNDEFINED : text (call, running->property);
}

// ---- Properties ------------------------------------------------------------------------------------------

JSValue get (const Call& call) {
    const auto* layer = call.layer ();
    if (layer == nullptr) {
	return JS_UNDEFINED;
    }
    const std::string name = call.text (1);
    if (const auto* value = layer->findProperty (name)) {
	return call.engine.dynamicToJs (*value);
    }
    if (name == "name") {
	return text (call, layer->getObject ().name);
    }
    return name == "size" ? call.engine.makeVector (glm::vec4 (layer->getLayerSize (), 0.0f, 0.0f), 2) : JS_UNDEFINED;
}

JSValue set (const Call& call) {
    const auto* layer = call.layer ();
    auto* value = layer != nullptr ? layer->findProperty (call.text (1)) : nullptr;
    // whatever a script gives a switch counts as in any condition
    if (value != nullptr && value->getType () == DynamicValue::Boolean && call.has (2) && !JS_IsNull (call.value (2))) {
	value->update (call.truth (2), DynamicValue::UpdateSource::Script);
	return JS_TRUE;
    }
    return JS_NewBool (call.ctx, value != nullptr && ScriptEngine::jsToDynamic (call.ctx, call.value (2), *value));
}

std::string effectProperty (const Call& call) {
    return "effect:" + std::to_string (call.integer (1)) + ":" + std::to_string (call.integer (2)) + ":"
	+ call.text (3);
}

JSValue getMaterial (const Call& call) {
    const auto* layer = call.layer ();
    const auto* value = layer != nullptr ? layer->findProperty (effectProperty (call)) : nullptr;
    return value == nullptr || value->getType () == DynamicValue::Null ? JS_UNDEFINED
								       : call.engine.dynamicToJs (*value);
}

JSValue setMaterial (const Call& call) {
    auto* layer = call.layer ();
    if (layer == nullptr) {
	return JS_FALSE;
    }
    const auto name = effectProperty (call);
    auto* value = layer->findProperty (name);
    const bool fits = JS_IsNumber (call.value (4)) || JS_IsObject (call.value (4));
    if (value == nullptr && fits && call.integer (2) >= 0
	&& layer->addEffectValue (call.integer (1), call.integer (2), call.text (3))) {
	value = layer->findProperty (name);
    }
    return JS_NewBool (call.ctx, value != nullptr && ScriptEngine::jsToDynamic (call.ctx, call.value (4), *value));
}

JSValue effects (const Call& call) {
    const auto* layer = call.layer ();
    const auto* image = layer != nullptr && layer->getId () != 0 ? effectImage (layer->getObject ()) : nullptr;
    if (image == nullptr) {
	return JS_NewArray (call.ctx);
    }
    return list (call, image->effects, [&] (const auto& effect) {
	JSValue result = JS_NewObject (call.ctx);
	JS_SetPropertyStr (call.ctx, result, "name", text (call, effect->name));
	JS_SetPropertyStr (call.ctx, result, "materials", list (call, effect->effect->passes, [&] (const auto& pass) {
			       const bool draws = pass->material.has_value () && *pass->material != nullptr;
			       return text (call, draws ? (*pass->material)->filename : std::string ());
			   }));
	return result;
    });
}

// ---- Animations ------------------------------------------------------------------------------------------

JSValue animations (const Call& call) {
    const auto* layer = call.layer ();
    std::vector<const AnimationPlayer::Animation*> own;
    for (const auto& animation : call.scene.getAnimations ().getAnimations ()) {
	if (layer != nullptr && animation.object == layer) {
	    own.push_back (&animation);
	}
    }
    return list (call, own, [&] (const auto* animation) {
	JSValue result = JS_NewObject (call.ctx);
	JS_SetPropertyStr (call.ctx, result, "handle", JS_NewInt32 (call.ctx, animation->handle));
	JS_SetPropertyStr (call.ctx, result, "property", text (call, animation->property));
	JS_SetPropertyStr (call.ctx, result, "name", text (call, animation->clock->getName ()));
	return result;
    });
}

JSValue animation (const Call& call) {
    auto* clock = call.scene.getAnimations ().getClock (call.integer (0));
    const auto verb = call.text (1);
    if (clock == nullptr) {
	return JS_UNDEFINED;
    }
    if (verb == "rate" && call.has (2)) {
	clock->rate = call.number (2);
    } else if (verb == "play") {
	clock->play ();
    } else if (verb == "pause") {
	clock->pause ();
    } else if (verb == "stop") {
	clock->stop ();
    } else if (verb == "setFrame") {
	clock->setFrame (call.number (2));
    } else if (verb == "isPlaying") {
	return JS_NewBool (call.ctx, clock->isPlaying ());
    } else if (verb == "name") {
	return text (call, clock->getName ());
    } else {
	const double fps = clock->getFps ();
	return JS_NewFloat64 (
	    call.ctx,
	    verb == "getFrame"         ? clock->getFrame ()
		: verb == "fps"        ? fps
		: verb == "frameCount" ? clock->getLength ()
		: verb == "duration"   ? (fps > 0.0 ? clock->getLength () / fps : 0.0)
				       : clock->rate
	);
    }
    return JS_UNDEFINED;
}

Objects::ClipPlayer* clipsOf (const Call& call) {
    const auto* layer = call.layer ();
    return layer == nullptr ? nullptr : layer->getClips ();
}

JSValue clips (const Call& call) {
    const auto* player = clipsOf (call);
    return player == nullptr
	? JS_NewArray (call.ctx)
	: list (call, player->getLayers (), [&] (const auto& layer) { return JS_NewInt32 (call.ctx, layer.handle); });
}

JSValue clip (const Call& call) {
    auto* player = clipsOf (call);
    auto* layer = player == nullptr ? nullptr : player->find (call.integer (1));
    const auto verb = call.text (2);
    const bool writes = call.has (3);
    if (layer == nullptr) {
	return JS_UNDEFINED;
    }
    auto& settings = *layer->settings;
    constexpr auto source = DynamicValue::UpdateSource::Script;
    const auto number = [&] (DynamicValue& value) {
	if (writes) {
	    value.update (static_cast<float> (call.number (3)), source);
	}
	return JS_NewFloat64 (call.ctx, value.getFloat ());
    };
    const auto flag = [&] (bool& value) {
	value = writes ? call.truth (3) : value;
	return JS_NewBool (call.ctx, value);
    };
    if (verb == "play") {
	layer->play ();
    } else if (verb == "pause") {
	layer->playing = false;
    } else if (verb == "stop") {
	layer->stop ();
    } else if (verb == "isPlaying") {
	return JS_NewBool (call.ctx, layer->playing);
    } else if (verb == "getFrame") {
	return JS_NewFloat64 (call.ctx, layer->getFrame ());
    } else if (verb == "setFrame") {
	layer->setFrame (static_cast<float> (call.number (3)));
    } else if (verb == "name") {
	layer->name = writes ? call.text (3) : layer->name;
	return text (call, layer->name);
    } else if (verb == "fps") {
	return JS_NewFloat64 (call.ctx, layer->clip == nullptr ? 0.0 : layer->clip->fps);
    } else if (verb == "frameCount") {
	return JS_NewUint32 (call.ctx, layer->clip == nullptr ? 0 : layer->clip->frameCount);
    } else if (verb == "duration") {
	return JS_NewFloat64 (call.ctx, layer->clip == nullptr ? 0.0 : layer->clip->frameCount / layer->clip->fps);
    } else if (verb == "rate") {
	return number (*settings.rate->value);
    } else if (verb == "blend") {
	return number (*settings.blend->value);
    } else if (verb == "visible") {
	if (writes) {
	    settings.visible->value->update (call.truth (3), source);
	}
	return JS_NewBool (call.ctx, settings.visible->value->getBool ());
    } else if (verb == "additive") {
	return flag (settings.additive);
    } else if (verb == "blendin") {
	return flag (settings.blendIn);
    } else if (verb == "blendout") {
	return flag (settings.blendOut);
    } else if (verb == "blendtime") {
	settings.blendTime = writes ? static_cast<float> (call.number (3)) : settings.blendTime;
	return JS_NewFloat64 (call.ctx, settings.blendTime);
    }
    return JS_UNDEFINED;
}

/** What IAnimationLayer has for blend animations and state machines: the function's place, and its arguments */
JSValue motion (const Call& call) {
    auto* player = clipsOf (call);
    auto* layer = player == nullptr ? nullptr : player->find (call.integer (1));
    const auto motion = layer == nullptr ? nullptr : layer->motion.get ();
    return callMotionFunction (
	call.ctx, motion == nullptr ? nullptr : &motion->player, call.integer (2), std::max (0, call.count () - 3),
	call.from (3)
    );
}

JSValue addClip (const Call& call) {
    auto* player = clipsOf (call);
    const auto settings = Data::JSON::JSON::parse (call.text (1), nullptr, false);
    const auto* layer = player != nullptr && settings.is_object () ? player->add (settings, call.truth (2)) : nullptr;
    return JS_NewInt32 (call.ctx, layer == nullptr ? 0 : layer->handle);
}

JSValue removeClip (const Call& call) {
    auto* player = clipsOf (call);
    return JS_NewBool (call.ctx, player != nullptr && player->remove (call.integer (1)));
}

// ---- Textures, sounds and particles -----------------------------------------------------------------------

JSValue texture (const Call& call) {
    auto* layer = call.layerAs<Objects::CImage> ();
    const auto verb = call.text (1);
    if (layer == nullptr || !layer->hasTextureAnimation ()) {
	return JS_NewInt32 (call.ctx, 0);
    }
    auto& playback = layer->getTextureAnimationPlayback ();
    if (verb == "frameCount") {
	return JS_NewInt64 (call.ctx, static_cast<int64_t> (layer->getTextureAnimationFrameCount ()));
    }
    if (verb == "duration") {
	return JS_NewFloat64 (call.ctx, layer->getTextureAnimationDuration ());
    }
    if (verb == "isPlaying") {
	return JS_NewBool (call.ctx, playback.playing);
    }
    if (verb == "getFrame") {
	return JS_NewInt64 (call.ctx, static_cast<int64_t> (layer->getTextureAnimationFrame ()));
    }
    if (verb == "rate" && !call.has (2)) {
	return JS_NewFloat64 (call.ctx, playback.rate);
    }
    if (verb == "join") {
	playback = {};
    } else if (verb == "setFrame") {
	layer->setTextureAnimationFrame (static_cast<size_t> (std::max (0, call.integer (2))));
    } else {
	playback.take (g_Time);
	if (verb == "rate") {
	    playback.rate = call.number (2);
	} else if (verb == "stop") {
	    playback.position = 0.0;
	}
	playback.playing = verb == "play" || (verb == "rate" && playback.playing);
    }
    return JS_UNDEFINED;
}

JSValue video (const Call& call) {
    const auto* layer = call.layerAs<Objects::CImage> ();
    const auto verb = call.text (1);
    const auto* texture = layer == nullptr ? nullptr : dynamic_cast<const CTexture*> (layer->getTexture ().get ());
    auto* player = texture == nullptr ? nullptr : texture->getPlayer ();
    if (player == nullptr) {
	return JS_FALSE;
    }
    if (verb == "exists") {
	return JS_TRUE;
    }
    if (verb == "ended") {
	return JS_NewBool (call.ctx, player->takeEnded ());
    }
    if (verb == "duration") {
	return JS_NewFloat64 (call.ctx, player->getDuration ());
    }
    if (verb == "isPlaying") {
	return JS_NewBool (call.ctx, player->isPlaying ());
    }
    if (verb == "play") {
	// One that ran to its end starts over
	if (!player->isLooping () && player->getDuration () > 0.0
	    && player->getTime () >= player->getDuration () - 0.1) {
	    player->setTime (0.0);
	}
	player->setHeld (false);
    } else if (verb == "pause" || verb == "stop") {
	player->setHeld (true);
	if (verb == "stop") {
	    player->setTime (0.0);
	}
    } else if (verb == "rate") {
	if (call.has (2)) {
	    player->setSpeed (call.number (2));
	}
	return JS_NewFloat64 (call.ctx, player->getSpeed ());
    } else if (verb == "loop") {
	if (call.has (2)) {
	    player->setLoop (call.truth (2));
	}
	return JS_NewBool (call.ctx, player->isLooping ());
    } else if (verb == "time") {
	if (call.has (2)) {
	    player->setTime (call.number (2));
	    return JS_UNDEFINED;
	}
	return JS_NewFloat64 (call.ctx, player->getTime ());
    }
    return JS_UNDEFINED;
}

template <typename T> JSValue playback (const Call& call) {
    auto* layer = call.layerAs<T> ();
    const auto verb = call.text (1);
    if (layer == nullptr) {
	return JS_FALSE;
    }
    if (verb == "isPlaying") {
	return JS_NewBool (call.ctx, layer->isPlaying ());
    }
    if (verb == "play") {
	layer->play ();
    } else if (verb == "pause") {
	layer->pause ();
    } else if (verb == "stop") {
	layer->stop ();
    }
    return JS_UNDEFINED;
}

// ---- Layers ----------------------------------------------------------------------------------------------

JSValue kind (const Call& call) {
    const auto* layer = call.integer (0) == 0 ? nullptr : call.layer ();
    if (layer == nullptr) {
	return JS_UNDEFINED;
    }
    const auto is = [layer]<typename T> (T*) { return dynamic_cast<const T*> (layer) != nullptr; };
    return JS_NewString (
	call.ctx,
	is (static_cast<Objects::CImage*> (nullptr))          ? "image"
	    : is (static_cast<Objects::CCamera*> (nullptr))   ? "camera"
	    : is (static_cast<Objects::CText*> (nullptr))     ? "text"
	    : is (static_cast<Objects::CModel*> (nullptr))    ? "model"
	    : is (static_cast<Objects::CLight*> (nullptr))    ? "light"
	    : is (static_cast<Objects::CSound*> (nullptr))    ? "sound"
	    : is (static_cast<Objects::CParticle*> (nullptr)) ? "particle"
							      : "group"
    );
}

JSValue layers (const Call& call) { return ids (call, call.scene.getLayers ()); }

JSValue parent (const Call& call) {
    const auto* layer = call.layer ();
    const auto id = layer == nullptr ? std::nullopt : layer->getObject ().parent;
    return id.has_value () ? JS_NewInt32 (call.ctx, *id) : JS_UNDEFINED;
}

JSValue children (const Call& call) {
    std::vector<int> result;
    for (const int id : call.scene.getLayers ()) {
	if (const auto* layer = call.scene.getLayer (id);
	    layer != nullptr && layer->getObject ().parent == call.integer (0)) {
	    result.push_back (id);
	}
    }
    return ids (call, result);
}

JSValue setParent (const Call& call) {
    const int parent = call.integer (1);
    return JS_NewBool (
	call.ctx,
	call.scene.setParent (
	    call.integer (0), parent == 0 ? std::nullopt : std::optional (parent), call.text (3), call.truth (2)
	)
    );
}

JSValue matrix (const Call& call) {
    const auto* layer = call.integer (0) == 0 ? nullptr : call.layer ();
    glm::mat4 result (1.0f);
    if (layer != nullptr) {
	const auto place = layer->getTransform ();
	result = glm::scale (glm::translate (result, place.origin) * glm::mat4 (place.rotation), place.scale);
    }
    const std::vector<float> cells (glm::value_ptr (result), glm::value_ptr (result) + 16);
    return list (call, cells, [&] (const float cell) { return JS_NewFloat64 (call.ctx, cell); });
}

JSValue sort (const Call& call) {
    return JS_NewBool (call.ctx, call.scene.sortLayer (call.integer (0), call.integer (1)));
}

JSValue destroy (const Call& call) { return JS_NewBool (call.ctx, call.scene.destroyLayer (call.integer (0))); }

JSValue create (const Call& call) {
    const auto entry = Data::JSON::JSON::parse (call.text (0), nullptr, false);
    const int place = call.integer (1);
    const auto id = entry.is_object ()
	? call.scene.createLayer (entry, place < 0 ? std::numeric_limits<size_t>::max () : static_cast<size_t> (place))
	: std::nullopt;
    return id.has_value () ? JS_NewInt32 (call.ctx, *id) : JS_UNDEFINED;
}

/** The layer's entry in scene.json as it was, or with `true` with the values it has now */
JSValue config (const Call& call) {
    const auto* layer = call.layer ();
    if (layer == nullptr || layer->getObject ().config.empty ()) {
	return JS_UNDEFINED;
    }
    const auto& config = layer->getObject ().config;
    if (!call.truth (1)) {
	return text (call, config);
    }
    // A script may have cut a text in the middle of a character
    const auto now = layer->describe (Data::JSON::JSON::parse (config));
    return text (call, now.dump (-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

// ---- The scene and engine ---------------------------------------------------------------------------------

/** Eye, center, up and zoom. Given them, sets them */
JSValue camera (const Call& call) {
    auto& camera = call.scene.getCamera ();
    const auto pose = camera.getScenePose ();
    const auto &eye = pose.eye, &center = pose.center, &up = pose.up;
    auto* zoom = call.scene.getLayer (0)->findProperty ("zoom");
    if (call.has (0)) {
	const auto vector = [&] (const int index, glm::vec3 fallback) {
	    DynamicValue value (fallback);
	    ScriptEngine::jsToDynamic (call.ctx, call.value (index), value);
	    return value.getVec3 ();
	};
	camera.setScriptedView (vector (0, eye), vector (1, center), vector (2, up));
	zoom->update (static_cast<float> (call.number (3)), DynamicValue::UpdateSource::Script);
	return JS_UNDEFINED;
    }
    JSValue result = JS_NewArray (call.ctx);
    uint32_t index = 0;
    for (const auto& part : { eye, center, up }) {
	JS_SetPropertyUint32 (call.ctx, result, index++, call.engine.makeVector (glm::vec4 (part, 0.0f), 3));
    }
    JS_SetPropertyUint32 (call.ctx, result, index, JS_NewFloat64 (call.ctx, zoom->getFloat ()));
    return result;
}

JSValue activeCamera (const Call& call) {
    const auto* camera = call.scene.getActiveCamera ();
    return camera == nullptr ? JS_UNDEFINED : JS_NewInt32 (call.ctx, camera->getId ());
}

JSValue setActiveCamera (const Call& call) {
    return JS_NewBool (
	call.ctx, call.scene.setActiveCamera (call.has (0) ? std::optional (call.integer (0)) : std::nullopt)
    );
}

/** The paths a camera layer plays one after another */
JSValue cameraPaths (const Call& call) {
    auto* camera = call.layerAs<Objects::CCamera> ();
    if (camera == nullptr) {
	return JS_TRUE;
    }
    auto& sequence = camera->getSequence ();
    if (call.text (1) == "restart") {
	sequence.restart ();
    }
    return JS_NewBool (call.ctx, sequence.current () == nullptr || sequence.finished ());
}

JSValue assetExists (const Call& call) {
    try {
	return JS_NewBool (call.ctx, call.scene.getAssetLocator ().read (call.text (0)) != nullptr);
    } catch (const std::exception&) {
	return JS_FALSE;
    }
}

JSValue userProperties (const Call& call) {
    JSValue result = JS_NewObject (call.ctx);
    for (const auto& [name, property] : call.scene.getScene ().project.properties) {
	JS_SetPropertyStr (call.ctx, result, name.c_str (), SceneBridge::userProperty (call.engine, *property));
    }
    return result;
}

using Function = JSValue (*) (const Call&);
constexpr std::pair<const char*, Function> FUNCTIONS[] = {
    { "owner", owner },
    { "enter", enter },
    { "owns", owns },
    { "report", report },
    { "property", property },
    { "get", get },
    { "set", set },
    { "getMaterial", getMaterial },
    { "setMaterial", setMaterial },
    { "effects", effects },
    { "animations", animations },
    { "animation", animation },
    { "clips", clips },
    { "clip", clip },
    { "motion", motion },
    { "addClip", addClip },
    { "removeClip", removeClip },
    { "texture", texture },
    { "video", video },
    { "sound", playback<Objects::CSound> },
    { "particles", playback<Objects::CParticle> },
    { "kind", kind },
    { "layers", layers },
    { "parent", parent },
    { "children", children },
    { "setParent", setParent },
    { "matrix", matrix },
    { "sort", sort },
    { "destroy", destroy },
    { "create", create },
    { "config", config },
    { "camera", camera },
    { "cameraPaths", cameraPaths },
    { "activeCamera", activeCamera },
    { "setActiveCamera", setActiveCamera },
    { "assetExists", assetExists },
    { "userProperties", userProperties },
};

JSValue dispatch (JSContext* ctx, JSValueConst, const int argc, JSValueConst* argv, const int function) {
    // An exception must not pass through QuickJS, which would end the engine and every screen with it
    try {
	return FUNCTIONS[function].second (Call (ctx, argc, argv));
    } catch (const std::exception& e) {
	return JS_ThrowInternalError (ctx, "%s: %s", FUNCTIONS[function].first, e.what ());
    }
}
} // namespace

JSValue SceneBridge::create (JSContext* ctx) {
    JSValue result = JS_NewObject (ctx);
    for (int i = 0; i < static_cast<int> (std::size (FUNCTIONS)); i++) {
	const char* name = FUNCTIONS[i].first;
	JS_SetPropertyStr (ctx, result, name, JS_NewCFunctionMagic (ctx, dispatch, name, 0, JS_CFUNC_generic_magic, i));
    }
    return result;
}

JSValue SceneBridge::userProperty (const ScriptEngine& engine, const Property& property) {
    const auto* user = dynamic_cast<const PropertyUserShortcut*> (&property);
    if (user == nullptr) {
	return engine.dynamicToJs (property);
    }
    JSContext* ctx = engine.getContext ();
    const auto shortcut = user->getShortcut ().value_or (UserShortcut {});
    JSValue result = JS_NewObject (ctx);
    JS_SetPropertyStr (ctx, result, "isbound", JS_NewBool (ctx, user->getShortcut ().has_value ()));
    JS_SetPropertyStr (ctx, result, "commandtype", JS_NewString (ctx, shortcut.type.c_str ()));
    JS_SetPropertyStr (ctx, result, "file", JS_NewString (ctx, shortcut.label ().c_str ()));
    return result;
}
