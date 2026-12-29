#pragma once
#include "quickjs.h"
#include <filesystem>
#include <map>
#include <string>

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}
namespace WallpaperEngine::Scripting {
class ScriptEngine;

class LocalStorageObject {
public:
    LocalStorageObject (ScriptEngine& engine, Render::Wallpapers::CScene& scene);
    ~LocalStorageObject ();

    JSValue getInstance () const { return m_instance; }

    /** Values in a file of their own */
    class Location {
    public:
	void load (const std::filesystem::path& file);
	[[nodiscard]] const std::string* findItem (const std::string& key) const;
	/** @return False when all values would take more bytes than the limit */
	bool setItem (const std::string& key, const std::string& value, size_t limit);
	bool removeItem (const std::string& key);
	void clear ();
	[[nodiscard]] const std::map<std::string, std::string>& getItems () const { return m_data; }

    private:
	void save () const;

	std::map<std::string, std::string> m_data;
	std::filesystem::path m_storagePath;
    };

    /**
     * What a wallpaper keeps for one instance, or for all of them. All instances run in one engine here, so
     * both are kept once per wallpaper, apart from each other
     */
    [[nodiscard]] Location& at (bool global) { return global ? m_global : m_screen; }
    [[nodiscard]] const Location& at (bool global) const { return global ? m_global : m_screen; }

private:
    ScriptEngine& m_engine;

    Location m_screen;
    Location m_global;

    JSClassID m_classId;
    JSClassDef m_definition {};
    JSValue m_instance;
};
} // namespace WallpaperEngine::Scripting
