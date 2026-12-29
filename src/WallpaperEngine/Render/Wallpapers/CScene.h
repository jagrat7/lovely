#pragma once

#include <functional>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "WallpaperEngine/Render/Camera.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Render/Objects/PuppetModel.h"
#include "WallpaperEngine/Render/SceneLighting.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

namespace WallpaperEngine::Render {
class Camera;
class CObject;
namespace Objects {
    class CCamera;
}
}

namespace WallpaperEngine::Render::Wallpapers {
using namespace WallpaperEngine::Data::Model;

// "WxH" to a size, {0,0} for anything else; the LWE_CLAMPOUTPUT test override reads through it
[[nodiscard]] glm::ivec2 parseOutputSize (const char* text);

// "x,y" in [0, 1] of the viewport, y down like a mouse driver's normalized (), to the pointer
// LWE_MOUSE_POS pins; nothing for anything else
[[nodiscard]] std::optional<glm::dvec2> parseMousePin (const char* text);

// "N" or "A-B" to the frames, counted from 1, that LWE_MOUSE_CLICK holds the left button down;
// {0,0} for anything else
[[nodiscard]] glm::ivec2 parseClickFrames (const char* text);

struct RenderOrder {
    std::vector<int> ids;
    size_t steps = 0;
};

[[nodiscard]] RenderOrder renderOrder (const ObjectList& objects, const std::function<bool (int)>& created);

class CreationWalk {
public:
    CreationWalk (
	const ObjectList& objects, std::function<bool (int)> created, std::function<void (const Object&)> create
    );

    void visit (const Object& root);
    [[nodiscard]] size_t steps () const;

private:
    struct Frame {
	const Object* object;
	size_t next;
    };

    void enter (const Object& object);

    std::function<bool (int)> m_created;
    std::function<void (const Object&)> m_create;
    std::unordered_map<int, const Object*> m_firstById;
    std::unordered_set<const Object*> m_attempted;
    std::unordered_set<int> m_resolving;
    std::vector<Frame> m_stack;
    size_t m_steps = 0;
};

class CScene final : public CWallpaper {
public:
    CScene (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    ~CScene () override;

    [[nodiscard]] Scripting::ScriptEngine& getScriptEngine () const;
    [[nodiscard]] Camera& getCamera () const;

    [[nodiscard]] const Scene& getScene () const;

    [[nodiscard]] std::shared_ptr<const CFBO> getActiveRenderTarget () const;
    [[nodiscard]] std::shared_ptr<const CFBO> resolveRenderTarget (const std::shared_ptr<const CFBO>& requested) const;
    [[nodiscard]] bool isRenderingToComposition () const;
    [[nodiscard]] bool hasAuthoredChildren (int parentId) const;

    void queueAnimation (Data::Model::DynamicValue& value, CObject& object);
    void forgetObjectAnimations (const CObject& object);

    /** A property's timeline, as scripts play it */
    struct AnimatedPropertyEntry {
	Data::Model::DynamicValue* value = nullptr;
	CObject* object = nullptr;
	double elapsedTime = 0.0;
	double rate = 1.0;
	bool started = false;
	bool completed = false;
	bool paused = false;
    };
    /** The timeline that moves a value, or nullptr. Good until the next object is created or removed. */
    [[nodiscard]] AnimatedPropertyEntry* findAnimation (const Data::Model::DynamicValue& value);
    /** Gives the value what its timeline has at its current time */
    static void applyAnimation (const AnimatedPropertyEntry& entry);

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] int getHeight () const override;
    void setPause (bool newState) override;
    void setAudioVolume (int volume) override;

    // LWE_SSFACTOR resolution clamp for the scene target and composition layers; the cap is the largest output times
    // the scene factor (the show's ssfactor, else LWE_SSFACTOR, default 1). The size keeps its aspect and never grows:
    // fit and stretch shrink it inside the cap, fill and default until one side meets it; 0 or below leaves it as is.
    [[nodiscard]] glm::vec2 clampToCap (glm::vec2 size) const override;
    [[nodiscard]] glm::vec2 clampToEffectCap (glm::vec2 size) const;

    /**
     * Dimensions of the LARGEST SINGLE SCREEN the wallpaper plays on: the largest live output
     * on the desktop, the largest monitor for a window (Output::largestScreenSize), so a bench
     * window clamps the way the desktop does. Output::getFullWidth/getFullHeight give the
     * multi-output SPAN instead. LWE_CLAMPOUTPUT=WxH overrides it for measurement.
     */
    [[nodiscard]] glm::ivec2 largestOutputSize () const;
    [[nodiscard]] bool isCompositeShared (int id) const { return m_sharedCompositeIds.contains (id); }

    [[nodiscard]] std::pair<std::shared_ptr<CFBO>, std::shared_ptr<CFBO>>
    leaseCompositePair (int id, glm::vec2 size, uint32_t flags, TextureFormat format);
    /** The scene copy all REFRACT particle systems sample; each one must fill it right before it draws */
    [[nodiscard]] std::shared_ptr<CFBO> getRefractFBO ();
    /** true when this scene runs the HDR bloom ladder (bloom && hdr): layer
     *  composites must be FLOAT so pre-clamp >1 brightness reaches the prefilter */
    [[nodiscard]] bool isHdrBloom () const { return m_hdrBloom; }

    // Time accessors used by dynamic text layers (CText + ScriptEngine).
    // Read from the application-wide g_Time/g_TimeLast globals that other
    // renderers already consume via extern (e.g. CParticle).
    [[nodiscard]] float getTime () const;
    [[nodiscard]] float getDeltaTime () const;
    [[nodiscard]] float getFps () const;
    /** What pulls on ropes in this scene right now */
    [[nodiscard]] Objects::PuppetModel::Weather getWeather () const;

    const glm::vec2* getMousePosition () const;
    const glm::vec2* getMousePositionLast () const;
    const glm::vec2* getMousePositionNormalized () const;
    const glm::vec4* getPointerState () const;
    const glm::vec2* getParallaxDisplacement () const;
    const glm::vec2* getParallaxPosition () const;
    /** Camera parallax translation for an object, taken from its root ancestor's origin and depth. */
    [[nodiscard]] glm::vec2 parallaxOffset (const Object& object) const;

    [[nodiscard]] const std::vector<CObject*>& getObjectsByRenderOrder () const;
    [[nodiscard]] const CObject* getObject (int id) const;

    /** Lights of each shape */
    static constexpr int MAX_LIGHTS = 32;
    /** Point lights with shadows, which take six views each */
    static constexpr int MAX_POINT_SHADOWS = 4; // per-type capacity of the generated lighting module
    struct SceneLight {
	enum class Type { Point, Spot, Directional, Tube };
	Type type = Type::Point;
	glm::vec3 position {}; // centered GL world space (same flip as objects); unused for directionals
	glm::vec3 direction {}; // unit vector from the calibrated rotation pipeline (see updateLights)
	glm::vec3 color {}; // authored color premultiplied by intensity
	float radius = 0.0f; // authored falloff radius (scene units)
	float exponent = 0.0f; // authored falloff exponent
	float innerConeDeg = 0.0f; // spots only: authored cone angles, degrees
	float outerConeDeg = 0.0f;
	int lightId = -1;
	glm::vec3 tubeEnd {};
	float sourceSize = 0.0f;
	bool castShadow = false;
	glm::vec3 cascadeDistances {}; // directionals: nested cascade far distances
	int spotShadowFeature = -1; // atlas feature index, -1 = unshadowed
	glm::ivec3 dirShadowFeatures { -1 }; // three cascade feature indices
	int pointShadowSlot = -1; // 2x3 atlas block slot
    };

    [[nodiscard]] const std::vector<SceneLight>& getLights () const { return m_lightState; }

    static constexpr int MAX_SHADOW_FEATURES = 16;
    static constexpr int SHADOW_ATLAS_SIZE = 2048;
    static constexpr int SHADOW_ATLAS_GUARD = 2;
    struct ShadowStage {
	int featureCount = 0; // features assigned this scene (fixed at load)
	int viewCount = 0; // total atlas cells incl. six per point block
	std::array<glm::mat4, MAX_SHADOW_FEATURES> matrices {};
	/** Near and far of each view, for its depth in scene units; a far of 0 is sunlight, whose depth is even */
	std::array<glm::vec4, MAX_SHADOW_FEATURES> ranges {};
	std::array<glm::vec4, MAX_POINT_SHADOWS> pointRanges {};
	std::array<glm::vec4, MAX_SHADOW_FEATURES> transforms {}; // atlas cell xywh in [0,1]
	std::array<float, MAX_SHADOW_FEATURES> enabled {};
	std::array<glm::ivec4, MAX_SHADOW_FEATURES> viewports {}; // pixel cells (render side)
	std::array<glm::vec4, MAX_POINT_SHADOWS> pointProjections {};
	std::array<glm::vec4, MAX_POINT_SHADOWS> pointTransforms {}; // 2x3 block xywh in [0,1]
	std::array<float, MAX_POINT_SHADOWS> pointEnabled {};
	std::array<std::array<glm::mat4, 6>, MAX_POINT_SHADOWS> pointMatrices {};
	std::array<std::array<glm::ivec4, 6>, MAX_POINT_SHADOWS> pointViewports {};
    };

    [[nodiscard]] const ShadowStage& getShadowStage () const { return m_shadowStage; }
    [[nodiscard]] const std::shared_ptr<const CFBO>& getShadowAtlas () const { return _rt_shadowAtlas; }

    /** The picture a spot light throws, and the way from the world to it. */
    struct Cookie {
	int lightId = -1;
	std::string name;
	std::shared_ptr<const TextureProvider> texture;
	glm::mat4 matrix {};
    };
    [[nodiscard]] const Cookie& getCookie () const { return m_cookie; }
    [[nodiscard]] bool groupAncestorsVisible (const Object& object) const;
    /** Null in a 2D scene */
    [[nodiscard]] SceneLighting* getLighting () const { return m_lighting.get (); }

    struct SceneFog {
	bool distanceEnabled = false;
	bool heightEnabled = false;
	glm::vec4 distanceParams = {};
	glm::vec4 heightParams = {};
    };

    [[nodiscard]] const SceneFog& getFog () const { return m_fog; }

    /** A random number from 0 up to, and not including, `count`. */
    [[nodiscard]] static size_t randomIndex (size_t count);
    /** The camera layer the scene is seen through, or null. */
    [[nodiscard]] Objects::CCamera* getActiveCamera () const { return m_activeCamera; }

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    void setResting (bool resting) override;
    void updateMouse (const glm::ivec4& viewport);

    friend class CWallpaper;

private:
    /**
     * Makes a scene with no layers. The public constructor starts from it, because C++ runs the destructor
     * of an object whose first constructor finished: a scene that fails to load halfway frees its layers.
     */
    struct Empty { };
    CScene (
	Empty, const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    Render::CObject* createObject (const Object& object);
    Render::CObject* dispatchObjectType (const Object& object);
    /** Recomputes m_lightState from the scene's light objects (colors/intensity can be dynamic) */
    /** Whether the picture a light projects is there */
    bool loadCookie (const std::string& name);
    void updateLights ();
    /** Plays the camera layers' paths, and picks the one the scene is seen through */
    void updateCameras ();
    void collectSharedComposites (const Scene& scene);
    void reportPoolHighWater () const;
    [[nodiscard]] glm::vec2 clampToFactor (glm::vec2 size, float factor) const;

    std::unique_ptr<Scripting::ScriptEngine> m_scriptEngine;
    std::unique_ptr<Camera> m_camera;
    /** Bottom layer first */
    std::vector<Objects::CCamera*> m_cameras = {};
    Objects::CCamera* m_activeCamera = nullptr;
    /** The paths a scene lists beside its view, from before camera layers */
    std::unique_ptr<CameraSequence> m_scenePaths;
    Cookie m_cookie;
    std::unique_ptr<SceneLighting> m_lighting;
    std::vector<SceneLighting::Beam> m_beams = {};
    int m_canvasWidth = 0;
    int m_canvasHeight = 0;
    ObjectUniquePtr m_bloomObjectData;
    CObject* m_bloomObject = nullptr;
    bool m_hdrBloom = false;
    /** the show's scene factor: clampToCap never grows the scene target, shrinks it inside the largest output times
     *  this under fit and stretch, and under fill and default until one side meets it; 0 or below leaves it as is */
    float m_ssfactor = 1.0f;
    float m_clampComposites = 1.0f;
    std::map<int, CObject*> m_objects = {};
    std::shared_ptr<const CFBO> m_compositionRenderTarget = nullptr;
    void tickAnimations ();
    void simulateParticles ();
    double m_particleSimCostUs { 0.0 };
    std::vector<AnimatedPropertyEntry> m_animatedProperties = {};
    std::vector<CObject*> m_objectsByRenderOrder = {};
    std::vector<DynamicValue*> m_scriptedValues = {};
    ObjectUniquePtr m_generalData;
    std::unique_ptr<CObject> m_generalScripts;
    glm::vec2 m_mousePosition = {};
    glm::vec2 m_mousePositionLast = {};
    glm::vec2 m_mousePositionNormalized = {};
    glm::vec4 m_pointerState = {};
    bool m_pointerDown = false;
    int m_mouseFrame = 0;
    glm::vec2 m_parallaxDisplacement = {};
    // g_ParallaxPosition semantics: 0.5,0.5 = at-rest center (shader does pos*2-1);
    // an unbound uniform reads 0,0 = pointer pinned to a corner at full amplitude
    glm::vec2 m_parallaxPosition = { 0.5f, 0.5f };
    std::shared_ptr<const CFBO> _rt_4FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_8FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_Bloom = nullptr;
    std::shared_ptr<const CFBO> _rt_shadowAtlas = nullptr;
    std::shared_ptr<CFBO> m_refractFBO = nullptr;
    std::set<int> m_sharedCompositeIds = {};
    std::map<std::string, std::pair<std::shared_ptr<CFBO>, std::shared_ptr<CFBO>>> m_compositePool = {};
    std::map<std::string, int> m_poolLeaseCount = {};
    int m_poolDedicatedCount = 0;
    int m_clearProbeCount = 0;
    std::vector<const Light*> m_lights = {};
    void setupShadowStage ();
    void updateFogState ();
    static glm::vec4 calculateFogParams (float start, float end, float startDensity, float endDensity);
    void stageShadowMatrices ();
    void renderShadowAtlas ();
    bool m_shadowStageBuilt = false;
    ShadowStage m_shadowStage {};
    SceneFog m_fog {};
    std::map<int, int> m_spotFeatureByLight = {};
    std::map<int, glm::ivec3> m_dirFeaturesByLight = {};
    std::map<int, int> m_pointSlotByLight = {};
    std::vector<SceneLight> m_lightState = {};
};
} // namespace WallpaperEngine::Render::Wallpaper
