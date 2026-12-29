#include "LocalStorageObject.h"

#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>

using namespace WallpaperEngine::Scripting;

namespace {
/** All the values of one location, as Wallpaper Engine allows */
constexpr size_t MAX_BYTES = 100000;

// null when a script rebinds a method to a foreign receiver (localStorage.get.call(null));
// every caller must guard
LocalStorageObject* opaque (JSValueConst thisVal) {
    JSClassID classId;
    return static_cast<LocalStorageObject*> (JS_GetAnyOpaque (thisVal, &classId));
}

std::optional<std::string> textOf (JSContext* ctx, const int argc, JSValueConst* argv, const int index) {
    if (index >= argc || JS_IsUndefined (argv[index])) {
	return std::nullopt;
    }
    const char* text = JS_ToCString (ctx, argv[index]);
    if (text == nullptr) {
	JS_FreeValue (ctx, JS_GetException (ctx));
	return std::nullopt;
    }
    std::string result = text;
    JS_FreeCString (ctx, text);
    return result;
}

LocalStorageObject::Location*
locationOf (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv, const int index) {
    auto* storage = opaque (thisVal);
    return storage == nullptr ? nullptr
			      : &storage->at (textOf (ctx, argc, argv, index).value_or ("screen") == "global");
}

JSValue lsGet (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    const auto key = textOf (ctx, argc, argv, 0);
    const auto* location = locationOf (ctx, thisVal, argc, argv, 1);
    const auto* value = key.has_value () && location != nullptr ? location->findItem (*key) : nullptr;
    if (value == nullptr) {
	return JS_UNDEFINED;
    }
    const JSValue parsed = JS_ParseJSON (ctx, value->c_str (), value->size (), "<localStorage>");
    if (JS_IsException (parsed)) {
	JS_FreeValue (ctx, JS_GetException (ctx));
	return JS_NewString (ctx, value->c_str ());
    }
    return parsed;
}

JSValue
store (JSContext* ctx, LocalStorageObject::Location& location, const std::string& key, const std::string& value) {
    if (!location.setItem (key, value, MAX_BYTES)) {
	return JS_ThrowRangeError (ctx, "localStorage is full: a location holds up to %zu bytes", MAX_BYTES);
    }
    return JS_UNDEFINED;
}

JSValue lsSet (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    const auto key = textOf (ctx, argc, argv, 0);
    auto* location = locationOf (ctx, thisVal, argc, argv, 2);
    if (argc < 2 || !key.has_value () || location == nullptr) {
	return JS_UNDEFINED;
    }
    JSValue json = JS_JSONStringify (ctx, argv[1], JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsException (json)) {
	return json;
    }
    const auto text = textOf (ctx, 1, &json, 0);
    JS_FreeValue (ctx, json);
    return text.has_value () ? store (ctx, *location, *key, *text) : JS_UNDEFINED;
}

JSValue lsDelete (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    const auto key = textOf (ctx, argc, argv, 0);
    auto* location = locationOf (ctx, thisVal, argc, argv, 1);
    return JS_NewBool (ctx, key.has_value () && location != nullptr && location->removeItem (*key));
}

JSValue lsClear (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    auto* location = locationOf (ctx, thisVal, argc, argv, 0);
    if (location == nullptr) {
	return JS_FALSE;
    }
    location->clear ();
    return JS_TRUE;
}

// A browser's names for the same things, which some wallpapers use

JSValue lsGetItem (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    const auto key = textOf (ctx, argc, argv, 0);
    const auto* location = locationOf (ctx, thisVal, 0, argv, 0);
    const auto* value = key.has_value () && location != nullptr ? location->findItem (*key) : nullptr;
    return value == nullptr ? JS_NULL : JS_NewString (ctx, value->c_str ());
}

JSValue lsSetItem (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    const auto key = textOf (ctx, argc, argv, 0);
    const auto value = textOf (ctx, argc, argv, 1);
    auto* location = locationOf (ctx, thisVal, 0, argv, 0);
    return key.has_value () && value.has_value () && location != nullptr ? store (ctx, *location, *key, *value)
									 : JS_UNDEFINED;
}

JSValue lsLength (JSContext* ctx, JSValueConst thisVal, int, JSValueConst*) {
    const auto* storage = opaque (thisVal);
    return JS_NewInt64 (ctx, storage != nullptr ? static_cast<int64_t> (storage->at (false).getItems ().size ()) : 0);
}

JSValue lsKey (JSContext* ctx, JSValueConst thisVal, const int argc, JSValueConst* argv) {
    const auto* storage = opaque (thisVal);
    int n = 0;
    if (storage == nullptr || argc < 1 || JS_ToInt32 (ctx, &n, argv[0]) < 0) {
	return JS_NULL;
    }
    const auto& items = storage->at (false).getItems ();
    return n < 0 || n >= static_cast<int> (items.size ())
	? JS_NULL
	: JS_NewString (ctx, std::next (items.begin (), n)->first.c_str ());
}
} // namespace

LocalStorageObject::LocalStorageObject (ScriptEngine& engine, Render::Wallpapers::CScene& scene) :
    m_engine (engine), m_classId (0) {
    const char* home = std::getenv ("HOME");
    const std::filesystem::path base = (home && home[0] != '\0')
	? std::filesystem::path (home) / ".local" / "share" / "lwe" / "storage"
	: std::filesystem::temp_directory_path () / "lwe" / "storage";

    std::error_code ec;
    std::filesystem::create_directories (base, ec);

    const auto& project = scene.getScene ().project;
    std::string storageId = project.workshopId.empty () ? scene.getScene ().filename : project.workshopId;
    for (char& c : storageId) {
	if (c == '/' || c == '\\') {
	    c = '_';
	}
    }
    if (storageId.empty ()) {
	storageId = "default";
    }

    this->m_screen.load (base / (storageId + ".json"));
    this->m_global.load (base / (storageId + ".global.json"));

    this->m_definition = { .class_name = "ILocalStorage" };
    JS_NewClassID (this->m_engine.getRuntime (), &this->m_classId);
    JS_NewClass (this->m_engine.getRuntime (), this->m_classId, &this->m_definition);

    auto* ctx = this->m_engine.getContext ();
    this->m_instance = JS_NewObjectClass (ctx, this->m_classId);
    JS_DupValue (ctx, this->m_instance);
    JS_SetOpaque (this->m_instance, this);

    const auto define = [&] (const char* name, JSValue value) {
	JS_DefinePropertyValueStr (ctx, this->m_instance, name, value, JS_PROP_ENUMERABLE);
    };
    const auto method = [&] (const char* name, JSCFunction* function, const int length) {
	define (name, JS_NewCFunction (ctx, function, name, length));
    };
    define ("LOCATION_SCREEN", JS_NewString (ctx, "screen"));
    define ("LOCATION_GLOBAL", JS_NewString (ctx, "global"));
    method ("get", lsGet, 1);
    method ("set", lsSet, 2);
    method ("delete", lsDelete, 1);
    method ("clear", lsClear, 0);
    method ("remove", lsDelete, 1);
    method ("removeItem", lsDelete, 1);
    method ("getItem", lsGetItem, 1);
    method ("setItem", lsSetItem, 2);
    method ("key", lsKey, 1);
    JSAtom length = JS_NewAtom (ctx, "length");
    JS_DefinePropertyGetSet (
	ctx, this->m_instance, length, JS_NewCFunction (ctx, lsLength, "get", 0), JS_UNDEFINED, JS_PROP_ENUMERABLE
    );
    JS_FreeAtom (ctx, length);
}

LocalStorageObject::~LocalStorageObject () { JS_FreeValue (this->m_engine.getContext (), this->m_instance); }

const std::string* LocalStorageObject::Location::findItem (const std::string& key) const {
    const auto it = this->m_data.find (key);
    return it != this->m_data.end () ? &it->second : nullptr;
}

bool LocalStorageObject::Location::setItem (const std::string& key, const std::string& value, const size_t limit) {
    size_t bytes = value.size ();
    for (const auto& [name, other] : this->m_data) {
	bytes += name == key ? 0 : other.size ();
    }
    if (bytes > limit) {
	return false;
    }
    auto& stored = this->m_data[key];
    // Scripts store the same thing over and over, and each save writes a file
    if (stored != value) {
	stored = value;
	this->save ();
    }
    return true;
}

bool LocalStorageObject::Location::removeItem (const std::string& key) {
    if (this->m_data.erase (key) == 0) {
	return false;
    }
    this->save ();
    return true;
}

void LocalStorageObject::Location::clear () {
    this->m_data.clear ();
    this->save ();
}

void LocalStorageObject::Location::load (const std::filesystem::path& file) {
    this->m_storagePath = file;
    std::ifstream in (this->m_storagePath);
    if (!in.good ()) {
	return;
    }

    try {
	const auto json = nlohmann::json::parse (in);
	for (const auto& [key, value] : json.items ()) {
	    if (value.is_string ()) {
		this->m_data[key] = value.get<std::string> ();
	    }
	}
    } catch (const std::exception& e) {
	sLog.error ("localStorage: could not parse ", this->m_storagePath.string (), ": ", e.what ());
    }
}

void LocalStorageObject::Location::save () const {
    nlohmann::json json = nlohmann::json::object ();
    for (const auto& [key, value] : this->m_data) {
	json[key] = value;
    }

    const auto tmp = this->m_storagePath.string () + ".tmp";
    std::ofstream out (tmp, std::ios::trunc);
    if (!out.good ()) {
	sLog.error ("localStorage: cannot write ", tmp);
	return;
    }
    // a script may store text cut in the middle of a character
    out << json.dump (1, ' ', false, nlohmann::json::error_handler_t::replace);
    out.close ();
    // a failed write (ENOSPC) must not rename a truncated file over the good store
    if (!out.good ()) {
	sLog.error ("localStorage: write failed for ", tmp);
	std::error_code rmec;
	std::filesystem::remove (tmp, rmec);
	return;
    }

    std::error_code ec;
    std::filesystem::rename (tmp, this->m_storagePath, ec);
    if (ec) {
	sLog.error ("localStorage: rename failed for ", this->m_storagePath.string (), ": ", ec.message ());
    }
}
