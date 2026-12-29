#pragma once

#include "Adapters/VectorAdapter.h"
#include "ConsoleObject.h"
#include "EngineObject.h"
#include "InputObject.h"
#include "LocalStorageObject.h"
#include "Modules/ScriptModule.h"
#include "SceneObject.h"

#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Media/MediaSource.h"

namespace WallpaperEngine::Media {
class MediaSource;
}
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
namespace Adapters {
    class ScriptableObjectAdapter;
}
using namespace WallpaperEngine::Data::Model;

class ScriptEngine {
public:
    struct LoadedModule {
	std::string key;
	/** The property of its layer that the script is on */
	std::string property;
	bool reportedTypeError = false;
	DynamicValue& value;
	JSValue module;
	JSValue layer = JS_UNDEFINED;
	/** What it calls thisObject */
	JSValue bound = JS_UNDEFINED;
	// WE script-space object angles are DEGREES; engine-space angles are RADIANS.
	// For "angles_*" modules this stable mirror carries the degrees view across the
	// update() call (linked vector args write through to it, and it must outlive the
	// call because scripts may retain the arg). Null for every other property.
	std::shared_ptr<DynamicValue> degreesMirror = nullptr;
	const ScriptableObject* object = nullptr;
	bool cursorEvents = false;
	bool cursorInside = false;
	bool cursorPressedInside = false;
    };
    struct JSObjectAdapters {
	std::unique_ptr<Adapters::VectorAdapter<4>> vec4;
	std::unique_ptr<Adapters::VectorAdapter<3>> vec3;
	std::unique_ptr<Adapters::VectorAdapter<2>> vec2;
	std::unique_ptr<Adapters::ScriptableObjectAdapter> object;
    };

    ~ScriptEngine ();
    ScriptEngine (Render::Wallpapers::CScene& scene, Media::MediaSource& mediaSource);
    ScriptEngine (const ScriptEngine&) = delete;
    ScriptEngine& operator= (const ScriptEngine&) = delete;

    JSRuntime* getRuntime () const { return m_runtime; }
    JSContext* getContext () const { return m_context; }
    JSValue getGlobalThis () const { return m_globalThis; }
    LoadedModule* getRunningModule () const { return m_runningModule; }
    JSValue dynamicToJs (DynamicValue& value) const;
    /** The value on its own: a script that changes this vector does not change the value */
    JSValue copyToJs (const DynamicValue& value) const;
    /** Gives target what a script assigned to it, as far as its type can hold it; returns whether it could */
    static bool assign (JSContext* ctx, JSValueConst value, DynamicValue& target);
    static void logException (JSContext* ctx, const char* context);

    /**
     * Evaluate a WallpaperEngine script's update() function.
     *
     * @param key The full JS script text (ES6 module with export function update(value))
     * @param currentValue The current value to pass to update()
     * @return The modified value from update(), or a copy of currentValue on error
     */
    void queueScript (
	const std::string& property, const std::string& key, DynamicValue& currentValue, ScriptableObject& object
    );
    /**
     * Runs what was queued while the scene was made: every script's own code, then every init, and then each hears of
     * the user's settings and the media that plays. A script that is queued later runs at once.
     */
    void start ();
    void unregisterScriptable (const ScriptableObject* object);

    void notifyUserPropertiesChanged (const std::map<std::string, Data::Model::PropertySharedPtr>& changed);

    /** Calls animationEvent(event, value) in every script on the object, and keeps what it returns. */
    void notifyAnimationEvent (const Render::CObject* object, const Data::Model::AnimationEvent& event);

    /**
     * Runs a frame tick in the javascript engine. Dispatches any pending events,
     * timeouts, intervals AND calls any update() functions.
     */
    void tick ();

    /** Whether a script may open a user's shortcut now: once per click, and only while handling it */
    bool takeShortcut ();

    const JSObjectAdapters& getAdapters () const { return m_adapters; }
    const Render::Wallpapers::CScene& getScene () const { return m_scene; }
    const std::map<std::string, std::unique_ptr<Modules::ScriptModule>>& getModules () const { return m_modules; }
    /** The given settings of the wallpaper as scripts see them */
    [[nodiscard]] JSValue
    buildUserPropertiesObject (const std::map<std::string, Data::Model::PropertySharedPtr>& changed) const;

private:
    JSValue call (JSValue module, int argc, JSValueConst argv[], const char* name);

    void installBuiltins ();

    struct QueuedScript {
	std::string property;
	std::string key;
	DynamicValue* value;
	ScriptableObject* object;
    };
    std::vector<QueuedScript> m_queued;
    bool m_started = false;

    /** Runs the script's own code, returns nullptr when it fails */
    LoadedModule* load (const QueuedScript& script);
    void callInit (LoadedModule& module);
    void callUpdate (LoadedModule& module);
    void notifySettings (LoadedModule& module);
    /** Calls a script's event function with what it hears about, which it takes over */
    void notify (LoadedModule& module, const char* hook, JSValue event);

    void notifyMediaUpdate (const Media::MediaSource::MediaInfo& media);
    /** Tells a script what changed since `before`, or everything without it */
    void notifyMedia (
	LoadedModule& module, const Media::MediaSource::MediaInfo& media, const Media::MediaSource::MediaInfo* before
    );
    std::optional<Media::MediaSource::MediaInfo> m_media;

    void dispatchCursorEvents ();
    JSValue makeCursorEvent (const glm::vec3& worldPosition, const glm::vec3& localPosition);

    bool m_cursorLeftDown = false;
    /** A script is handling a press, a release or a click */
    bool m_inClick = false;
    bool m_shortcutOpened = false;
    std::optional<glm::vec3> m_lastCursorWorldPosition;

    JSRuntime* m_runtime = nullptr;
    JSContext* m_context = nullptr;
    JSValue m_globalThis;
    Render::Wallpapers::CScene& m_scene;
    std::unique_ptr<EngineObject> m_engineObject;
    std::unique_ptr<InputObject> m_inputObject;
    std::unique_ptr<SceneObject> m_sceneObject;
    std::unique_ptr<ConsoleObject> m_consoleObject;
    std::unique_ptr<ScriptPropertiesObject> m_scriptPropertiesObject;
    std::unique_ptr<LocalStorageObject> m_localStorageObject;

    std::map<std::string, std::unique_ptr<Modules::ScriptModule>> m_modules = {};
    std::map<std::string, LoadedModule> m_scriptModules = {};

    LoadedModule* m_runningModule = nullptr;
    friend class ScriptTimers;
    void activateModule (LoadedModule& module);

    bool m_builtinsInstalled = false;
    Media::MediaSource& m_mediaSource;
    std::function<void ()> m_unregisterMediaUpdateCallback;
    std::function<void ()> m_unregisterAlbumArtUpdateCallback;

    JSObjectAdapters m_adapters;
};
} // namespace WallpaperEngine::Scripting
