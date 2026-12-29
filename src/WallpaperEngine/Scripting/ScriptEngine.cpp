#include "ScriptEngine.h"

#include "SceneBridge.h"
#include "ScriptPropertiesObject.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Media/Cover.h"
#include "WallpaperEngine/Profiling.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/Builtins.generated.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <iterator>
#include <ranges>
#include <string_view>
#include <utility>

using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Data::Utils::ScopeGuard;

namespace {
/** The modules scripts import, by name */
JSModuleDef* loadModule (JSContext* ctx, const char* name, void*) {
    const auto found
	= std::ranges::find_if (SCENE_SCRIPT_MODULES, [name] (const auto& module) { return module.name == name; });
    if (found == std::end (SCENE_SCRIPT_MODULES)) {
	JS_ThrowReferenceError (ctx, "could not resolve module '%s'", name);
	return nullptr;
    }
    JSValue compiled = JS_Eval (
	ctx, found->source.data (), found->source.size (), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY
    );
    if (JS_IsException (compiled)) {
	return nullptr;
    }
    auto* definition = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (compiled));
    // The context keeps the module; this reference to it is ours
    JS_FreeValue (ctx, compiled);
    return definition;
}

double numberField (JSContext* ctx, JSValueConst object, const char* name, const double fallback) {
    JSValue field = JS_GetPropertyStr (ctx, object, name);
    double number = fallback;
    // a number written as text is one too, as anywhere in JavaScript
    if (JS_IsNumber (field) || JS_IsString (field)) {
	JS_ToFloat64 (ctx, &number, field);
    }
    JS_FreeValue (ctx, field);
    return number;
}

/** Not the time on the clock, which goes on while the computer sleeps or is busy with something else */
std::chrono::nanoseconds processorTime () {
    timespec time = {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &time);
    return std::chrono::seconds (time.tv_sec) + std::chrono::nanoseconds (time.tv_nsec);
}

} // namespace

ScriptEngine::Run::~Run () {
    this->m_engine.m_run = this->m_outer;
    if (this->m_start.has_value () && this->m_outer != nullptr && this->m_outer->m_start.has_value ()) {
	*this->m_outer->m_start += processorTime () - *this->m_start;
    }
}

int ScriptEngine::interrupt (JSRuntime*, void* engine) {
    auto& self = *static_cast<ScriptEngine*> (engine);
    if (self.m_run == nullptr) {
	return 0;
    }
    const auto now = processorTime ();
    if (now - self.m_run->m_start.value_or (now) <= self.m_allowed) {
	self.m_run->m_start = self.m_run->m_start.value_or (now);
	return 0;
    }
    if (auto* script = self.m_runningModule; script != nullptr && !script->stopped) {
	sLog.error ("Script '", script->key, "' ran for too long without ending, so it is off from now on");
	script->stopped = true;
	script->updates = false;
	script->cursorEvents = false;
	self.m_allowed = std::max<std::chrono::nanoseconds> (self.m_allowed / 2, std::chrono::milliseconds (125));
    }
    return 1;
}

void ScriptEngine::logException (JSContext* ctx, const char* context) {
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

JSValue ScriptEngine::makeVector (const glm::vec4& value, const int components) const {
    JSValue arguments[4];
    for (int i = 0; i < components; i++) {
	arguments[i] = JS_NewFloat64 (this->m_context, value[i]);
    }
    return JS_CallConstructor (this->m_context, this->m_vectors[components - 2], components, arguments);
}

JSValue ScriptEngine::dynamicToJs (const DynamicValue& value) const {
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
	    return this->makeVector (glm::vec4 (value.getVec2 (), 0.0f, 0.0f), 2);
	case DynamicValue::Vec3:
	    return this->makeVector (glm::vec4 (value.getVec3 (), 0.0f), 3);
	case DynamicValue::Vec4:
	    return this->makeVector (value.getVec4 (), 4);
	default:
	    return JS_UNDEFINED;
    }
}

bool ScriptEngine::jsToDynamic (JSContext* ctx, JSValueConst value, DynamicValue& target) {
    constexpr auto source = DynamicValue::UpdateSource::Script;
    const auto type = target.getType ();
    const bool vector = type == DynamicValue::Vec2 || type == DynamicValue::Vec3 || type == DynamicValue::Vec4;

    if (JS_IsString (value) || type == DynamicValue::String) {
	// A number becomes text by itself, but nothing else that isn't text is meant to be shown
	if ((type != DynamicValue::String && type != DynamicValue::Null)
	    || !(JS_IsString (value) || JS_IsNumber (value))) {
	    return false;
	}
	const char* text = JS_ToCString (ctx, value);
	target.update (std::string (text == nullptr ? "" : text), source);
	JS_FreeCString (ctx, text);
	return true;
    }

    if (JS_IsBool (value) || JS_IsNumber (value)) {
	double number = 0.0;
	JS_ToFloat64 (ctx, &number, value);
	if (!std::isfinite (number)) {
	    return false;
	}
	if (type == DynamicValue::Boolean) {
	    target.update (number != 0.0, source);
	} else if (type == DynamicValue::Vec2) {
	    target.update (glm::vec2 (static_cast<float> (number)), source);
	} else if (type == DynamicValue::Vec3) {
	    target.update (glm::vec3 (static_cast<float> (number)), source);
	} else if (type == DynamicValue::Vec4) {
	    target.update (glm::vec4 (static_cast<float> (number)), source);
	} else if (type == DynamicValue::Null && JS_IsBool (value)) {
	    target.update (number != 0.0, source);
	} else {
	    target.update (static_cast<float> (number), source);
	}
	return true;
    }

    if (!JS_IsObject (value) || (!vector && type != DynamicValue::Null)) {
	return false;
    }

    // A shorter vector keeps the components it leaves out, such as a caption colour's alpha
    const glm::vec4 before = target.getVec4 ();
    const glm::vec4 after (
	numberField (ctx, value, "x", NAN), numberField (ctx, value, "y", NAN), numberField (ctx, value, "z", before.z),
	numberField (ctx, value, "w", before.w)
    );
    if (!std::isfinite (after.x) || !std::isfinite (after.y) || !std::isfinite (after.z) || !std::isfinite (after.w)) {
	return false;
    }
    if (type == DynamicValue::Vec2) {
	target.update (glm::vec2 (after), source);
    } else if (type == DynamicValue::Vec4) {
	target.update (after, source);
    } else {
	target.update (glm::vec3 (after), source);
    }
    return true;
}

ScriptEngine::ScriptEngine (Render::Wallpapers::CScene& scene, Media::MediaSource& mediaSource) :
    m_scene (scene), m_mediaSource (mediaSource) {
    const auto changed = [this] (const Media::MediaSource::MediaInfo& info) { this->notifyMediaUpdate (info); };
    this->m_unregisterMediaUpdateCallback = mediaSource.addMetadataListener (changed);
    this->m_unregisterAlbumArtUpdateCallback = mediaSource.addAlbumArtListener (changed);

    this->m_runtime = JS_NewRuntime ();

    if (!this->m_runtime) {
	sLog.exception ("ScriptEngine: Failed to create JS runtime");
    }

    JS_SetInterruptHandler (this->m_runtime, interrupt, this);

    // debug leaks on termination
    JS_SetDumpFlags (this->m_runtime, JS_DUMP_LEAKS);

    this->m_context = JS_NewContext (this->m_runtime);

    if (!this->m_context) {
	JS_FreeRuntime (this->m_runtime);
	sLog.exception ("ScriptEngine: Failed to create JS context");
    }

    JS_SetContextOpaque (this->m_context, this);
    JS_SetModuleLoaderFunc (this->m_runtime, nullptr, loadModule, this);
    this->m_globalThis = JS_GetGlobalObject (this->m_context);

    this->m_engineObject = std::make_unique<EngineObject> (*this, scene);
    this->m_inputObject = std::make_unique<InputObject> (*this, scene);
    this->m_consoleObject = std::make_unique<ConsoleObject> (*this, scene);
    this->m_scriptPropertiesObject = std::make_unique<ScriptPropertiesObject> (*this, scene);
    this->m_localStorageObject = std::make_unique<LocalStorageObject> (*this, scene);

    const auto global = [this] (const char* name, JSValue value) {
	JS_DefinePropertyValueStr (this->m_context, this->m_globalThis, name, value, JS_PROP_ENUMERABLE);
    };
    global ("engine", this->m_engineObject->getInstance ());
    global ("input", this->m_inputObject->getInstance ());
    global ("console", this->m_consoleObject->getInstance ());
    global ("shared", JS_NewObject (this->m_context));
    global ("localStorage", this->m_localStorageObject->getInstance ());
    this->installApi ();
}

ScriptEngine::~ScriptEngine () {
    this->m_unregisterMediaUpdateCallback ();
    this->m_unregisterAlbumArtUpdateCallback ();

    for (const auto& script : this->m_scripts) {
	this->unload (*script);
    }
    this->m_scripts.clear ();

    for (const auto& vector : this->m_vectors) {
	JS_FreeValue (this->m_context, vector);
    }
    JS_FreeValue (this->m_context, this->m_api);
    JS_FreeValue (this->m_context, this->m_globalThis);

    this->m_consoleObject.reset ();
    this->m_engineObject.reset ();
    this->m_inputObject.reset ();
    this->m_scriptPropertiesObject.reset ();
    this->m_localStorageObject.reset ();

    JS_FreeContext (this->m_context);
    JS_FreeRuntime (this->m_runtime);
}

void ScriptEngine::installApi () {
    const auto evaluate = [this] (const std::string_view source, const char* name) {
	JSValue result = JS_Eval (this->m_context, source.data (), source.size (), name, JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException (result)) {
	    logException (this->m_context, name);
	}
	return result;
    };

    JS_FreeValue (this->m_context, evaluate (SCENE_SCRIPT_VECTORS, "<vectors>"));
    for (int i = 0; i < 3; i++) {
	const std::string name = "Vec" + std::to_string (i + 2);
	this->m_vectors[i] = JS_GetPropertyStr (this->m_context, this->m_globalThis, name.c_str ());
    }

    JSValue install = evaluate (SCENE_SCRIPT_API, "<scene-api>");
    JSValue bridge = SceneBridge::create (this->m_context);
    this->m_api = JS_Call (this->m_context, install, JS_UNDEFINED, 1, &bridge);
    if (JS_IsException (this->m_api)) {
	logException (this->m_context, "scene-api");
	this->m_api = JS_UNDEFINED;
    }
    JS_FreeValue (this->m_context, bridge);
    JS_FreeValue (this->m_context, install);
}

ScriptEngine::LoadedModule* ScriptEngine::find (const std::string& key) const {
    const auto found
	= std::ranges::find_if (this->m_scripts, [&key] (const auto& script) { return script->key == key; });
    return found == this->m_scripts.end () ? nullptr : found->get ();
}

// All scripts share the global object. Give each its own layer back before it runs.
void ScriptEngine::activate (LoadedModule& script) {
    if (this->m_runningModule == &script) {
	return;
    }
    this->m_runningModule = &script;
    JS_SetPropertyStr (this->m_context, this->m_globalThis, "thisLayer", JS_DupValue (this->m_context, script.layer));
    JS_SetPropertyStr (this->m_context, this->m_globalThis, "thisObject", JS_DupValue (this->m_context, script.bound));
}

bool ScriptEngine::activate (const std::string& key) {
    auto* script = this->find (key);
    if (script == nullptr || script->stopped) {
	return false;
    }
    this->activate (*script);
    return true;
}

JSValue ScriptEngine::call (LoadedModule& script, const char* name, std::vector<JSValue> arguments) {
    const Run run (*this);
    JSValue result = JS_UNDEFINED;
    if (!JS_IsUndefined (script.module) && !script.stopped) {
	JSValue function = JS_GetPropertyStr (this->m_context, script.module, name);
	if (JS_IsFunction (this->m_context, function)) {
	    this->activate (script);
	    result = JS_Call (
		this->m_context, function, JS_UNDEFINED, static_cast<int> (arguments.size ()), arguments.data ()
	    );
	    // A function that fails every frame says so a few times only
	    if (JS_IsException (result)) {
		if (script.reportedErrors++ < 3) {
		    sLog.error ("Script ", name, "() threw (module '", script.key, "'):");
		    logException (this->m_context, script.key.c_str ());
		} else {
		    JS_FreeValue (this->m_context, JS_GetException (this->m_context));
		}
	    }
	    // Now, while it is known whose they are. Not in the middle of another script, though.
	    if (run.m_outer == nullptr) {
		this->runJobs ();
	    }
	}
	JS_FreeValue (this->m_context, function);
    }
    for (const auto& argument : arguments) {
	JS_FreeValue (this->m_context, argument);
    }
    return result;
}

void ScriptEngine::notify (LoadedModule& script, const char* name, JSValue argument) {
    JS_FreeValue (this->m_context, this->call (script, name, { argument }));
}

void ScriptEngine::callWithValue (LoadedModule& script, const char* name, const std::optional<JSValue> event) {
    DynamicValue inDegrees;
    if (script.degrees) {
	inDegrees.update (glm::degrees (script.value.getVec3 ()), DynamicValue::UpdateSource::Script);
    }
    DynamicValue& seen = script.degrees ? inDegrees : script.value;

    std::vector<JSValue> arguments;
    if (event.has_value ()) {
	arguments.push_back (*event);
    }
    arguments.push_back (this->dynamicToJs (seen));

    JSValue result = this->call (script, name, std::move (arguments));
    const Run run (*this); // reading what it returned may run the script too
    ScopeGuard guard ([this, result] { JS_FreeValue (this->m_context, result); });
    if (JS_IsException (result) || JS_IsUndefined (result) || JS_IsNull (result)) {
	return;
    }
    if (!jsToDynamic (this->m_context, result, seen)) {
	if (!script.reportedTypeError) {
	    script.reportedTypeError = true;
	    sLog.error (
		"ScriptEngine [", script.key, "]: Returned the wrong type for this property. Value left unchanged."
	    );
	}
	return;
    }
    if (script.degrees) {
	script.value.update (glm::radians (seen.getVec3 ()), DynamicValue::UpdateSource::Script);
    }
}

void ScriptEngine::callApi (const char* name, std::vector<JSValue> arguments) {
    const Run run (*this);
    if (JS_IsObject (this->m_api)) {
	JSValue function = JS_GetPropertyStr (this->m_context, this->m_api, name);
	JSValue result
	    = JS_Call (this->m_context, function, this->m_api, static_cast<int> (arguments.size ()), arguments.data ());
	if (JS_IsException (result)) {
	    logException (this->m_context, name);
	}
	JS_FreeValue (this->m_context, result);
	JS_FreeValue (this->m_context, function);
    }
    for (const auto& argument : arguments) {
	JS_FreeValue (this->m_context, argument);
    }
}

void ScriptEngine::runJobs () {
    const Run run (*this);
    // Bounded, as a script may queue a job from every job
    for (int pending = 0; pending < 64; pending++) {
	JSContext* context = nullptr;
	const int state = JS_ExecutePendingJob (this->m_runtime, &context);
	if (state < 0) {
	    logException (context != nullptr ? context : this->m_context, "module job");
	}
	if (state <= 0) {
	    return;
	}
    }
}

void ScriptEngine::eachScript (const std::function<void (LoadedModule&)>& run) {
    for (size_t i = 0; i < this->m_scripts.size (); i++) {
	run (*this->m_scripts[i]);
    }
}

void ScriptEngine::queueScript (
    const std::string& key, const std::string& property, DynamicValue& currentValue, const ScriptableObject& object
) {
    if (this->m_finished || !currentValue.getScriptSource ().has_value () || this->find (key) != nullptr) {
	return;
    }
    this->m_scripts.push_back (
	std::make_unique<LoadedModule> (LoadedModule {
	    .key = key,
	    .property = property,
	    .value = currentValue,
	    .object = object,
	    .degrees = property == "angles" && currentValue.getType () == DynamicValue::Vec3,
	})
    );
}

void ScriptEngine::load (LoadedModule& script) {
    const Run run (*this);
    const auto& source = *script.value.getScriptSource ();
    JSValue compiled = JS_Eval (
	this->m_context, source.c_str (), source.size (), script.key.c_str (),
	JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY
    );

    if (JS_IsException (compiled)) {
	sLog.error ("Script module '", script.key, "' failed to compile:");
	logException (this->m_context, script.key.c_str ());
	return;
    }

    const auto fromApi = [this] (const char* name, std::vector<JSValue> arguments) {
	JSValue function = JS_GetPropertyStr (this->m_context, this->m_api, name);
	JSValue result
	    = JS_Call (this->m_context, function, this->m_api, static_cast<int> (arguments.size ()), arguments.data ());
	if (JS_IsException (result)) {
	    logException (this->m_context, name);
	    result = JS_UNDEFINED;
	}
	for (const auto& argument : arguments) {
	    JS_FreeValue (this->m_context, argument);
	}
	JS_FreeValue (this->m_context, function);
	return result;
    };
    const JSValue id = JS_NewInt32 (this->m_context, script.object.getId ());
    script.layer = fromApi ("layer", { id });
    script.bound = fromApi ("bound", { id, JS_NewString (this->m_context, script.property.c_str ()) });
    this->activate (script);

    auto* definition = static_cast<JSModuleDef*> (JS_VALUE_GET_PTR (compiled));
    JSValue evaluated = JS_EvalFunction (this->m_context, compiled); // consumes `compiled`
    ScopeGuard guard ([this, evaluated] { JS_FreeValue (this->m_context, evaluated); });
    this->runJobs ();

    if (JS_IsException (evaluated)) {
	sLog.error ("Script module '", script.key, "' failed to evaluate:");
	logException (this->m_context, script.key.c_str ());
	return;
    }
    if (script.stopped) {
	return;
    }
    if (JS_PromiseState (this->m_context, evaluated) == JS_PROMISE_REJECTED) {
	JSValue reason = JS_PromiseResult (this->m_context, evaluated);
	const char* text = JS_ToCString (this->m_context, reason);
	sLog.error ("Script module '", script.key, "' evaluation rejected: ", text != nullptr ? text : "<unknown>");
	JS_FreeCString (this->m_context, text);
	JS_FreeValue (this->m_context, reason);
	return;
    }

    script.module = JS_GetModuleNamespace (this->m_context, definition);
    const auto exports = [&] (const char* name) {
	JSValue function = JS_GetPropertyStr (this->m_context, script.module, name);
	const bool found = JS_IsFunction (this->m_context, function);
	JS_FreeValue (this->m_context, function);
	return found;
    };
    static constexpr const char* CURSOR_HOOKS[]
	= { "cursorEnter", "cursorLeave", "cursorMove", "cursorDown", "cursorUp", "cursorClick" };
    script.updates = exports ("update");
    script.cursorEvents = std::ranges::any_of (CURSOR_HOOKS, exports);
}

void ScriptEngine::unload (const LoadedModule& script) {
    JS_FreeValue (this->m_context, script.module);
    JS_FreeValue (this->m_context, script.layer);
    JS_FreeValue (this->m_context, script.bound);
}

void ScriptEngine::start () {
    // Scripts that start here may make layers, whose scripts start before the call that made them returns
    const auto* running = this->m_runningModule;
    const std::string maker = running != nullptr ? running->key : "";
    std::vector<std::string> fresh;
    this->eachScript ([&fresh] (auto& script) {
	if (!std::exchange (script.started, true)) {
	    fresh.push_back (script.key);
	}
    });
    const auto each = [this, &fresh] (const std::function<void (LoadedModule&)>& run) {
	for (const auto& key : fresh) {
	    if (auto* script = this->find (key)) {
		run (*script);
	    }
	}
    };
    each ([this] (auto& script) { this->load (script); });
    each ([this] (auto& script) { this->callWithValue (script, "init"); });
    each ([this] (auto& script) { this->notifySettings (script); });
    this->runJobs ();
    if (!maker.empty ()) {
	this->activate (maker);
    }
}

void ScriptEngine::notifySettings (LoadedModule& script) {
    const auto& properties = this->m_scene.getScene ().project.properties;
    this->notify (script, "applyUserProperties", this->makeProperties (properties));

    JSValue settings = JS_NewObject (this->m_context);
    const char* locale = getenv ("LANG");
    const std::string language
	= locale != nullptr ? std::string (locale).substr (0, std::string_view (locale).find ('.')) : "";
    JS_SetPropertyStr (this->m_context, settings, "language", JS_NewString (this->m_context, language.c_str ()));
    this->notify (script, "applyGeneralSettings", settings);

    JSValue status = JS_NewObject (this->m_context);
    JS_SetPropertyStr (this->m_context, status, "enabled", JS_NewBool (this->m_context, true));
    this->notify (script, "mediaStatusChanged", status);
    if (const auto& media = this->m_mediaSource.getMediaInfo ();
	media.playbackState == Media::MediaSource::Stopped) {
	// no player at all is stopped too, which is when a scene hides what it has for one
	JSValue playback = JS_NewObject (this->m_context);
	JS_SetPropertyStr (
	    this->m_context, playback, "state", JS_NewInt32 (this->m_context, Media::MediaSource::Stopped)
	);
	this->notify (script, "mediaPlaybackChanged", playback);
    } else {
	this->notifyMedia (script, media, nullptr);
    }
}

void ScriptEngine::end (const size_t index) {
    auto& script = *this->m_scripts[index];
    JS_FreeValue (this->m_context, this->call (script, "destroy", {}));
    this->m_engineObject->forgetTimers (script.key);
    ScriptPropertiesObject::forget (script.value);
    if (this->m_runningModule == &script) {
	this->m_runningModule = nullptr;
    }
    this->unload (script);
    this->m_scripts.erase (this->m_scripts.begin () + static_cast<std::ptrdiff_t> (index));
}

void ScriptEngine::unregisterScriptable (const ScriptableObject* object) {
    for (size_t i = 0; i < this->m_scripts.size ();) {
	if (&this->m_scripts[i]->object == object) {
	    this->end (i);
	} else {
	    i++;
	}
    }
}

void ScriptEngine::forgetLayer (const int id) { this->callApi ("layerRemoved", { JS_NewInt32 (this->m_context, id) }); }

void ScriptEngine::finish () {
    this->m_finished = true;
    while (!this->m_scripts.empty ()) {
	this->end (this->m_scripts.size () - 1);
    }
}

void ScriptEngine::tick () {
    ZoneScopedN ("scripts");
    const glm::ivec2 screen = this->m_scene.getScreenSize ();
    if (screen != this->m_screenSize) {
	const bool resized = this->m_screenSize != glm::ivec2 (0);
	this->m_screenSize = screen;
	if (resized) {
	    this->eachScript ([this, &screen] (auto& script) {
		this->notify (script, "resizeScreen", this->makeVector (glm::vec4 (screen, 0.0f, 0.0f), 2));
	    });
	}
    }

    for (const auto& [layer, clip] : std::exchange (this->m_ended, {})) {
	this->callApi ("clipEnded", { JS_NewInt32 (this->m_context, layer), JS_NewInt32 (this->m_context, clip) });
    }
    for (const auto& [layer, event] : std::exchange (this->m_animationEvents, {})) {
	if (const auto* object = this->m_scene.getObject (layer); object != nullptr) {
	    this->notifyAnimationEvent (object, event);
	}
    }
    this->m_engineObject->tick ();
    this->callApi ("tick", { JS_NewFloat64 (this->m_context, this->m_scene.getDeltaTime ()) });
    this->dispatchCursorEvents ();
    this->eachScript ([this] (auto& script) {
	if (script.updates) {
	    this->callWithValue (script, "update");
	}
    });
    this->runJobs ();
}

void ScriptEngine::notifyAnimationEvent (const Render::CObject* object, const AnimationEvent& event) {
    this->eachScript ([&] (auto& script) {
	if (static_cast<const Render::CObject*> (&script.object) != object) {
	    return;
	}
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
	this->callWithValue (script, "animationEvent", argument);
    });
}

void ScriptEngine::notifyCameraEvent (const Render::CObject& camera, const char* type) {
    this->eachScript ([&] (auto& script) {
	if (static_cast<const Render::CObject*> (&script.object) == &camera) {
	    JSValue event = JS_NewObject (this->m_context);
	    JS_SetPropertyStr (this->m_context, event, "type", JS_NewString (this->m_context, type));
	    this->notify (script, "cameraEvent", event);
	}
    });
}

void ScriptEngine::notifyMediaUpdate (const Media::MediaSource::MediaInfo& media) {
    const auto before = std::exchange (this->m_media, media);
    this->eachScript ([&] (auto& script) { this->notifyMedia (script, media, before ? &*before : nullptr); });
}

void ScriptEngine::notifyMedia (
    LoadedModule& script, const Media::MediaSource::MediaInfo& media, const Media::MediaSource::MediaInfo* before
) {
    JSContext* ctx = this->m_context;
    const auto text = [ctx] (const std::string& value) { return JS_NewString (ctx, value.c_str ()); };
    const auto event = [ctx] (std::initializer_list<std::pair<const char*, JSValue>> fields) {
	JSValue object = JS_NewObject (ctx);
	for (const auto& [name, value] : fields) {
	    JS_SetPropertyStr (ctx, object, name, value);
	}
	return object;
    };
    const auto color = [this] (const glm::vec3& value) { return this->makeVector (glm::vec4 (value, 0.0f), 3); };

    // Each script hears of everything once, and of what changed from then on
    const auto changed = [before, &media] (const auto... fields) {
	return before == nullptr || ((before->*fields != media.*fields) || ...);
    };
    using Info = Media::MediaSource::MediaInfo;
    if (changed (&Info::title, &Info::artist, &Info::album)) {
	this->notify (
	    script, "mediaPropertiesChanged",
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
	this->notify (script, "mediaPlaybackChanged", event ({ { "state", JS_NewInt32 (ctx, media.playbackState) } }));
    }
    if (changed (&Info::position, &Info::duration)) {
	this->notify (
	    script, "mediaTimelineChanged",
	    event (
		{ { "position", JS_NewFloat64 (ctx, std::floor (media.position)) },
		  { "duration", JS_NewFloat64 (ctx, std::floor (media.duration)) } }
	    )
	);
    }
    if (changed (&Info::cover)) {
	const bool shown = media.cover != nullptr;
	const auto colors = shown ? media.cover->colors : Media::CoverColors {};
	this->notify (
	    script, "mediaThumbnailChanged",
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

void ScriptEngine::dispatchCursorEvents () {
    if (std::ranges::none_of (this->m_scripts, [] (const auto& script) { return script->cursorEvents; })) {
	return;
    }

    const glm::vec3 position = this->m_scene.getCursorScenePosition ();
    const bool down = this->m_scene.isCursorDown ();
    const bool pressed = down && !this->m_cursorLeftDown;
    const bool released = !down && this->m_cursorLeftDown;
    const bool moved = this->m_lastCursorWorldPosition != position;
    this->m_cursorLeftDown = down;
    // One press opens one shortcut, whichever of its events asks first
    this->m_shortcutOpened = this->m_shortcutOpened && !pressed;
    this->m_lastCursorWorldPosition = position;

    // The layers under the cursor, topmost first, down to one that keeps the cursor to itself
    std::map<const Render::CObject*, glm::vec3> under;
    for (auto* object : this->m_scene.getObjectsByRenderOrder () | std::views::reverse) {
	const auto* layer = dynamic_cast<const ScriptableObject*> (object);
	const auto local
	    = layer != nullptr && layer->takesCursor () ? layer->cursorLocalPosition (position) : std::nullopt;
	if (!local.has_value ()) {
	    continue;
	}
	under.emplace (object, *local);
	if (layer->stopsCursor ()) {
	    break;
	}
    }

    this->eachScript ([&] (auto& script) {
	if (!script.cursorEvents) {
	    return;
	}
	const auto local = under.find (&script.object);
	const bool inside = local != under.end ();
	const auto send = [&] (const char* hook) {
	    JSValue event = JS_NewObject (this->m_context);
	    const glm::vec3 at = inside ? local->second : glm::vec3 (0.0f);
	    JS_SetPropertyStr (
		this->m_context, event, "worldPosition", this->makeVector (glm::vec4 (position, 0.0f), 3)
	    );
	    JS_SetPropertyStr (this->m_context, event, "localPosition", this->makeVector (glm::vec4 (at, 0.0f), 3));
	    const std::string_view name = hook;
	    this->m_inClick = name == "cursorDown" || name == "cursorUp" || name == "cursorClick";
	    this->notify (script, hook, event);
	    this->m_inClick = false;
	};

	if (inside != script.cursorInside) {
	    script.cursorInside = inside;
	    send (inside ? "cursorEnter" : "cursorLeave");
	}
	// A press that started here goes on receiving moves and the release, wherever the cursor is
	if (moved && (inside || script.cursorPressedInside)) {
	    send ("cursorMove");
	}
	if (pressed && inside) {
	    script.cursorPressedInside = true;
	    send ("cursorDown");
	}
	if (released && (inside || script.cursorPressedInside)) {
	    send ("cursorUp");
	    if (inside && script.cursorPressedInside) {
		send ("cursorClick");
	    }
	}
	if (released) {
	    script.cursorPressedInside = false;
	}
    });
}

JSValue ScriptEngine::makeProperties (const std::map<std::string, PropertySharedPtr>& properties) const {
    JSValue result = JS_NewObject (this->m_context);
    for (const auto& [name, property] : properties) {
	JS_SetPropertyStr (this->m_context, result, name.c_str (), SceneBridge::userProperty (*this, *property));
    }
    return result;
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
    this->eachScript ([this, &changed] (auto& script) {
	this->notify (script, "applyUserProperties", this->makeProperties (changed));
    });
}
