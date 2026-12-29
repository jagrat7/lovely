#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Render/Objects/CImage.h"

#include "Adapters/ScriptableObjectAdapter.h"
#include "Modules/ColorModule.h"
#include "Modules/MathModule.h"
#include "Modules/ScriptModule.h"
#include "Modules/VectorModule.h"
#include "ScriptPropertiesObject.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Profiling.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/Builtins.generated.h"
#include "quickjs.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <future>
#include <optional>
#include <poll.h>
#include <ranges>
#include <signal.h>
#include <spawn.h>
#include <sstream>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace WallpaperEngine::Render::Objects {
class CSound;
}
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;

extern char** environ;
extern float g_Time;
extern float g_TimeLast;

void scriptengine_dump (JSContext* ctx, JSValueConst obj) {
    JSPropertyEnum* props;
    uint32_t len;

    if (JS_GetOwnPropertyNames (ctx, &props, &len, obj, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) {
	return;
    }

    for (uint32_t i = 0; i < len; ++i) {
	const char* name = JS_AtomToCString (ctx, props[i].atom);

	JSValue val = JS_GetProperty (ctx, obj, props[i].atom);

	const char* value_str = JS_ToCString (ctx, val);

	printf ("%s = %s\n", name, value_str ? value_str : "<non-string>");

	JS_FreeCString (ctx, value_str);
	JS_FreeValue (ctx, val);
	JS_FreeCString (ctx, name);
    }

    js_free (ctx, props);
}

JSModuleDef* scriptengine_module_loader (JSContext* ctx, const char* module, void* opaque) {
    const auto* scriptEngine = static_cast<ScriptEngine*> (opaque);

    const auto& modules = scriptEngine->getModules ();
    const auto it = modules.find (module);

    if (it == modules.end ()) {
	JS_ThrowReferenceError (ctx, "could not resolve module '%s'", module);
	return nullptr;
    }

    return it->second->getDefinition ();
}

JSValue ScriptEngine::dynamicToJs (DynamicValue& value) const {
    switch (value.getType ()) {
	case DynamicValue::Null:
	    return JS_NULL;
	case DynamicValue::String:
	    return JS_NewString (this->m_context, value.getString ().c_str ());
	case DynamicValue::Float:
	    return JS_NewFloat64 (this->m_context, value.getFloat ());
	case DynamicValue::Int:
	    return JS_NewInt32 (this->m_context, value.getInt ());
	case DynamicValue::Boolean:
	    return JS_NewBool (this->m_context, value.getBool ());
	case DynamicValue::Vec2:
	    return this->m_adapters.vec2->instantiate (value);
	case DynamicValue::Vec3:
	    return this->m_adapters.vec3->instantiate (value);
	case DynamicValue::Vec4:
	    return this->m_adapters.vec4->instantiate (value);
	default:
	    return JS_UNDEFINED;
    }
}

JSValue ScriptEngine::copyToJs (const DynamicValue& value) const {
    DynamicValue copy (value);

    switch (value.getType ()) {
	case DynamicValue::Vec2:
	    return this->m_adapters.vec2->instantiate (copy, true);
	case DynamicValue::Vec3:
	    return this->m_adapters.vec3->instantiate (copy, true);
	case DynamicValue::Vec4:
	    return this->m_adapters.vec4->instantiate (copy, true);
	default:
	    return this->dynamicToJs (copy);
    }
}

/** Returns false when the value has the wrong type, which leaves source as it was */
static bool convert (JSContext* ctx, JSValueConst val, DynamicValue& source) {
    if (JS_IsException (val)) {
	return true;
    }

    // scalar types returned directly
    int tag = JS_VALUE_GET_TAG (val);

    if (tag == JS_TAG_UNDEFINED || tag == JS_TAG_UNINITIALIZED || tag == JS_TAG_NULL) {
	return true;
    }

    const auto type = source.getType ();

    if (type != DynamicValue::Null && JS_IsString (val) != (type == DynamicValue::String)) {
	return false;
    }

    if (tag == JS_TAG_INT) {
	source.update (JS_VALUE_GET_INT (val), DynamicValue::UpdateSource::Script);
	return true;
    }

    if (tag == JS_TAG_BOOL) {
	source.update (static_cast<bool> (JS_VALUE_GET_BOOL (val)), DynamicValue::UpdateSource::Script);
	return true;
    }

    if (JS_TAG_IS_FLOAT64 (tag)) {
	source.update (static_cast<float> (JS_VALUE_GET_FLOAT64 (val)), DynamicValue::UpdateSource::Script);
	return true;
    }

    if (tag == JS_TAG_STRING) {
	const char* str = JS_ToCString (ctx, val);
	source.update (std::string (str == nullptr ? "" : str), DynamicValue::UpdateSource::Script);
	JS_FreeCString (ctx, str);
	return true;
    }

    // look into the object and extract x/y/z/w properties
    if (tag == JS_TAG_OBJECT) {
	JSValue x = JS_GetPropertyStr (ctx, val, "x");
	JSValue y = JS_GetPropertyStr (ctx, val, "y");
	JSValue z = JS_GetPropertyStr (ctx, val, "z");
	JSValue w = JS_GetPropertyStr (ctx, val, "w");
	ScopeGuard guard ([=] {
	    JS_FreeValue (ctx, x);
	    JS_FreeValue (ctx, y);
	    JS_FreeValue (ctx, z);
	    JS_FreeValue (ctx, w);
	});

	if (!JS_IsNumber (x) || !JS_IsNumber (y)) {
	    return false;
	}

	double xVal = 0.0f, yVal = 0.0f, zVal = source.getVec4 ().z, wVal = source.getVec4 ().w;

	JS_ToFloat64 (ctx, &xVal, x);
	JS_ToFloat64 (ctx, &yVal, y);

	// A shorter vector keeps the components it leaves out, such as a caption colour's alpha
	const bool keepsZ = type == DynamicValue::Vec3 || type == DynamicValue::Vec4;
	if (!JS_IsNumber (z) && !keepsZ) {
	    source.update (glm::vec2 (xVal, yVal), DynamicValue::UpdateSource::Script);
	    return true;
	}

	if (JS_IsNumber (z)) {
	    JS_ToFloat64 (ctx, &zVal, z);
	}

	if (!JS_IsNumber (w)) {
	    if (type == DynamicValue::Vec4) {
		source.update (glm::vec4 (xVal, yVal, zVal, wVal), DynamicValue::UpdateSource::Script);
	    } else {
		source.update (glm::vec3 (xVal, yVal, zVal), DynamicValue::UpdateSource::Script);
	    }
	    return true;
	}

	JS_ToFloat64 (ctx, &wVal, w);

	source.update (glm::vec4 (xVal, yVal, zVal, wVal), DynamicValue::UpdateSource::Script);
    }

    return true;
}

bool ScriptEngine::assign (JSContext* ctx, JSValueConst value, DynamicValue& target) {
    if (JS_IsUndefined (value) || JS_IsNull (value)) {
	return false;
    }

    if (target.getType () == DynamicValue::String) {
	const char* text = JS_ToCString (ctx, value);
	if (text != nullptr) {
	    target.update (std::string (text), DynamicValue::UpdateSource::Script);
	}
	JS_FreeCString (ctx, text);
	return text != nullptr;
    }

    if (target.getType () == DynamicValue::Boolean) {
	target.update (JS_ToBool (ctx, value) > 0, DynamicValue::UpdateSource::Script);
	return true;
    }

    return convert (ctx, value, target);
}

static void jsToDynamicValue (JSContext* ctx, JSValue val, DynamicValue& source, ScriptEngine::LoadedModule& module) {
    if (!convert (ctx, val, source) && !module.reportedTypeError) {
	module.reportedTypeError = true;
	sLog.error (
	    "ScriptEngine [", module.key, "]: Returned the wrong type for this property. Value left unchanged."
	);
    }
}

ScriptEngine::ScriptEngine (Wallpapers::CScene& scene, Media::MediaSource& mediaSource) :
    m_scene (scene), m_mediaSource (mediaSource) {
    this->m_unregisterMediaUpdateCallback
	= mediaSource.addMetadataListener ([this] (const Media::MediaSource::MediaInfo& info) {
	      this->notifyMediaUpdate (info);
	  });

    this->m_unregisterAlbumArtUpdateCallback
	= mediaSource.addAlbumArtListener ([this] (const Media::MediaSource::MediaInfo& info) {
	      // TODO: SEPARATE THESE INTO THEIR OWN UPDATES SO JS ONLY RECEIVES THE MEANINGFUL UPDATES
	      this->notifyMediaUpdate (info);
	  });

    this->m_runtime = JS_NewRuntime ();

    if (!this->m_runtime) {
	sLog.exception ("ScriptEngine: Failed to create JS runtime");
    }

    // debug leaks on termination
    JS_SetDumpFlags (this->m_runtime, JS_DUMP_LEAKS);

    this->m_context = JS_NewContext (this->m_runtime);

    if (!this->m_context) {
	JS_FreeRuntime (this->m_runtime);
	sLog.exception ("ScriptEngine: Failed to create JS context");
    }

    JS_SetContextOpaque (this->m_context, this);
    this->m_globalThis = JS_GetGlobalObject (this->m_context);

    this->m_adapters = {
	.vec4 = std::unique_ptr<Adapters::VectorAdapter<4>> (new Adapters::VectorAdapter<4> (*this)),
	.vec3 = std::unique_ptr<Adapters::VectorAdapter<3>> (new Adapters::VectorAdapter<3> (*this)),
	.vec2 = std::unique_ptr<Adapters::VectorAdapter<2>> (new Adapters::VectorAdapter<2> (*this)),
	.object
	= std::unique_ptr<Adapters::ScriptableObjectAdapter> (new Adapters::ScriptableObjectAdapter (*this, "ILayer")),
    };

    this->m_engineObject = std::make_unique<EngineObject> (*this, scene);
    this->m_inputObject = std::make_unique<InputObject> (*this, scene);
    this->m_sceneObject = std::make_unique<SceneObject> (*this, scene);
    this->m_consoleObject = std::make_unique<ConsoleObject> (*this, scene);
    this->m_scriptPropertiesObject = std::make_unique<ScriptPropertiesObject> (*this, scene);
    this->m_localStorageObject = std::make_unique<LocalStorageObject> (*this, scene);

    auto wemath = std::make_unique<Modules::MathModule> (*this);
    auto wecolor = std::make_unique<Modules::ColorModule> (*this);
    auto wevector = std::make_unique<Modules::VectorModule> (*this);

    this->m_modules.emplace (wemath->getName (), std::move (wemath));
    this->m_modules.emplace (wecolor->getName (), std::move (wecolor));
    this->m_modules.emplace (wevector->getName (), std::move (wevector));

    JS_SetModuleLoaderFunc (this->m_runtime, nullptr, scriptengine_module_loader, this);
    // setup scene objects and other things
    this->installBuiltins ();
    // add engine to the global
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "engine", this->m_engineObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "input", this->m_inputObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "thisScene", this->m_sceneObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "console", this->m_consoleObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "shared", JS_NewObject (this->m_context), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "localStorage", this->m_localStorageObject->getInstance (),
	JS_PROP_ENUMERABLE
    );
}

ScriptEngine::~ScriptEngine () {
    this->m_unregisterMediaUpdateCallback ();
    // The ctor registers TWO MediaSource listeners; forgetting this one left a dangling
    // album-art listener behind every destroyed scene. Harmless in the process-per-scene
    // era (process death flushed listeners), fatal under in-process hot swap: the next
    // MPRIS artUrl change called straight into the freed engine
    // (fireAlbumArtListeners -> notifyMediaUpdate -> ObjectAdapter::instantiate, SIGSEGV).
    this->m_unregisterAlbumArtUpdateCallback ();

    for (const auto& module : this->m_scriptModules | std::views::values) {
	JS_FreeValue (this->m_context, module.module);
	JS_FreeValue (this->m_context, module.layer);
	JS_FreeValue (this->m_context, module.bound);
    }

    JS_FreeValue (this->m_context, this->m_globalThis);

    this->m_adapters.vec4.reset ();
    this->m_adapters.vec3.reset ();
    this->m_adapters.vec2.reset ();
    this->m_adapters.object.reset ();

    this->m_consoleObject.reset ();
    this->m_engineObject.reset ();
    this->m_inputObject.reset ();
    this->m_sceneObject.reset ();
    this->m_scriptPropertiesObject.reset ();
    this->m_localStorageObject.reset ();
    this->m_modules.clear ();
    this->m_scriptModules.clear ();

    if (this->m_context) {
	JS_FreeContext (this->m_context);
    }
    if (this->m_runtime) {
	JS_FreeRuntime (this->m_runtime);
    }
}

/// Helper to check for and log JS exceptions
static void logJSException (JSContext* ctx, const char* context) {
    JSValue exc = JS_GetException (ctx);
    if (JS_IsUninitialized (exc)) {
	sLog.error (
	    "ScriptEngine [", context,
	    "]: exception with NO value - host callback returned bare JS_EXCEPTION without JS_Throw*"
	);
	JS_FreeValue (ctx, exc);
	return;
    }
    if (!JS_IsNull (exc) && !JS_IsUndefined (exc)) {
	const char* str = JS_ToCString (ctx, exc);
	if (str) {
	    sLog.error ("ScriptEngine [", context, "]: ", str);
	    JS_FreeCString (ctx, str);
	} else {
	    JS_FreeValue (ctx, JS_GetException (ctx));
	}
	if (JS_IsObject (exc)) {
	    JSValue stack = JS_GetPropertyStr (ctx, exc, "stack");
	    if (JS_IsException (stack)) {
		JS_FreeValue (ctx, JS_GetException (ctx));
	    } else if (!JS_IsUndefined (stack)) {
		const char* stackStr = JS_ToCString (ctx, stack);
		if (stackStr) {
		    sLog.error ("ScriptEngine [", context, "] stack: ", stackStr);
		    JS_FreeCString (ctx, stackStr);
		} else {
		    JS_FreeValue (ctx, JS_GetException (ctx));
		}
	    }
	    JS_FreeValue (ctx, stack);
	}
    }
    JS_FreeValue (ctx, exc);
}

void ScriptEngine::logException (JSContext* ctx, const char* context) { logJSException (ctx, context); }

void ScriptEngine::installBuiltins () {
    if (this->m_builtinsInstalled || !this->m_context) {
	return;
    }

    JSValue result = JS_Eval (
	this->m_context, SCENE_SCRIPT_BUILTINS, strlen (SCENE_SCRIPT_BUILTINS), "<scene-script-builtins>",
	JS_EVAL_TYPE_GLOBAL
    );
    if (JS_IsException (result)) {
	logJSException (this->m_context, "installBuiltins");
    }
    JS_FreeValue (this->m_context, result);
    this->m_builtinsInstalled = true;
}

JSValue ScriptEngine::call (JSValue module, int argc, JSValue argv[], const char* name) {
    // check if there's an update method and run it
    JSValue function = JS_GetPropertyStr (this->m_context, module, name);
    ScopeGuard guard ([&] () { JS_FreeValue (this->m_context, function); });

    if (!JS_IsFunction (this->m_context, function)) {
	return JS_UNDEFINED;
    }

    return JS_Call (this->m_context, function, module, argc, argv);
}

// All modules share the global object. Restore the owning layer before each
// callback, without allocating a new adapter on every frame.
void ScriptEngine::activateModule (LoadedModule& module) {
    this->m_runningModule = &module;
    JS_SetPropertyStr (this->m_context, this->m_globalThis, "thisLayer", JS_DupValue (this->m_context, module.layer));
    JS_SetPropertyStr (this->m_context, this->m_globalThis, "thisObject", JS_DupValue (this->m_context, module.bound));
}

void ScriptEngine::queueScript (
    const std::string& property, const std::string& key, DynamicValue& currentValue, ScriptableObject& object
) {
    static const bool s_scriptDbg = getenv ("LWE_SCRIPTDBG") != nullptr;

    if (!currentValue.getScriptSource ().has_value ()) {
	if (s_scriptDbg) {
	    sLog.out ("LWE-SCRIPTDBG skip(no-source) ", key);
	}
	return;
    }

    if (s_scriptDbg) {
	sLog.out ("LWE-SCRIPTDBG register ", key);
    }

    const QueuedScript script { .property = property, .key = key, .value = &currentValue, .object = &object };

    if (!this->m_started) {
	this->m_queued.push_back (script);
	return;
    }

    if (auto* module = this->load (script); module != nullptr) {
	this->callInit (*module);
	this->notifySettings (*module);
	this->callUpdate (*module);
    }
}

void ScriptEngine::start () {
    this->m_started = true;
    this->m_media = this->m_mediaSource.getMediaInfo ();
    std::vector<LoadedModule*> modules;

    for (const auto& script : std::exchange (this->m_queued, {})) {
	if (auto* module = this->load (script); module != nullptr) {
	    modules.push_back (module);
	}
    }

    for (auto* module : modules) {
	this->callInit (*module);
    }

    for (auto* module : modules) {
	this->notifySettings (*module);
    }
}

ScriptEngine::LoadedModule* ScriptEngine::load (const QueuedScript& script) {
    const auto& key = script.key;
    auto& currentValue = *script.value;
    auto& object = *script.object;
    const std::string source = *currentValue.getScriptSource ();

    if (this->m_scriptModules.contains (key)) {
	return nullptr;
    }

    JSValue compiled = JS_Eval (
	this->m_context, source.c_str (), source.size (), key.c_str (), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY
    );

    if (JS_IsException (compiled)) {
	sLog.error ("Script module '", key, "' failed to compile:");
	logJSException (this->m_context, key.c_str ());
	return nullptr;
    }

    auto* moduleDef = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (compiled));

    auto inserted = this->m_scriptModules.emplace (
	key,
	LoadedModule {
	    .key = key,
	    .property = script.property,
	    .value = currentValue,
	    .module = JS_UNDEFINED,
	    // degrees<->radians bridge for object angle scripts (see LoadedModule)
	    .degreesMirror = key.rfind ("angles_", 0) == 0 && currentValue.getType () == DynamicValue::Vec3
		? std::make_shared<DynamicValue> (glm::degrees (currentValue.getVec3 ()))
		: nullptr,
	    .object = &object,
	}
    );

    if (!inserted.second) {
	JS_FreeValue (this->m_context, compiled);
	return nullptr;
    }

    inserted.first->second.layer = this->m_adapters.object->instantiate (object);
    inserted.first->second.bound = this->m_adapters.object->boundObject (object, script.property);
    this->activateModule (inserted.first->second);

    JSValue evalResult = JS_EvalFunction (this->m_context, compiled); // consumes `compiled`

    for (int pending = 0; pending < 64; pending++) {
	JSContext* jobCtx = nullptr;
	const int state = JS_ExecutePendingJob (this->m_runtime, &jobCtx);
	if (state <= 0) {
	    if (state < 0) {
		logJSException (jobCtx != nullptr ? jobCtx : this->m_context, "module job");
	    }
	    break;
	}
    }

    if (JS_IsException (evalResult)) {
	sLog.error ("Script module '", key, "' failed to evaluate:");
	logJSException (this->m_context, key.c_str ());
	JS_FreeValue (this->m_context, evalResult);
	return nullptr;
    }

    if (JS_PromiseState (this->m_context, evalResult) == JS_PROMISE_REJECTED) {
	JSValue reason = JS_PromiseResult (this->m_context, evalResult);
	const char* str = JS_ToCString (this->m_context, reason);
	sLog.error ("Script module '", key, "' evaluation rejected: ", str != nullptr ? str : "<unknown>");
	if (str != nullptr) {
	    JS_FreeCString (this->m_context, str);
	}
	JS_FreeValue (this->m_context, reason);
	JS_FreeValue (this->m_context, evalResult);
	return nullptr;
    }

    JS_FreeValue (this->m_context, evalResult);

    inserted.first->second.module = JS_GetModuleNamespace (this->m_context, moduleDef);

    {
	static constexpr const char* CURSOR_HOOKS[]
	    = { "cursorEnter", "cursorLeave", "cursorMove", "cursorDown", "cursorUp", "cursorClick" };
	for (const char* hook : CURSOR_HOOKS) {
	    const JSValue fn = JS_GetPropertyStr (this->m_context, inserted.first->second.module, hook);
	    const bool isFunction = JS_IsFunction (this->m_context, fn);
	    JS_FreeValue (this->m_context, fn);
	    if (isFunction) {
		inserted.first->second.cursorEvents = true;
		if (getenv ("LWE_CURSORDBG") != nullptr) {
		    sLog.out ("LWE-CURSORDBG module ", key, " exports ", hook);
		}
		break;
	    }
	}
    }

    return &inserted.first->second;
}

void ScriptEngine::callInit (LoadedModule& mod) {
    this->activateModule (mod);

    const bool bridgeAngles = mod.degreesMirror != nullptr && mod.value.getType () == DynamicValue::Vec3;
    DynamicValue& scriptSpace = bridgeAngles ? *mod.degreesMirror : mod.value;
    const auto storeBack = [&] () {
	if (!bridgeAngles) {
	    return;
	}
	if (scriptSpace.getType () == DynamicValue::Vec3) {
	    mod.value.update (glm::radians (scriptSpace.getVec3 ()), DynamicValue::UpdateSource::Script);
	} else {
	    mod.value.update (scriptSpace, DynamicValue::UpdateSource::Script);
	}
    };

    JSValue initArgs[] = { this->dynamicToJs (scriptSpace) };
    JSValue initResult = this->call (mod.module, 1, initArgs, "init");

    if (JS_IsException (initResult)) {
	sLog.error ("Script module '", mod.key, "' init() threw:");
	logJSException (this->m_context, mod.key.c_str ());
    } else {
	jsToDynamicValue (this->m_context, initResult, scriptSpace, mod);
	storeBack ();
    }

    JS_FreeValue (this->m_context, initResult);
    JS_FreeValue (this->m_context, initArgs[0]);
}

void ScriptEngine::callUpdate (LoadedModule& mod) {
    this->activateModule (mod);

    const bool bridgeAngles = mod.degreesMirror != nullptr && mod.value.getType () == DynamicValue::Vec3;
    DynamicValue& scriptSpace = bridgeAngles ? *mod.degreesMirror : mod.value;
    const auto storeBack = [&] () {
	if (!bridgeAngles) {
	    return;
	}
	if (scriptSpace.getType () == DynamicValue::Vec3) {
	    mod.value.update (glm::radians (scriptSpace.getVec3 ()), DynamicValue::UpdateSource::Script);
	} else {
	    mod.value.update (scriptSpace, DynamicValue::UpdateSource::Script);
	}
    };

    // check if there's an update method and run it
    JSValue args[] = { this->dynamicToJs (scriptSpace) };
    JSValue result = this->call (mod.module, 1, args, "update");

    ScopeGuard guard2 ([this, args, result] () {
	JS_FreeValue (this->m_context, result);
	JS_FreeValue (this->m_context, args[0]);
    });

    if (JS_IsException (result)) {
	logJSException (this->m_context, mod.key.c_str ());
	return;
    }

    jsToDynamicValue (this->m_context, result, scriptSpace, mod);
    storeBack ();
}

void ScriptEngine::unregisterScriptable (const ScriptableObject* object) {
    if (object == nullptr) {
	return;
    }

    std::erase_if (this->m_queued, [object] (const QueuedScript& script) { return script.object == object; });

    for (auto it = this->m_scriptModules.begin (); it != this->m_scriptModules.end ();) {
	if (it->second.object != object) {
	    ++it;
	    continue;
	}

	if (it->first.starts_with ("text_") && !JS_IsUndefined (it->second.module)) {
	    this->activateModule (it->second);
	    JSValue result = this->call (it->second.module, 0, nullptr, "destroy");
	    if (JS_IsException (result)) {
		logJSException (this->m_context, it->first.c_str ());
	    }
	    JS_FreeValue (this->m_context, result);
	}
	this->m_engineObject->forgetTimers (it->first);

	// clear the pointer so a later getRunningModule() cannot hand out the entry
	// that is about to be erased
	if (this->m_runningModule == &it->second) {
	    this->m_runningModule = nullptr;
	}

	JS_FreeValue (this->m_context, it->second.module);
	JS_FreeValue (this->m_context, it->second.layer);
	JS_FreeValue (this->m_context, it->second.bound);
	it = this->m_scriptModules.erase (it);
    }

    this->m_adapters.object->forget (*object);
}

void ScriptEngine::tick () {
    ZoneScopedN ("scripts");
    // run intervals
    this->m_engineObject->tick ();

    this->dispatchCursorEvents ();

    // run any pending notifications

    // run all update methods
    for (auto& [modKey, module] : this->m_scriptModules) {
	static const bool s_traceScripts = getenv ("LWE_LIGHTDUMP") != nullptr;
	static int s_traceTick = 0;
	if (s_traceScripts && modKey.find ("angles_112") != std::string::npos && (s_traceTick++ % 90) == 0) {
	    const auto v = module.value.getVec3 ();
	    sLog.out ("LWE-SCRIPTTRACE ", modKey, " angles=(", v.x, ",", v.y, ",", v.z, ")");
	}
	this->activateModule (module);

	// Object angle scripts speak DEGREES (WE convention: 0..360 wraps); the engine
	// stores RADIANS (authored 1.5708 = pi/2). Refresh the degrees mirror, hand THAT
	// to update() (the linked vector arg writes through to the mirror, never raw
	// degrees into engine radians), and convert the outcome back below.
	const bool bridgeAngles = module.degreesMirror != nullptr && module.value.getType () == DynamicValue::Vec3;
	if (bridgeAngles) {
	    module.degreesMirror->update (glm::degrees (module.value.getVec3 ()), DynamicValue::UpdateSource::Script);
	}

	JSValue args[] = { this->dynamicToJs (bridgeAngles ? *module.degreesMirror : module.value) };
	JSValue result = this->call (module.module, 1, args, "update");
	ScopeGuard guard ([result, args, this] () {
	    JS_FreeValue (this->m_context, result);
	    JS_FreeValue (this->m_context, args[0]);
	});

	if (JS_IsException (result)) {
	    static std::map<std::string, int> s_scriptDumpCounts;
	    if (s_scriptDumpCounts[modKey] < 3) {
		s_scriptDumpCounts[modKey]++;
		sLog.error ("Script update() threw (module '", modKey, "' suppressed):");
		logJSException (this->m_context, modKey.c_str ());
	    }
	    continue;
	}

	try {
	    if (bridgeAngles) {
		jsToDynamicValue (this->m_context, result, *module.degreesMirror, module);
		if (module.degreesMirror->getType () == DynamicValue::Vec3) {
		    module.value.update (
			glm::radians (module.degreesMirror->getVec3 ()), DynamicValue::UpdateSource::Script
		    );
		} else {
		    module.value.update (*module.degreesMirror, DynamicValue::UpdateSource::Script);
		}
	    } else {
		jsToDynamicValue (this->m_context, result, module.value, module);
	    }
	} catch (const std::exception&) { }
    }
}

void ScriptEngine::notifyAnimationEvent (const Render::CObject* object, const AnimationEvent& event) {
    for (auto& [key, module] : this->m_scriptModules) {
	if (module.object == nullptr || module.object != object || JS_IsUndefined (module.module)) {
	    continue;
	}

	this->activateModule (module);

	// As in tick(), angle scripts speak degrees
	const bool bridgeAngles = module.degreesMirror != nullptr && module.value.getType () == DynamicValue::Vec3;
	if (bridgeAngles) {
	    module.degreesMirror->update (glm::degrees (module.value.getVec3 ()), DynamicValue::UpdateSource::Script);
	}
	DynamicValue& value = bridgeAngles ? *module.degreesMirror : module.value;

	JSValue argument = JS_NewObject (this->m_context);
	JS_SetPropertyStr (this->m_context, argument, "name", JS_NewString (this->m_context, event.name.c_str ()));
	if (event.lifecycle.empty ()) {
	    JS_SetPropertyStr (this->m_context, argument, "frame", JS_NewFloat64 (this->m_context, event.frame));
	} else {
	    const auto text = [this] (const std::string& value) { return JS_NewString (this->m_context, value.c_str ()); };
	    JS_SetPropertyStr (this->m_context, argument, "lifecycle", text (event.lifecycle));
	    JS_SetPropertyStr (this->m_context, argument, "statemachine", text (event.stateMachine));
	    JS_SetPropertyStr (this->m_context, argument, "state", text (event.state));
	}
	JSValue args[] = { argument, this->dynamicToJs (value) };
	JSValue result = this->call (module.module, 2, args, "animationEvent");
	ScopeGuard guard ([result, args, this] () {
	    JS_FreeValue (this->m_context, result);
	    JS_FreeValue (this->m_context, args[1]);
	    JS_FreeValue (this->m_context, args[0]);
	});

	if (JS_IsException (result)) {
	    sLog.error ("Script animationEvent() threw (module '", key, "'):");
	    logJSException (this->m_context, key.c_str ());
	    continue;
	}

	jsToDynamicValue (this->m_context, result, value, module);
	if (bridgeAngles && value.getType () == DynamicValue::Vec3) {
	    module.value.update (glm::radians (value.getVec3 ()), DynamicValue::UpdateSource::Script);
	}
    }
}

void ScriptEngine::notify (LoadedModule& module, const char* hook, JSValue event) {
    this->activateModule (module);
    JSValue result = this->call (module.module, 1, &event, hook);

    if (JS_IsException (result)) {
	logJSException (this->m_context, module.key.c_str ());
    }

    JS_FreeValue (this->m_context, result);
    JS_FreeValue (this->m_context, event);
}

void ScriptEngine::notifySettings (LoadedModule& module) {
    const auto& properties = this->m_scene.getScene ().project.properties;
    this->notify (module, "applyUserProperties", this->buildUserPropertiesObject (properties));

    JSValue status = JS_NewObject (this->m_context);
    JS_SetPropertyStr (this->m_context, status, "enabled", JS_NewBool (this->m_context, true));
    this->notify (module, "mediaStatusChanged", status);

    if (this->m_media->playbackState == Media::MediaSource::Stopped) {
	// no player at all is stopped too, which is when a scene hides what it has for one
	JSValue playback = JS_NewObject (this->m_context);
	JS_SetPropertyStr (
	    this->m_context, playback, "state", JS_NewInt32 (this->m_context, Media::MediaSource::Stopped)
	);
	this->notify (module, "mediaPlaybackChanged", playback);
    } else {
	this->notifyMedia (module, *this->m_media, nullptr);
    }
}

void ScriptEngine::notifyMediaUpdate (const Media::MediaSource::MediaInfo& media) {
    // what plays now is told when the scripts start
    if (!this->m_started) {
	return;
    }

    const auto before = std::exchange (this->m_media, media);

    for (auto& [key, module] : this->m_scriptModules) {
	this->notifyMedia (module, media, before.has_value () ? &*before : nullptr);
    }
}

void ScriptEngine::notifyMedia (
    LoadedModule& module, const Media::MediaSource::MediaInfo& media, const Media::MediaSource::MediaInfo* before
) {
    using Info = Media::MediaSource::MediaInfo;
    JSContext* ctx = this->m_context;
    const auto text = [ctx] (const std::string& value) { return JS_NewString (ctx, value.c_str ()); };
    const auto color = [this] (const glm::vec3& value) { return this->copyToJs (DynamicValue (value)); };
    const auto event = [ctx] (const std::initializer_list<std::pair<const char*, JSValue>> fields) {
	JSValue object = JS_NewObject (ctx);
	for (const auto& [name, value] : fields) {
	    JS_SetPropertyStr (ctx, object, name, value);
	}
	return object;
    };
    const auto changed = [before, &media] (const auto... fields) {
	return before == nullptr || ((before->*fields != media.*fields) || ...);
    };

    if (changed (&Info::title, &Info::artist, &Info::album)) {
	this->notify (
	    module, "mediaPropertiesChanged",
	    event (
		{ { "title", text (media.title) },
		  { "artist", text (media.artist) },
		  { "subTitle", text ("") },
		  { "albumTitle", text (media.album) },
		  { "albumArtist", text (media.artist) },
		  { "genres", text ("") },
		  { "contentType", text ("music") } }
	    )
	);
    }

    if (changed (&Info::playbackState)) {
	this->notify (module, "mediaPlaybackChanged", event ({ { "state", JS_NewInt32 (ctx, media.playbackState) } }));
    }

    if (changed (&Info::position, &Info::duration)) {
	this->notify (
	    module, "mediaTimelineChanged",
	    event (
		{ { "position", JS_NewFloat64 (ctx, media.position) },
		  { "duration", JS_NewFloat64 (ctx, media.duration) } }
	    )
	);
    }

    if (changed (&Info::cover)) {
	const bool shown = media.cover != nullptr;
	const auto colors = shown ? media.cover->colors : Media::CoverColors {};
	this->notify (
	    module, "mediaThumbnailChanged",
	    event (
		{ { "hasThumbnail", JS_NewBool (ctx, shown) },
		  { "primaryColor", color (colors.primary) },
		  { "secondaryColor", color (colors.secondary) },
		  { "tertiaryColor", color (colors.tertiary) },
		  { "textColor", color (colors.text) },
		  { "highContrastColor", color (colors.highContrast) } }
	    )
	);
    }
}

JSValue ScriptEngine::makeCursorEvent (const glm::vec3& worldPosition, const glm::vec3& localPosition) {
    DynamicValue world (worldPosition);
    DynamicValue local (localPosition);
    JSValue event = JS_NewObject (this->m_context);
    JS_SetPropertyStr (this->m_context, event, "worldPosition", this->m_adapters.vec3->instantiate (world, true));
    JS_SetPropertyStr (this->m_context, event, "localPosition", this->m_adapters.vec3->instantiate (local, true));
    return event;
}

void ScriptEngine::dispatchCursorEvents () {
    bool any = false;
    for (const auto& [key, module] : this->m_scriptModules) {
	if (module.cursorEvents) {
	    any = true;
	    break;
	}
    }
    if (!any) {
	return;
    }

    const auto* normalized = this->m_scene.getMousePositionNormalized ();
    if (normalized == nullptr) {
	return;
    }

    const auto& input = this->m_scene.getContext ().getInputContext ().getMouseInput ();
    const bool leftDown = input.leftClick () == Input::MouseClickStatus::Clicked;

    const auto sceneW = static_cast<float> (this->m_scene.getWidth ());
    const auto sceneH = static_cast<float> (this->m_scene.getHeight ());
    const glm::vec3 worldPosition
	= { normalized->x * sceneW - sceneW / 2.0f, normalized->y * sceneH - sceneH / 2.0f, 0.0f };

    const glm::vec3 cursorDelta
	= worldPosition - this->m_lastCursorWorldPosition.value_or (worldPosition + glm::vec3 (1.0f));
    const bool moved = !this->m_lastCursorWorldPosition.has_value () || glm::dot (cursorDelta, cursorDelta) > 1e-8f;

    static const bool s_cursorDbg = getenv ("LWE_CURSORDBG") != nullptr;
    static int s_cursorDbgTick = 0;
    const bool dbgTick = s_cursorDbg && (s_cursorDbgTick++ % 60) == 0;

    // one press opens one shortcut, whichever of its events asks first
    if (leftDown && !this->m_cursorLeftDown) {
	this->m_shortcutOpened = false;
    }

    for (auto& [key, module] : this->m_scriptModules) {
	if (!module.cursorEvents) {
	    continue;
	}

	const auto* image = dynamic_cast<const Render::Objects::CImage*> (module.object);
	const auto localPosition = image != nullptr ? image->cursorLocalPosition (worldPosition) : std::nullopt;
	const bool inside = localPosition.has_value ();

	if (dbgTick) {
	    sLog.out (
		"LWE-CURSORDBG ", key, " norm=", normalized->x, ",", normalized->y, " world=", worldPosition.x, ",",
		worldPosition.y, " leftDown=", leftDown, " image=", image != nullptr, " inside=", inside
	    );
	}

	const auto callCursorHook = [&] (const char* hook) {
	    if (!inside && std::string_view (hook) != "cursorLeave") {
		return;
	    }
	    const JSValue fn = JS_GetPropertyStr (this->m_context, module.module, hook);
	    if (!JS_IsFunction (this->m_context, fn)) {
		JS_FreeValue (this->m_context, fn);
		return;
	    }
	    if (s_cursorDbg) {
		sLog.out ("LWE-CURSORDBG FIRE ", hook, " on ", key);
	    }
	    this->activateModule (module);
	    JSValue event = this->makeCursorEvent (worldPosition, localPosition.value_or (glm::vec3 (0.0f)));
	    JSValue args[] = { event };
	    const std::string_view name = hook;
	    this->m_inClick = name == "cursorDown" || name == "cursorUp" || name == "cursorClick";
	    JSValue result = JS_Call (this->m_context, fn, JS_UNDEFINED, 1, args);
	    this->m_inClick = false;
	    if (JS_IsException (result)) {
		logJSException (this->m_context, key.c_str ());
	    }
	    JS_FreeValue (this->m_context, result);
	    JS_FreeValue (this->m_context, event);
	    JS_FreeValue (this->m_context, fn);
	};

	if (s_cursorDbg && inside != module.cursorInside) {
	    sLog.out (
		"LWE-CURSORDBG EDGE ", key, inside ? " ENTER" : " LEAVE", " at ", worldPosition.x, ",", worldPosition.y
	    );
	}
	if (inside && !module.cursorInside) {
	    callCursorHook ("cursorEnter");
	}
	if (!inside && module.cursorInside) {
	    callCursorHook ("cursorLeave");
	}
	if (inside && moved) {
	    callCursorHook ("cursorMove");
	}
	if (inside && leftDown && !this->m_cursorLeftDown) {
	    module.cursorPressedInside = true;
	    callCursorHook ("cursorDown");
	}
	if (!leftDown && this->m_cursorLeftDown) {
	    if (inside) {
		callCursorHook ("cursorUp");
		if (module.cursorPressedInside) {
		    callCursorHook ("cursorClick");
		}
	    }
	    module.cursorPressedInside = false;
	}
	module.cursorInside = inside;
    }

    this->m_cursorLeftDown = leftDown;
    this->m_lastCursorWorldPosition = worldPosition;
}

JSValue ScriptEngine::buildUserPropertiesObject (const std::map<std::string, PropertySharedPtr>& changed) const {
    JSValue obj = JS_NewObject (this->m_context);

    for (const auto& [name, property] : changed) {
	if (const auto* user = dynamic_cast<const PropertyUserShortcut*> (property.get ()); user != nullptr) {
	    const auto shortcut = user->getShortcut ().value_or (UserShortcut {});
	    JSValue value = JS_NewObject (this->m_context);
	    JS_SetPropertyStr (
		this->m_context, value, "isbound", JS_NewBool (this->m_context, user->getShortcut ().has_value ())
	    );
	    JS_SetPropertyStr (
		this->m_context, value, "commandtype", JS_NewString (this->m_context, shortcut.type.c_str ())
	    );
	    JS_SetPropertyStr (
		this->m_context, value, "file", JS_NewString (this->m_context, shortcut.label ().c_str ())
	    );
	    JS_SetPropertyStr (this->m_context, obj, name.c_str (), value);
	    continue;
	}
	JS_SetPropertyStr (this->m_context, obj, name.c_str (), this->dynamicToJs (*property));
    }

    return obj;
}

bool ScriptEngine::takeShortcut () {
    if (!this->m_inClick || this->m_shortcutOpened) {
	return false;
    }

    this->m_shortcutOpened = true;
    return true;
}

void ScriptEngine::notifyUserPropertiesChanged (const std::map<std::string, PropertySharedPtr>& changed) {
    if (changed.empty ()) {
	return;
    }

    for (auto& [key, loaded] : this->m_scriptModules) {
	if (loaded.object == nullptr) {
	    continue;
	}

	this->activateModule (loaded);

	JSValue propsArgs[] = { this->buildUserPropertiesObject (changed) };
	JSValue propsResult = this->call (loaded.module, 1, propsArgs, "applyUserProperties");

	if (JS_IsException (propsResult)) {
	    logJSException (this->m_context, key.c_str ());
	}
	JS_FreeValue (this->m_context, propsResult);
	JS_FreeValue (this->m_context, propsArgs[0]);
    }

    this->m_runningModule = nullptr;
}
