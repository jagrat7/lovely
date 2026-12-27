#include "ScriptableObject.h"

#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Builders/UserSettingBuilder.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Scripting;

ScriptableObject::ScriptableObject (Wallpapers::CScene& scene, const Object& object) : CObject (scene, object) {
    // The engine's own layers have none of these
    if (object.solid != nullptr) {
	m_solid = object.solid->value.get ();
	m_stops = object.disablePropagation->value.get ();
	this->registerProperty ("solid", *object.solid->value);
	this->registerProperty ("disablepropagation", *object.disablePropagation->value);
	this->registerProperty ("sortorder", *object.sortOrder->value);
    }
    if (const auto& follow = object.pathFollow) {
	this->registerProperty ("pathfollow", *follow->enabled->value);
	this->registerProperty ("pathprogress", *follow->progress->value);
	this->registerProperty ("pathalign", *follow->align->value);
    }
}

ScriptableObject::~ScriptableObject () {
    this->getScene ().getAnimations ().remove (*this);
    this->getScene ().getScriptEngine ().unregisterScriptable (this);
}

DynamicValue* ScriptableObject::findProperty (const std::string& name) const {
    const auto it = this->m_properties.find (name);
    return it == this->m_properties.end () ? nullptr : it->second;
}

void ScriptableObject::registerProperty (const std::string& key, DynamicValue& value, const std::string& name) {
    if (!this->m_properties.emplace (name, &value).second) {
	return;
    }
    this->getScene ().getScriptEngine ().queueScript (key + "_" + std::to_string (this->getId ()), name, value, *this);
    this->getScene ().getAnimations ().add (value, this, name);
}

void ScriptableObject::registerPathDeform (const PathDeform& bend) {
    this->registerProperty ("pathdeform", *bend.enabled->value);
    this->registerProperty ("pathdeformmode", *bend.mode->value);
    this->registerProperty ("pathdeformprogress", *bend.progress->value);
    this->registerProperty ("pathdeformwidth", *bend.width->value);
    this->registerProperty ("pathdeformlength", *bend.length->value);
    this->registerProperty ("pathdeformfeather", *bend.feather->value);
}

void ScriptableObject::registerEffects (const Image& image) {
    for (size_t index = 0; index < image.effects.size (); index++) {
	const auto& effect = *image.effects[index];
	const std::string key = "effect_" + std::to_string (effect.id) + "_";
	const std::string name = "effect:" + std::to_string (index) + ":";
	this->registerProperty (key + "visible", *effect.visible->value, name + "-1:visible");
	// Each pass has values of its own, even when several use the same uniform
	for (size_t pass = 0; pass < effect.passOverrides.size (); pass++) {
	    const std::string at = std::to_string (pass);
	    for (const auto& [constant, setting] : effect.passOverrides[pass]->constants) {
		this->registerProperty (key + at + "_" + constant, *setting->value, name + at + ":" + constant);
	    }
	}
    }
}

bool ScriptableObject::addEffectValue (const size_t effect, const size_t pass, const std::string& name) {
    const auto* image = effectImage (this->getObject ());
    if (image == nullptr || effect >= image->effects.size () || pass >= image->effects[effect]->passOverrides.size ()) {
	return false;
    }
    auto& constants = image->effects[effect]->passOverrides[pass]->constants;
    const auto [added, isNew] = constants.emplace (name, Data::Builders::UserSettingBuilder::fromValue (0.0f));
    if (isNew) {
	added->second->value->update (DynamicValue::UpdateSource::Initialization);
	const std::string at = std::to_string (pass) + ":" + name;
	this->registerProperty (at, *added->second->value, "effect:" + std::to_string (effect) + ":" + at);
    }
    this->effectsChanged ();
    return true;
}

std::optional<glm::vec3>
ScriptableObject::onPlane (const glm::vec3& position, const glm::vec2& center, const glm::vec2& size) const {
    const auto place = this->getTransform ();
    const glm::vec3 inside = glm::transpose (place.rotation) * (position - place.origin);
    if (place.scale.x == 0.0f || place.scale.y == 0.0f) {
	return std::nullopt;
    }
    const glm::vec2 local = glm::vec2 (inside) / glm::vec2 (place.scale) - center;
    if (std::abs (local.x) > size.x * 0.5f || std::abs (local.y) > size.y * 0.5f) {
	return std::nullopt;
    }
    return glm::vec3 (local, 0.0f);
}
