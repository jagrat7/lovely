#include "CObject.h"

#include "Camera.h"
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
    } else {
	scale = object.groupScale->value->getVec3 ();
	angles = object.groupAngles->value->getVec3 ();
    }

    return { origin, scale, Objects::Effects::EngineUniforms::layerRotation (angles) };
}

std::optional<glm::mat4> CObject::attachment (const std::string&) const { return std::nullopt; }

CObject::ResolvedTransform CObject::resolveTransform (const Object& object) const {
    constexpr int kMaxParentDepth = 32;

    // Walk up the parent chain leaf-first, bounded by kMaxParentDepth to guard
    // against cycles. chain[0] is the requested object; the last entry is the root.
    const Object* chain[kMaxParentDepth + 1];
    int count = 0;
    const Object* current = &object;
    chain[count++] = current;

    while (current->parent.has_value ()) {
	if (count > kMaxParentDepth) {
	    sLog.error ("Parent transform chain is too deep; possible cycle at object id=", current->id);
	    break;
	}
	const auto* parentObject = this->getScene ().getObject (current->parent.value ());
	if (parentObject == nullptr) {
	    break;
	}
	current = &parentObject->getObject ();
	chain[count++] = current;
    }

    // Accumulate top-down: the root's local transform is already its resolved
    // transform, then fold each child onto its already-resolved parent.
    ResolvedTransform resolved = localTransform (*chain[count - 1]);
    for (int i = count - 2; i >= 0; --i) {
	const ResolvedTransform local = localTransform (*chain[i]);
	const auto* parent = chain[i]->attachment.empty () ? nullptr : this->getScene ().getObject (chain[i + 1]->id);
	if (const auto point = parent ? parent->attachment (chain[i]->attachment) : std::nullopt) {
	    const glm::vec3 size { glm::length (glm::vec3 ((*point)[0])), glm::length (glm::vec3 ((*point)[1])),
				   glm::length (glm::vec3 ((*point)[2])) };
	    const auto turned = glm::mat3 (
		glm::vec3 ((*point)[0]) / std::max (size.x, 1e-6f), glm::vec3 ((*point)[1]) / std::max (size.y, 1e-6f),
		glm::vec3 ((*point)[2]) / std::max (size.z, 1e-6f)
	    );
	    resolved = { resolved.origin + resolved.rotation * (glm::vec3 ((*point)[3]) * resolved.scale),
			 resolved.scale * size, resolved.rotation * turned };
	}
	resolved = { resolved.origin + resolved.rotation * (local.origin * resolved.scale),
		     local.scale * resolved.scale, resolved.rotation * local.rotation };
    }

    return resolved;
}

glm::mat4 CObject::layerProjection (const bool perspective) const {
    const auto& cam = this->getScene ().getCamera ();
    if (!perspective) {
	// ortho scenes: lookAt is identity here (editor-viewport state, runtime-inert);
	// perspective scenes: the 3D view belongs to models, never to 2D layers
	return cam.isOrthogonal () ? cam.getScreenProjection () * cam.getLookAt () : cam.getScreenProjection ();
    }
    const float sceneW = cam.getWidth ();
    const float sceneH = cam.getHeight ();
    // Wallpaper Engine draws perspective layers of an orthographic scene with
    // perspectiveoverridefov, and the scene fov otherwise
    const float projFov = glm::radians (cam.isOrthogonal () ? cam.getOverrideFov () : cam.getFov ());
    const float eyeZ = (sceneH * 0.5f) / std::tan (projFov * 0.5f);
    const float nearz = std::max (cam.getNearZ (), 1.0f);
    const float farz = std::max (cam.getFarZ (), eyeZ + 10.0f * sceneH);

    const glm::mat4 proj = glm::perspective (projFov, sceneW / sceneH, nearz, farz);
    const glm::mat4 view
	= glm::lookAt (glm::vec3 (0.0f, 0.0f, eyeZ), glm::vec3 (0.0f, 0.0f, 0.0f), glm::vec3 (0.0f, 1.0f, 0.0f));
    // an ortho scene's view is the camera shake pan, which moves these layers too
    return proj * view * (cam.isOrthogonal () ? cam.getLookAt () : glm::mat4 (1.0f));
}
