#pragma once

#include <memory>

#include <glm/glm.hpp>
#include <utility>

#include "Object.h"
#include "Types.h"
#include "WallpaperEngine/Data/Assets/PictureFile.h"
#include "WallpaperEngine/Data/Utils/TypeCaster.h"

namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Data::Utils;

struct WallpaperData {
    std::string filename;
    Project& project;
};

class Wallpaper : public TypeCaster, public WallpaperData {
public:
    explicit Wallpaper (WallpaperData data) noexcept : TypeCaster (), WallpaperData (std::move (data)) { };
    ~Wallpaper () override = default;
};

class Video final : public Wallpaper {
public:
    explicit Video (WallpaperData data) noexcept : Wallpaper (std::move (data)) { }

    ~Video () override = default;
};

/** A picture shown by its path. */
class PictureWallpaper final : public Wallpaper {
public:
    PictureWallpaper (WallpaperData data, std::shared_ptr<Assets::PictureFile> file) noexcept :
	Wallpaper (std::move (data)), file (std::move (file)) { }

    ~PictureWallpaper () override = default;

    const std::shared_ptr<Assets::PictureFile> file;
};

class Web final : public Wallpaper {
public:
    explicit Web (WallpaperData data) noexcept : Wallpaper (std::move (data)) { }

    ~Web () override = default;
};

struct SceneData {
    struct {
	UserSettingUniquePtr ambient;
	UserSettingUniquePtr skylight;
	UserSettingUniquePtr clear;
    } colors;
    struct Fog {
	struct Layer {
	    UserSettingUniquePtr enabled;
	    UserSettingUniquePtr color;
	    UserSettingUniquePtr start;
	    UserSettingUniquePtr end;
	    UserSettingUniquePtr startDensity;
	    UserSettingUniquePtr endDensity;
	};
	Layer distance;
	Layer height;
    } fog;
    /**
     * Camera configuration
     */
    struct Camera {
	/** Enable fade effect */
	UserSettingUniquePtr fade;
	/** Used by the software to allow the users to preview the background or not? */
	bool preview;

	/**
	 * Bloom effect configuration
	 */
	struct {
	    /** If bloom is enabled or not */
	    UserSettingUniquePtr enabled;
	    /** Bloom's strength to pass onto the shader */
	    UserSettingUniquePtr strength;
	    /** Bloom's threshold to pass onto the shader */
	    UserSettingUniquePtr threshold;
	    /** Bloom's tint color (g_BloomTint in the downsample shaders) */
	    UserSettingUniquePtr tint;
	    UserSettingUniquePtr hdr;
	    /** bloomhdr* knobs (defaults = the editor's untouched values) */
	    UserSettingUniquePtr hdrIterations;
	    UserSettingUniquePtr hdrScatter;
	    UserSettingUniquePtr hdrFeather;
	    UserSettingUniquePtr hdrStrength;
	    UserSettingUniquePtr hdrThreshold;
	} bloom;
	/**
	 * Parallax effect configuration
	 */
	struct {
	    UserSettingUniquePtr enabled;
	    UserSettingUniquePtr amount;
	    UserSettingUniquePtr delay;
	    UserSettingUniquePtr mouseInfluence;
	} parallax;

	/**
	 * Shake effect configuration
	 */
	struct {
	    UserSettingUniquePtr enabled;
	    UserSettingUniquePtr amplitude;
	    UserSettingUniquePtr roughness;
	    UserSettingUniquePtr speed;
	} shake;

	/**
	 * Position configuration
	 */
	struct {
	    UserSettingUniquePtr center;
	    UserSettingUniquePtr eye;
	    UserSettingUniquePtr up;
	    /** The paths older 3D scenes list beside the view, which the camera plays with no camera layer */
	    std::vector<CameraPath> paths;
	} configuration;

	/**
	 * Projection information
	 */
	struct {
	    int width;
	    int height;
	    bool isAuto;
	    /** general.orthogonalprojection == null: a true perspective-camera scene
	     *  (fov-driven; e.g. 3047596375 "Blue Thinker"). Canvas dims fall back to
	     *  the output like isAuto; the camera path decides projection separately. */
	    bool isPerspective;
	    UserSettingUniquePtr nearz;
	    UserSettingUniquePtr farz;
	    UserSettingUniquePtr fov;
	    UserSettingUniquePtr overrideFov;
	    UserSettingUniquePtr zoom;
	} projection;
    } camera;

    bool transparentSorting = false;
    /** Draws layers by their sortorder instead of their place in the scene */
    bool customSortOrder = false;
    /** Clocks that animations anywhere in the scene share, by their ids */
    std::map<int, AnimationTimeline> globalAnimations;

    /** What pulls on the ropes of puppets and models */
    struct {
	UserSettingUniquePtr gravityDirection;
	UserSettingUniquePtr gravityStrength;
	UserSettingUniquePtr windEnabled;
	UserSettingUniquePtr windDirection;
	UserSettingUniquePtr windStrength;
    } physics;

    ObjectList objects;
};

class Scene final : public Wallpaper, public SceneData {
public:
    explicit Scene (WallpaperData data, SceneData sceneData) noexcept :
	Wallpaper (std::move (data)), SceneData (std::move (sceneData)) { }

    ~Scene () override = default;
};
} // namespace WallpaperEngine::Data::Model
