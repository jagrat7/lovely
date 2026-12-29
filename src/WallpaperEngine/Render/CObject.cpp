#include "CObject.h"

#include "Camera.h"
#include "Objects/CPath.h"
#include "Objects/Effects/EngineUniforms.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;

CObject::CObject (Wallpapers::CScene& scene, const Object& object) :
    Helpers::ContextAware (scene), m_scene (scene), m_object (object) { }

void CObject::setup () { }
void CObject::render () { }

Wallpapers::CScene& CObject::getScene () const { return this->m_scene; }

const AssetLocator& CObject::getAssetLocator () const { return this->getScene ().getAssetLocator (); }

int CObject::getId () const { return this->m_object.id; }

const Object& CObject::getObject () const { return this->m_object; }

CObject::ResolvedTransform CObject::localTransform (const Object& object) {
    glm::vec3 origin = object.origin->value->getVec3 ();
    glm::vec3 scale = glm::vec3 (1.0f);
    glm::vec3 angles = glm::vec3 (0.0f);

    if (object.is<Image> ()) {
	const auto* image = object.as<Image> ();
	scale = image->scale->value->getVec3 ();
	angles = image->angles->value->getVec3 ();
    } else if (object.is<Text> ()) {
	const auto* text = object.as<Text> ();
	scale = text->scale->value->getVec3 ();
	angles = text->groupAngles->value->getVec3 ();
    } else if (object.is<Particle> ()) {
	const auto* particle = object.as<Particle> ();
	scale = particle->scale->value->getVec3 ();
	angles = particle->angles->value->getVec3 ();
    } else if (object.is<ModelObject> ()) {
	const auto* model = object.as<ModelObject> ();
	scale = model->scale->value->getVec3 ();
	angles = model->angles->value->getVec3 ();
    } else {
	scale = object.groupScale->value->getVec3 ();
	angles = object.groupAngles->value->getVec3 ();
    }

    return { origin, scale, Objects::Effects::EngineUniforms::layerRotation (angles) };
}

const Objects::CPath* CObject::pathLayer (const int id) const {
    return dynamic_cast<const Objects::CPath*> (this->getScene ().getObject (id));
}

const Objects::CPath* CObject::bendsAlong (const Object& object) const {
    const auto* image = effectImage (object);
    if (image == nullptr || image->pathDeform == nullptr || !image->pathDeform->enabled->value->getBool ()) {
	return nullptr;
    }
    const auto* path = this->pathLayer (image->pathDeform->source);
    return path != nullptr && !path->getCurve ().getSamples ().empty () ? path : nullptr;
}

CObject::ResolvedTransform CObject::decompose (const glm::mat4& matrix) {
    const glm::mat3 axes (matrix);
    const glm::vec3 size { glm::length (axes[0]), glm::length (axes[1]), glm::length (axes[2]) };
    return { glm::vec3 (matrix[3]), size,
	     { axes[0] / std::max (size.x, 1e-6f), axes[1] / std::max (size.y, 1e-6f),
	       axes[2] / std::max (size.z, 1e-6f) } };
}

std::optional<glm::mat4> CObject::attachment (const std::string&) const { return std::nullopt; }

CObject::ResolvedTransform CObject::resolveTransform (const Object& object) const {
    // Bounds the walk up, which a cycle would make endless
    constexpr int kMaxParentDepth = 32;

    ResolvedTransform resolved = localTransform (object);
    const Object* current = &object;
    for (int depth = 0;; depth++) {
	if (depth > kMaxParentDepth) {
	    sLog.error ("Parent transform chain is too deep; possible cycle at object id=", current->id);
	    break;
	}
	// A path takes the place of the parent of what follows it or bends along it
	const CObject* parent = nullptr;
	if (const auto* bend = this->bendsAlong (*current)) {
	    parent = bend;
	} else if (const auto& follow = current->pathFollow; follow != nullptr && follow->enabled->value->getBool ()) {
	    if (const auto* path = this->pathLayer (follow->source)) {
		const auto pose = path->getCurve ().at (follow->progress->value->getFloat ());
		const float turn = follow->align->value->getBool () ? std::atan2 (pose.tangent.y, pose.tangent.x) : 0.0f;
		resolved = ResolvedTransform { pose.position, glm::vec3 (1.0f),
					       Objects::Effects::EngineUniforms::layerRotation ({ 0.0f, 0.0f, turn }) }
		    * resolved;
		parent = path;
	    }
	}
	if (parent == nullptr && current->parent.has_value ()) {
	    parent = this->getScene ().getObject (*current->parent);
	    const auto point = parent != nullptr && !current->attachment.empty ()
		? parent->attachment (current->attachment)
		: std::nullopt;
	    if (point.has_value ()) {
		resolved = decompose (*point) * resolved;
	    }
	}
	if (parent == nullptr) {
	    break;
	}
	current = &parent->getObject ();
	resolved = localTransform (*current) * resolved;
    }

    return resolved;
}

CObject::ResolvedTransform CObject::getAnchor (const std::string& attachment) const {
    const auto place = this->getTransform ();
    const auto point = attachment.empty () ? std::nullopt : this->attachment (attachment);
    return point.has_value () ? place * decompose (*point) : place;
}

glm::mat4 CObject::worldMatrix () const {
    const auto place = this->resolveTransform (this->getObject ());
    return this->getScene ().getCamera ().sceneToWorld () * glm::translate (glm::mat4 (1.0f), place.origin)
	* glm::scale (glm::mat4 (place.rotation), place.scale);
}

glm::mat4 CObject::layerProjection (const bool perspective) const {
    const auto& cam = this->getScene ().getCamera ();
    if (!cam.isOrthogonal ()) {
	return cam.getLayerViewProjection ();
    }
    if (!perspective) {
	return cam.getScreenProjection () * cam.getLookAt ();
    }
    const float sceneW = cam.getWidth ();
    const float sceneH = cam.getHeight ();
    // Wallpaper Engine draws perspective layers of an orthographic scene with perspectiveoverridefov
    const float projFov = glm::radians (cam.getOverrideFov ());
    const float eyeZ = (sceneH * 0.5f) / std::tan (projFov * 0.5f);
    const float nearz = std::max (cam.getNearZ (), 1.0f);
    const float farz = std::max (cam.getFarZ (), eyeZ + 10.0f * sceneH);

    const glm::mat4 proj = glm::perspective (projFov, sceneW / sceneH, nearz, farz);
    const glm::mat4 view
	= glm::lookAt (glm::vec3 (0.0f, 0.0f, eyeZ), glm::vec3 (0.0f, 0.0f, 0.0f), glm::vec3 (0.0f, 1.0f, 0.0f));
    // an ortho scene's view is the camera shake pan, which moves these layers too
    return proj * view * cam.getLookAt ();
}
