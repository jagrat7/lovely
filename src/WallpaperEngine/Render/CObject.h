#pragma once

#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <optional>
#include <string>

#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Render/Wallpapers/CScene.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}

namespace WallpaperEngine::Render::Objects {
class CPath;
}

namespace WallpaperEngine::Render {
class CObject : public Helpers::ContextAware, public TypeCaster {
public:
    CObject (Wallpapers::CScene& scene, const Object& object);
    virtual ~CObject () override = default;

    virtual void setup ();
    virtual void render ();

    [[nodiscard]] Wallpapers::CScene& getScene () const;
    [[nodiscard]] const AssetLocator& getAssetLocator () const;
    [[nodiscard]] int getId () const;
    [[nodiscard]] const Object& getObject () const;

    /** The object's place in the space models and lights are drawn in: the world of a 3D scene, or a 2D canvas. */
    [[nodiscard]] glm::mat4 worldMatrix () const;

    /** Where a named point that moves with this object's bones is, from the object's middle with Y up. */
    [[nodiscard]] virtual std::optional<glm::mat4> attachment (const std::string& name) const;

    struct ResolvedTransform {
	glm::vec3 origin;
	glm::vec3 scale;
	/** In scene.json's y-up space */
	glm::mat3 rotation;

	/** Where something placed inside this one ends up */
	[[nodiscard]] ResolvedTransform operator* (const ResolvedTransform& inner) const {
	    return { origin + rotation * (inner.origin * scale), inner.scale * scale, rotation * inner.rotation };
	}
    };

    /** The object's place in the scene, with its parents and the path it follows, y up */
    [[nodiscard]] ResolvedTransform getTransform () const { return this->resolveTransform (m_object); }

    /** The place of what this object carries: its own, or that of a named point on its bones when it has it */
    [[nodiscard]] ResolvedTransform getAnchor (const std::string& attachment) const;

    /** The path the object bends along, when it does and the path is there */
    [[nodiscard]] const Objects::CPath* bendsAlong (const WallpaperEngine::Data::Model::Object& object) const;

protected:
    [[nodiscard]] ResolvedTransform resolveTransform (const WallpaperEngine::Data::Model::Object& object) const;

    [[nodiscard]] glm::mat4 layerProjection (bool perspective) const;

private:
    /**
     * Computes the object's own transform (origin/scale/rotation) without walking the
     * parent chain. Used as the per-node step of resolveTransform.
     */
    [[nodiscard]] static ResolvedTransform localTransform (const WallpaperEngine::Data::Model::Object& object);
    [[nodiscard]] static ResolvedTransform decompose (const glm::mat4& matrix);
    [[nodiscard]] const Objects::CPath* pathLayer (int id) const;

    Wallpapers::CScene& m_scene;
    const Object& m_object;
};
} // namespace WallpaperEngine::Render