#pragma once

#include "ConsoleObject.h"
#include "EngineObject.h"
#include "InputObject.h"
#include "LocalStorageObject.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Media/MediaSource.h"

extern "C" {
#include "quickjs.h"
}

namespace WallpaperEngine::Render {
class CObject;
}

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Scripting {
class ScriptPropertiesObject;
class ScriptableObject;
using namespace WallpaperEngine::Data::Model;

class ScriptEngine {
public:
    /** The script on one property. */
    struct LoadedModule {
	/** Names it in messages, and finds it again after a script it called may have removed it */
	std::string key;
	/** The property's name in the script API, see ScriptableObject::PropertyEntry */
	std::string property;
	DynamicValue& value;
	const ScriptableObject& object;
	JSValue module = JS_UNDEFINED;
	JSValue layer = JS_UNDEFINED;
	/** `thisObject`: the layer, or the effect, material or particle instance the property is on */
	JSValue bound = JS_UNDEFINED;
	/** Scripts see angles in degrees, the engine keeps radians */
	bool degrees = false;
	/** A start() has it, so one inside that leaves it alone */
	bool started = false;
	/** It ran for too long without ending, and isn't called any more */
	bool stopped = false;
	bool reportedTypeError = false;
	int reportedErrors = 0;
	bool updates = false;
	bool cursorEvents = false;
	bool cursorInside = false;
	bool cursorPressedInside = false;
    };

    /**
     * Something of a script runs while one of these is there. A script that doesn't end is stopped, as nothing is
     * drawn meanwhile. A run inside another, such as the script of a layer that a script makes, has its own time.
     */
    class Run {
    public:
	explicit Run (ScriptEngine& engine) : m_engine (engine), m_outer (std::exchange (engine.m_run, this)) { }
	~Run ();
	Run (const Run&) = delete;
	Run& operator= (const Run&) = delete;

    private:
	friend class ScriptEngine;
	ScriptEngine& m_engine;
	Run* m_outer;
	/** This thread's processor time when QuickJS first asked, which it doesn't for short runs */
	std::optional<std::chrono::nanoseconds> m_start;
    };

    ScriptEngine (Render::Wallpapers::CScene& scene, Media::MediaSource& mediaSource);
    ~ScriptEngine ();
    ScriptEngine (const ScriptEngine&) = delete;
    ScriptEngine& operator= (const ScriptEngine&) = delete;

    JSRuntime* getRuntime () const { return m_runtime; }
    JSContext* getContext () const { return m_context; }
    JSValue getGlobalThis () const { return m_globalThis; }
    LoadedModule* getRunningModule () const { return m_runningModule; }
    Render::Wallpapers::CScene& getScene () const { return m_scene; }

    /** A copy of the value for scripts: a number, a string, a boolean, or a Vec2, Vec3 or Vec4 of their own. */
    JSValue dynamicToJs (const DynamicValue& value) const;
    [[nodiscard]] JSValue makeVector (const glm::vec4& value, int components) const;
    /**
     * Writes what a script gave into a property, which keeps its type.
     *
     * @return Whether it could be written
     */
    static bool jsToDynamic (JSContext* ctx, JSValueConst value, DynamicValue& target);
    static void logException (JSContext* ctx, const char* context);

    /** Takes in the property's script, if it has one. It runs from start() on, once the whole scene is there. */
    void queueScript (
	const std::string& key, const std::string& property, DynamicValue& currentValue, const ScriptableObject& object
    );
    /** Ends the scripts on an object that goes away */
    void unregisterScriptable (const ScriptableObject* object);
    /** Forgets the object scripts have for a layer that is gone */
    void forgetLayer (int id);
    /** Ends every script, while all layers are still there */
    void finish ();

    /** Runs the module and init() of every script that hasn't started, then tells it the wallpaper's settings. */
    void start ();

    void notifyUserPropertiesChanged (const std::map<std::string, PropertySharedPtr>& changed);

    /** Calls animationEvent(event, value) in every script on the object, and keeps what it returns. */
    void notifyAnimationEvent (const Render::CObject* object, const AnimationEvent& event);

    /** Calls cameraEvent(event) in every script on a camera layer. */
    void notifyCameraEvent (const Render::CObject& camera, const char* type);

    /** The same before the next frame, for what happens while a frame is drawn, when scripts can't change layers */
    void queueAnimationEvent (const int layer, AnimationEvent event) {
	this->m_animationEvents.emplace_back (layer, std::move (event));
    }

    /** Runs the callbacks of a puppet's animation layer that reached its end, before the next frame. */
    void notifyEnded (int layer, int clip) { this->m_ended.emplace_back (layer, clip); }

    /** Runs a frame: due timers, engine.animate, cursor events, then every update(). */
    void tick ();

    /** Whether a script may open a user's shortcut now: once per click, and only while handling it */
    bool takeShortcut ();

    /** Runs what scripts left for later, such as the rest of an async function. */
    void runJobs ();

    /** Makes a script the running one, with its layer as `thisLayer`. False when it is gone or was stopped. */
    bool activate (const std::string& key);
    [[nodiscard]] bool hasScript (const std::string& key) const { return this->find (key) != nullptr; }

private:
    void installApi ();
    void load (LoadedModule& script);
    void unload (const LoadedModule& script);
    /** Calls a script's destroy() and lets go of it */
    void end (size_t index);
    void activate (LoadedModule& script);
    LoadedModule* find (const std::string& key) const;

    /** Calls the script's function if it has it. The caller frees the result. */
    JSValue call (LoadedModule& script, const char* name, std::vector<JSValue> arguments);
    /** The same for a function whose result means nothing */
    void notify (LoadedModule& script, const char* name, JSValue argument);
    /** Calls a function that gets the property's value and may return a new one */
    void callWithValue (LoadedModule& script, const char* name, std::optional<JSValue> event = std::nullopt);
    void callApi (const char* name, std::vector<JSValue> arguments);
    /** QuickJS asks this now and then while a script runs. Whether to stop it. */
    static int interrupt (JSRuntime* runtime, void* engine);

    /** Runs over the scripts by place, as one may add layers with scripts of their own */
    void eachScript (const std::function<void (LoadedModule&)>& run);

    void notifyMediaUpdate (const Media::MediaSource::MediaInfo& media);
    /** @param before What the script heard last, or null when it has heard nothing yet */
    void notifyMedia (
	LoadedModule& script, const Media::MediaSource::MediaInfo& media, const Media::MediaSource::MediaInfo* before
    );
    void notifySettings (LoadedModule& script);
    void dispatchCursorEvents ();
    [[nodiscard]] JSValue makeProperties (const std::map<std::string, PropertySharedPtr>& properties) const;

    bool m_cursorLeftDown = false;
    /** A script is handling a press, a release or a click */
    bool m_inClick = false;
    bool m_shortcutOpened = false;
    std::optional<glm::vec3> m_lastCursorWorldPosition;
    glm::ivec2 m_screenSize = {};

    JSRuntime* m_runtime = nullptr;
    JSContext* m_context = nullptr;
    JSValue m_globalThis = JS_UNDEFINED;
    /** Vec2, Vec3 and Vec4 */
    JSValue m_vectors[3] = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    /** What scene-api.js returns for the engine to call */
    JSValue m_api = JS_UNDEFINED;
    Render::Wallpapers::CScene& m_scene;
    std::unique_ptr<EngineObject> m_engineObject;
    std::unique_ptr<InputObject> m_inputObject;
    std::unique_ptr<ConsoleObject> m_consoleObject;
    std::unique_ptr<ScriptPropertiesObject> m_scriptPropertiesObject;
    std::unique_ptr<LocalStorageObject> m_localStorageObject;

    std::vector<std::unique_ptr<LoadedModule>> m_scripts = {};
    LoadedModule* m_runningModule = nullptr;
    Run* m_run = nullptr;
    /** Processor time a script gets for one run. Halved for each one stopped, as many layers may have the same. */
    std::chrono::nanoseconds m_allowed = std::chrono::seconds (2);
    /** Animation layers that ended while the frame was drawn, when scripts can't change layers */
    std::vector<std::pair<int, int>> m_ended = {};
    std::vector<std::pair<int, AnimationEvent>> m_animationEvents = {};
    bool m_finished = false;

    Media::MediaSource& m_mediaSource;
    std::optional<Media::MediaSource::MediaInfo> m_media;
    std::function<void ()> m_unregisterMediaUpdateCallback;
    std::function<void ()> m_unregisterAlbumArtUpdateCallback;
};
} // namespace WallpaperEngine::Scripting
