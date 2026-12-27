#pragma once

#include <glm/mat3x3.hpp>
#include <string>

#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Render/Wallpapers/CScene.h"

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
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

protected:
    struct ResolvedTransform {
	glm::vec3 origin;
	glm::vec3 scale;
	/** In scene.json's y-up space */
	glm::mat3 rotation;
    };

    [[nodiscard]] ResolvedTransform resolveTransform (const WallpaperEngine::Data::Model::Object& object) const;

    /** The object's place in the space models and lights are drawn in: the world of a 3D scene, or a 2D canvas. */
    [[nodiscard]] glm::mat4 worldMatrix () const;

    [[nodiscard]] glm::mat4 layerProjection (bool perspective) const;

private:
    /**
     * Computes the object's own transform (origin/scale/rotation) without walking the
     * parent chain. Used as the per-node step of resolveTransform.
     */
    [[nodiscard]] static ResolvedTransform localTransform (const WallpaperEngine::Data::Model::Object& object);

    Wallpapers::CScene& m_scene;
    const Object& m_object;
};
} // namespace WallpaperEngine::Render