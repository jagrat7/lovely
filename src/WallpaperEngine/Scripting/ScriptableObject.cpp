#include "ScriptableObject.h"

#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"

#include <ranges>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Scripting;

ScriptableObject::~ScriptableObject () {
    this->getScene ().forgetObjectAnimations (*this);
    this->getScene ().getScriptEngine ().unregisterScriptable (this);
}

ScriptableObject::ScriptableObject (Wallpapers::CScene& scene, const Object& object) : CObject (scene, object) {
    if (const auto& follow = object.pathFollow) {
	this->registerProperty ("pathfollow", *follow->enabled->value);
	this->registerProperty ("pathprogress", *follow->progress->value);
	this->registerProperty ("pathalign", *follow->align->value);
    }
}

void ScriptableObject::registerPathDeform (const PathDeform& bend) {
    this->registerProperty ("pathdeform", *bend.enabled->value);
    this->registerProperty ("pathdeformmode", *bend.mode->value);
    this->registerProperty ("pathdeformprogress", *bend.progress->value);
    this->registerProperty ("pathdeformwidth", *bend.width->value);
    this->registerProperty ("pathdeformlength", *bend.length->value);
    this->registerProperty ("pathdeformfeather", *bend.feather->value);
}

DynamicValue& ScriptableObject::getProperty (const std::string& name) {
    const auto it = this->m_properties.find (name);

    if (it == this->m_properties.end ()) {
	sLog.exception ("Property '" + name + "' not found on object '" + this->getObject ().name + "'");
    }

    return it->second.value;
}

const std::map<std::string, ScriptableObject::PropertyEntry>& ScriptableObject::getProperties () const {
    return this->m_properties;
}

void ScriptableObject::registerProperty (const std::string& name, DynamicValue& value) {
    auto inserted = this->m_properties.emplace (
	name, PropertyEntry { .key = name + "_" + std::to_string (this->getId ()), .value = value }
    );

    if (!inserted.second) {
	return;
    }

    this->getScene ().getScriptEngine ().queueScript (
	name, inserted.first->second.key, inserted.first->second.value, *this
    );
    this->getScene ().queueAnimation (inserted.first->second.value, *this);
}
