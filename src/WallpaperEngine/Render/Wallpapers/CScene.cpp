#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/UserTexture.h"
#include "WallpaperEngine/Render/TextureCache.h"
#include "WallpaperEngine/Render/Objects/CCamera.h"
#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CCamera.h"
#include "WallpaperEngine/Render/Objects/CLight.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/CPath.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CSprite.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include "WallpaperEngine/Render/Objects/Effects/EngineUniforms.h"

#include "WallpaperEngine/Render/WallpaperState.h"

#include "CScene.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Profiling.h"

#include "WallpaperEngine/Application/WallpaperApplication.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"
#include "WallpaperEngine/Render/Drivers/Output/OutputViewport.h"
#include "WallpaperEngine/Render/LoadQuality.h"
#include "WallpaperEngine/Render/MipResidency.h"
#include "WallpaperEngine/Render/Shaders/ShaderUnit.h"
#include "WallpaperEngine/Render/Utils/WorkPool.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <random>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#undef GLM_ENABLE_EXPERIMENTAL
#include <limits>
#include <ranges>
#include <typeinfo>
#include <unordered_map>

extern float g_Time;
extern float g_TimeLast;
extern float g_Daytime;

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Render::Wallpapers;

namespace {
class PropertyOwner final : public Scripting::ScriptableObject {
public:
    PropertyOwner (CScene& scene, const Object& object) : CObject (scene, object), ScriptableObject (scene, object) { }
    using ScriptableObject::registerProperty;
};
}

CScene::CScene (
    Empty, const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) :
    CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode),
    m_animations (wallpaper.as<Scene> ()->globalAnimations) { }

CScene::CScene (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) : CScene (Empty {}, wallpaper, context, audioContext, scalingMode, clampMode) {
    // the shader rewrites kept while the scene loads are dropped however the load ends
    struct ForgetRewrites {
	~ForgetRewrites () { Shaders::ShaderUnit::forgetCompatibilityRewrites (); }
    } forgetRewrites;

    // caller should check this, if not a std::bad_cast is good to throw
    auto scene = wallpaper.as<Scene> ();

    // read once per scene; the detail switch gates every texture this scene resolves
    const auto& quality = context.getApp ().getContext ().settings.render.quality;
    this->m_ssfactor = LoadQuality::ssfactor (quality.ssfactor);
    this->m_clampComposites = LoadQuality::clampComposites (quality.clampComposites);
    MipResidency::setEnabled (LoadQuality::texdetailAuto (quality.texdetail));

    // mip residency: decide per-texture cappability from the data model BEFORE any
    // texture resolves (the cache is shared, so eligibility cannot be first-caller-
    // decides). Inert when the detail switch is off.
    MipResidency::buildReferenceMap (*scene);

    // setup scripting engine
    this->m_scriptEngine = std::make_unique<Scripting::ScriptEngine> (*this, context.getMediaSource ());
    // setup the scene camera
    this->m_camera = std::make_unique<Camera> (*this, scene->camera);
    this->updateFogState ();

    float width = scene->camera.projection.width;
    float height = scene->camera.projection.height;

    if (scene->camera.projection.isPerspective) {
	// a 3D scene has no canvas: it is drawn as large as the screen
	const glm::ivec2 screen = this->largestOutputSize ();
	width = static_cast<float> (screen.x);
	height = static_cast<float> (screen.y);
    } else if (scene->camera.projection.isAuto) {
	glm::vec2 maxExtent = { 0.0f, 0.0f };

	for (const auto& object : scene->objects) {
	    if (!object->is<Image> ()) {
		continue;
	    }

	    const auto* image = object->as<Image> ();
	    if (!image->origin || !image->origin->value) {
		continue;
	    }

	    const glm::vec3 origin = image->origin->value->getVec3 ();
	    const glm::vec2 halfSize = image->size / 2.0f;

	    maxExtent.x = glm::max (maxExtent.x, glm::abs (origin.x) + halfSize.x);
	    maxExtent.y = glm::max (maxExtent.y, glm::abs (origin.y) + halfSize.y);
	}

	if (maxExtent.x > 0.0f && maxExtent.y > 0.0f) {
	    width = maxExtent.x * 2.0f;
	    height = maxExtent.y * 2.0f;
	} else {
	    width = this->getContext ().getOutput ().getFullWidth ();
	    height = this->getContext ().getOutput ().getFullHeight ();
	    sLog.debug ("Auto projection: falling back to screen resolution ", width, "x", height);
	}
    }

    this->m_parallaxDisplacement = { 0, 0 };

    // CANVAS dims (authored layout space) vs camera VIEW dims (canvas / general.zoom)
    // are distinct spaces: layout, FBO sizing and the present pass live in canvas space;
    // only projection construction consumes the zoomed view extent. Coupling them made
    // zoom resize the scene FBO (zoom 0.5 = 4x VRAM; deep zoom-out = GL size bomb).
    this->m_canvasWidth = static_cast<int> (width);
    this->m_canvasHeight = static_cast<int> (height);

    this->registerSettings ();

    if (!scene->camera.configuration.paths.empty ()) {
	this->m_scenePaths = std::make_unique<CameraSequence> (
	    scene->camera.configuration.paths, CameraSequence::Rules {}, randomIndex
	);
    }

    if (scene->camera.projection.isPerspective) {
	this->m_camera->setPerspectiveProjection (width, height);
	this->m_lighting = std::make_unique<SceneLighting> (
	    *this, LightingQuality::named (context.getApp ().getContext ().settings.render.quality.lighting)
	);
    } else {
	this->m_camera->setOrthogonalProjection (width, height);
    }

    sLog.error (
	"LWE-DEBUG isAuto=", scene->camera.projection.isAuto, " rawProj=", scene->camera.projection.width, "x",
	scene->camera.projection.height, " usedProj=", width, "x", height,
	" output=", this->getContext ().getOutput ().getFullWidth (), "x",
	this->getContext ().getOutput ().getFullHeight ()
    );

    // Layers keep their format, so a scene that may turn to HDR later has room for it from the start
    const auto& bloom = scene->camera.bloom;
    const auto possible = [] (const UserSettingUniquePtr& setting) {
	return setting->value->getBool () || setting->property != nullptr
	    || setting->value->getScriptSource ().has_value () || setting->value->getAnimation ().has_value ();
    };
    if (possible (bloom.enabled) && possible (bloom.hdr)) {
	this->m_sceneFormat = TextureFormat_RGBA16161616f;
	this->m_hdrBloom = true;
    }

    // setup framebuffers here as they're required for the scene setup
    this->setupFramebuffers ();

    this->_rt_shadowAtlas
	= this->create ("_rt_shadowAtlas", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { 1, 1 }, { 1, 1 });
    this->alias ("_alias_lightCookie", "_rt_shadowAtlas");
    // stands in by name: a pass that fades near what is behind it reads the lighting's own depth
    this->create ("_rt_FullDepthBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { 1, 1 }, { 1, 1 });

    // set clear color
    const glm::vec3 clearColor = scene->colors.clear->value->getVec3 ();

    glClearColor (clearColor.r, clearColor.g, clearColor.b, 1.0f);

    if (getenv ("LWE_CLEARPROBE") != nullptr) {
	GLfloat cc[4] = {};
	glGetFloatv (GL_COLOR_CLEAR_VALUE, cc);
	sLog.out (
	    "LWE-CLEARPROBE ctor scene=", static_cast<const void*> (this), " clearColor=", cc[0], ",", cc[1], ",",
	    cc[2], ",", cc[3]
	);
    }

    this->collectSharedComposites (*scene);

    static const bool skipGate = [] () {
	const char* e = getenv ("LWE_SKIPGATE");
	return e == nullptr || std::string (e) != "0";
    }();
    const auto& skipObjs = this->getContext ().getApp ().getContext ().settings.render.debug.skipObjects;
    CreationWalk creation (
	scene->objects, [this] (const int id) { return this->m_objects.contains (id); },
	[this] (const Object& object) { this->createObject (object); }
    );
    for (const auto& object : scene->objects) {
	if (skipGate && !skipObjs.empty () && std::ranges::find (skipObjs, object->id) != skipObjs.end ()) {
	    continue;
	}
	creation.visit (*object);
    }

    // copy over objects by render order
    const auto order = renderOrder (scene->objects, [this] (const int id) { return this->m_objects.contains (id); });

    for (const int id : order.ids) {
	this->m_objectsByRenderOrder.emplace_back (this->m_objects.at (id));
    }

    this->updateBloom ();
    // Layers are all there now, so scripts can find any of them
    this->m_scriptEngine->start ();

    this->reportPoolHighWater ();
}

void CScene::updateBloom () {
    static const bool s_noBloom = getenv ("LWE_NOBLOOM") != nullptr;
    const auto& settings = this->getScene ().camera.bloom;
    if (s_noBloom || !settings.enabled->value->getBool ()) {
	return;
    }
    const bool hdr = settings.hdr->value->getBool ();
    const int iterations = hdr ? std::clamp (settings.hdrIterations->value->getInt (), 1, 12) : 0;
    if (iterations != this->m_bloomLevels) {
	// The passes depend on nothing else; what they are given changes in place below
	this->m_bloomLevels = iterations;
	this->buildBloom (hdr, iterations);
    }
    if (this->m_bloomObject == nullptr) {
	return;
    }

    const auto number = [] (const UserSettingUniquePtr& setting) { return setting->value->getFloat (); };
    const float threshold = number (settings.hdrThreshold);
    const float knee = threshold * number (settings.hdrFeather);
    const std::map<std::string, DynamicValue> values {
	{ "bloomstrength",
	  DynamicValue (
	      hdr ? number (settings.hdrStrength)
		      / (1.0f + std::pow (number (settings.hdrScatter), static_cast<float> (iterations - 2)))
		  : number (settings.strength)
	  ) },
	{ "bloomthreshold", DynamicValue (number (settings.threshold)) },
	{ "bloomtint", DynamicValue (settings.tint->value->getVec3 ()) },
	{ "scatter", DynamicValue (number (settings.hdrScatter)) },
	{ "blend",
	  DynamicValue (glm::vec4 (threshold, threshold - knee, 2.0f * knee, 0.25f / std::max (knee, 1e-5f))) },
    };
    for (const auto& effect : this->m_bloomObjectData->as<Image> ()->effects) {
	for (const auto& pass : effect->passOverrides) {
	    for (const auto& [name, setting] : pass->constants) {
		if (const auto value = values.find (name); value != values.end ()) {
		    setting->value->update (value->second, DynamicValue::UpdateSource::Script);
		}
	    }
	}
    }
}

void CScene::buildBloom (const bool hdr, const int iterations) {
    if (this->m_bloomObject != nullptr) {
	std::erase (this->m_objectsByRenderOrder, this->m_bloomObject);
	this->m_objects.erase (-1);
	delete std::exchange (this->m_bloomObject, nullptr);
    }

    if (!hdr && this->_rt_Bloom == nullptr) {
	const glm::vec2 full (this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());
	const auto target = [this] (const char* name, const glm::vec2& size) {
	    return this->create (name, TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, size, size);
	};
	this->_rt_4FrameBuffer = target ("_rt_4FrameBuffer", full / 4.0f);
	this->_rt_8FrameBuffer = target ("_rt_8FrameBuffer", full / 8.0f);
	this->_rt_Bloom = target ("_rt_Bloom", full / 8.0f);
    }

    // Had to get a little creative with the effects to achieve the same bloom effect without any custom code
    // this custom image loads some effect files from the virtual container to achieve the same bloom effect
    // this approach requires of two extra draw calls due to the way the effect works in official WPE
    // (it renders directly to the screen, whereas here we never do that from a scene)
    const auto bloomOrigin = glm::vec3 { getWidth () / 2, getHeight () / 2, 0.0f };
    const auto bloomSize = glm::vec2 { getWidth (), getHeight () };

    const JSON bloom = {
	{ "image", "models/wpenginelinux.json" },
	{ "name", "bloomimagewpenginelinux" },
	{ "visible", true },
	{ "scale", "1.0 1.0 1.0" },
	{ "angles", "0.0 0.0 0.0" },
	{ "origin",
	  std::to_string (bloomOrigin.x) + " " + std::to_string (bloomOrigin.y) + " "
	      + std::to_string (bloomOrigin.z) },
	{ "size", std::to_string (bloomSize.x) + " " + std::to_string (bloomSize.y) },
	{ "id", -1 },
	{ "effects",
	  JSON::array (
	      { { { "file", "effects/wpenginelinux/bloomeffect.json" },
		  { "id", 15242000 },
		  { "name", "" },
		  { "passes",
		    JSON::array (
			{ { { "constantshadervalues",
			      { { "bloomstrength", 1.0f }, { "bloomtint", "1 1 1" }, { "bloomthreshold", 1.0f } } } },
			  { { "constantshadervalues",
			      { { "bloomstrength", 1.0f }, { "bloomtint", "1 1 1" }, { "bloomthreshold", 1.0f } } } },
			  { { "constantshadervalues",
			      { { "bloomstrength", 1.0f }, { "bloomtint", "1 1 1" }, { "bloomthreshold", 1.0f } } } } }
		    ) } } }
	  ) }
    };

    JSON hdrObject;
    if (hdr) {
	const auto offsets = [] (const float srcW, const float srcH) -> std::string {
	    char local[128];
	    snprintf (
		local, sizeof (local), "%.9g %.9g %.9g %.9g", 1.0f / srcW, 1.0f / srcH, -1.0f / srcW, -1.0f / srcH
	    );
	    return local;
	};
	const auto levelName = [] (const int level) { return "_rt_hdrBloom_" + std::to_string (level); };

	JSON effectPasses = JSON::array ();
	JSON instancePasses = JSON::array ();
	const glm::ivec2 screen = this->largestOutputSize ();
	const auto outputW = static_cast<uint32_t> (screen.x);
	const auto outputH = static_cast<uint32_t> (screen.y);
	const auto canvasW = static_cast<float> (outputW);
	const auto canvasH = static_cast<float> (outputH);

	for (int k = 1; k <= iterations; k++) {
	    const uint32_t w = std::max (1u, outputW >> k);
	    const uint32_t h = std::max (1u, outputH >> k);
	    this->create (levelName (k), TextureFormat_RGBA16161616f, TextureFlags_ClampUVs, 1.0, { w, h }, { w, h });

	    effectPasses.push_back (
		{ { "material", k == 1 ? "materials/wpelinux/hdr_prefilter.json" : "materials/wpelinux/hdr_down.json" },
		  { "target", levelName (k) },
		  { "bind",
		    JSON::array (
			{ { { "name", k == 1 ? std::string ("_rt_FullFrameBuffer") : levelName (k - 1) },
			    { "index", 0 } } }
		    ) } }
	    );
	    JSON constants
		= { { "rendervar0", offsets (canvasW / std::pow (2.0f, k - 1), canvasH / std::pow (2.0f, k - 1)) } };
	    if (k == 1) {
		constants["blend"] = "0 0 0 0";
		constants["bloomstrength"] = 1.0f;
		constants["bloomtint"] = "1 1 1";
	    }
	    instancePasses.push_back ({ { "constantshadervalues", constants } });
	}
	for (int j = iterations - 1; j >= 1; j--) {
	    effectPasses.push_back (
		{ { "material", "materials/wpelinux/hdr_up.json" },
		  { "target", levelName (j) },
		  { "bind", JSON::array ({ { { "name", levelName (j + 1) }, { "index", 0 } } }) } }
	    );
	    instancePasses.push_back (
		{ { "constantshadervalues",
		    { { "scatter", 1.0f },
		      { "rendervar0", offsets (canvasW / std::pow (2.0f, j), canvasH / std::pow (2.0f, j)) } } } }
	    );
	}
	effectPasses.push_back (
	    { { "material", "materials/wpelinux/hdr_combine.json" },
	      { "target", "_rt_FullFrameBuffer" },
	      { "bind",
		JSON::array (
		    { { { "name", "_rt_imageLayerComposite_-1_a" }, { "index", 0 } },
		      { { "name", levelName (1) }, { "index", 1 } } }
		) } }
	);
	{
	    char texel[64];
	    snprintf (texel, sizeof (texel), "%.9g %.9g", 1.0f / canvasW, 1.0f / canvasH);
	    instancePasses.push_back ({ { "constantshadervalues", { { "texelsize", std::string (texel) } } } });
	}

	// One file for each length of the ladder, as loaded effects are kept
	const std::string file = "effects/wpenginelinux/hdrbloomeffect_" + std::to_string (iterations) + ".json";
	auto& files = this->getScene ().project.assetLocator->getVFS ();
	if (!files.exists (file)) {
	    files.add (
		file,
		{ { "name", "camerahdrbloom_wpengine_linux" },
		  { "group", "wpengine_linux_camera" },
		  { "dependencies", JSON::array () },
		  { "passes", effectPasses } }
	    );
	}

	hdrObject = {
	    { "image", "models/wpenginelinux.json" },
	    { "name", "hdrbloomimagewpenginelinux" },
	    { "visible", true },
	    { "scale", "1.0 1.0 1.0" },
	    { "angles", "0.0 0.0 0.0" },
	    { "origin",
	      std::to_string (bloomOrigin.x) + " " + std::to_string (bloomOrigin.y) + " "
		  + std::to_string (bloomOrigin.z) },
	    { "size", std::to_string (bloomSize.x) + " " + std::to_string (bloomSize.y) },
	    { "id", -1 },
	    { "effects",
	      JSON::array ({ { { "file", file }, { "id", 15242001 }, { "name", "" }, { "passes", instancePasses } } }) }
	};
    }

    this->m_sharedCompositeIds.insert (-1);
    this->m_bloomObjectData = ObjectParser::parse (hdr ? hdrObject : bloom, this->getScene ().project);
    this->m_bloomObject = this->createObject (*this->m_bloomObjectData);

    if (this->m_bloomObject != nullptr) {
	this->m_objectsByRenderOrder.push_back (this->m_bloomObject);
    } else {
	sLog.error ("Bloom object failed to set up - rendering scene WITHOUT bloom");
    }
}

CScene::~CScene () {
    // destroy() may look at any layer, so all of them run before the first one goes. A scene that failed to load
    // may have no scripts yet
    if (this->m_scriptEngine != nullptr) {
	this->m_scriptEngine->finish ();
    }
    // bloom object is in the objects list, so no need to explicitly delete it
    this->m_bloomObject = nullptr;

    for (const auto& val : this->m_objects | std::views::values) {
	delete val;
    }

    this->m_objectsByRenderOrder.clear ();
    this->m_objects.clear ();
    this->m_settings.reset ();
}

void CScene::registerSettings () {
    const auto& scene = this->getScene ();
    this->m_settingsData = std::make_unique<Object> (ObjectData { .id = 0, .name = "Scene" });
    auto settings = std::make_unique<PropertyOwner> (*this, *this->m_settingsData);
    const std::pair<const char*, const UserSettingUniquePtr*> values[] = {
	{ "clearcolor", &scene.colors.clear },
	{ "ambientcolor", &scene.colors.ambient },
	{ "skylightcolor", &scene.colors.skylight },
	{ "bloom", &scene.camera.bloom.enabled },
	{ "bloomstrength", &scene.camera.bloom.strength },
	{ "bloomthreshold", &scene.camera.bloom.threshold },
	{ "bloomtint", &scene.camera.bloom.tint },
	{ "hdr", &scene.camera.bloom.hdr },
	{ "bloomhdriterations", &scene.camera.bloom.hdrIterations },
	{ "bloomhdrscatter", &scene.camera.bloom.hdrScatter },
	{ "bloomhdrfeather", &scene.camera.bloom.hdrFeather },
	{ "bloomhdrstrength", &scene.camera.bloom.hdrStrength },
	{ "bloomhdrthreshold", &scene.camera.bloom.hdrThreshold },
	{ "camerafade", &scene.camera.fade },
	{ "cameraparallax", &scene.camera.parallax.enabled },
	{ "cameraparallaxamount", &scene.camera.parallax.amount },
	{ "cameraparallaxdelay", &scene.camera.parallax.delay },
	{ "cameraparallaxmouseinfluence", &scene.camera.parallax.mouseInfluence },
	{ "camerashake", &scene.camera.shake.enabled },
	{ "camerashakeamplitude", &scene.camera.shake.amplitude },
	{ "camerashakeroughness", &scene.camera.shake.roughness },
	{ "camerashakespeed", &scene.camera.shake.speed },
	{ "nearz", &scene.camera.projection.nearz },
	{ "farz", &scene.camera.projection.farz },
	{ "fov", &scene.camera.projection.fov },
	{ "perspectiveoverridefov", &scene.camera.projection.overrideFov },
	{ "zoom", &scene.camera.projection.zoom },
	{ "fogdistance", &scene.fog.distance.enabled },
	{ "fogdistancecolor", &scene.fog.distance.color },
	{ "fogdistancestart", &scene.fog.distance.start },
	{ "fogdistanceend", &scene.fog.distance.end },
	{ "fogdistancestartdensity", &scene.fog.distance.startDensity },
	{ "fogdistanceenddensity", &scene.fog.distance.endDensity },
	{ "fogheight", &scene.fog.height.enabled },
	{ "fogheightcolor", &scene.fog.height.color },
	{ "fogheightstart", &scene.fog.height.start },
	{ "fogheightend", &scene.fog.height.end },
	{ "fogheightstartdensity", &scene.fog.height.startDensity },
	{ "fogheightenddensity", &scene.fog.height.endDensity },
    };
    for (const auto& [name, setting] : values) {
	settings->registerProperty (name, *(*setting)->value);
    }
    this->m_settings = std::move (settings);
}

bool CScene::setActiveCamera (const std::optional<int> id) {
    if (id.has_value () && dynamic_cast<Objects::CCamera*> (this->getLayer (*id)) == nullptr) {
	return false;
    }
    this->m_pickedCamera = id;
    return true;
}

Scripting::ScriptableObject* CScene::getLayer (const int id) const {
    if (id == 0) {
	return this->m_settings.get ();
    }
    const auto found = this->m_objects.find (id);
    return found == this->m_objects.end () || found->second == this->m_bloomObject || this->m_destroyed.contains (id)
	? nullptr
	: dynamic_cast<Scripting::ScriptableObject*> (found->second);
}

std::vector<int> CScene::getLayers () const {
    std::vector<int> result;
    for (const auto* object : this->m_objectsByRenderOrder) {
	if (object != this->m_bloomObject && !this->m_destroyed.contains (object->getId ())) {
	    result.push_back (object->getId ());
	}
    }
    return result;
}

std::optional<int> CScene::createLayer (Data::JSON::JSON entry, const size_t place) {
    if (this->m_lastId == 0) {
	for (const auto& object : this->getScene ().objects) {
	    this->m_lastId = std::max (this->m_lastId, object->id);
	}
    }
    const int id = ++this->m_lastId;
    entry["id"] = id;
    if (!entry.contains ("name")) {
	entry["name"] = "";
    }

    CObject* layer = nullptr;
    const size_t created = this->m_createdObjects.size ();
    try {
	this->m_createdObjects.push_back (ObjectParser::parse (entry, this->getScene ().project));
	layer = this->createObject (*this->m_createdObjects.back ());
    } catch (const std::exception& e) {
	sLog.error ("A script's layer cannot be made: ", e.what ());
    }
    if (layer == nullptr) {
	this->m_createdObjects.resize (created);
	return std::nullopt;
    }
    this->m_objectsByRenderOrder.push_back (layer);
    this->sortLayer (id, static_cast<int> (std::min (place, this->m_objectsByRenderOrder.size ())));
    this->m_scriptEngine->start ();
    return id;
}

bool CScene::destroyLayer (const int id) {
    if (id == 0 || this->getLayer (id) == nullptr) {
	return false;
    }
    this->m_destroyed.insert (id);
    return true;
}

void CScene::removeDestroyed () {
    // A layer's destroy() may take others with it
    while (!this->m_destroyed.empty ()) {
	const int id = *this->m_destroyed.begin ();
	const auto found = this->m_objects.find (id);
	if (found != this->m_objects.end ()) {
	    auto* object = found->second;
	    std::erase (this->m_objectsByRenderOrder, object);
	    if (object == this->m_activeCamera) {
		this->m_activeCamera = nullptr;
	    }
	    std::erase_if (this->m_lights, [id] (const auto* light) { return light->id == id; });
	    std::erase_if (this->m_cameras, [object] (const CObject* camera) { return camera == object; });
	    this->m_objects.erase (found);
	    delete object;
	    this->m_scriptEngine->forgetLayer (id);
	    std::erase_if (this->m_createdObjects, [id] (const auto& data) { return data->id == id; });
	}
	this->m_destroyed.erase (id);
    }
}

bool CScene::sortLayer (const int id, const int place) {
    auto& order = this->m_objectsByRenderOrder;
    const auto from = std::ranges::find (order, id, &CObject::getId);
    if (from == order.end () || this->getLayer (id) == nullptr) {
	return false;
    }
    auto* layer = *from;
    order.erase (from);
    // The bloom goes over every layer
    const auto last = static_cast<int> (order.size ()) - (this->m_bloomObject != nullptr ? 1 : 0);
    order.insert (order.begin () + std::clamp (place, 0, std::max (last, 0)), layer);
    return true;
}

bool CScene::setParent (
    const int id, const std::optional<int> parent, const std::string& attachment, const bool keepPlace
) {
    auto* layer = this->getLayer (id);
    if (layer == nullptr || id == 0) {
	return false;
    }
    // Nothing goes into itself, or into what is in it
    size_t steps = 0;
    for (auto above = parent; above.has_value ();) {
	const auto* object = this->getObject (*above);
	// A scene file may have layers that carry each other already
	if (*above == id || object == nullptr || ++steps > this->m_objects.size ()) {
	    return false;
	}
	above = object->getObject ().parent;
    }
    const auto before = layer->getTransform ();
    layer->getObject ().parent = parent;
    layer->getObject ().attachment = attachment;
    if (!keepPlace) {
	return true;
    }
    const auto* carrier = parent.has_value () ? this->getObject (*parent) : nullptr;
    const auto place = carrier != nullptr ? carrier->getAnchor (attachment)
					  : CObject::ResolvedTransform { {}, glm::vec3 (1.0f), glm::mat3 (1.0f) };
    const auto divide = [] (const glm::vec3& value, const glm::vec3& by) {
	return glm::vec3 (
	    by.x != 0.0f ? value.x / by.x : 0.0f, by.y != 0.0f ? value.y / by.y : 0.0f,
	    by.z != 0.0f ? value.z / by.z : 0.0f
	);
    };
    const auto set = [layer] (const char* name, const glm::vec3& value) {
	if (auto* property = layer->findProperty (name)) {
	    property->update (value, DynamicValue::UpdateSource::Script);
	}
    };
    const glm::mat3 inverse = glm::transpose (place.rotation);
    set ("origin", divide (inverse * (before.origin - place.origin), place.scale));
    set ("scale", divide (before.scale, place.scale));
    glm::vec3 angles;
    glm::extractEulerAngleZYX (glm::mat4 (inverse * before.rotation), angles.z, angles.y, angles.x);
    set ("angles", angles);
    return true;
}

void CScene::sortByOrder () {
    if (!this->getScene ().customSortOrder) {
	return;
    }
    const auto before = [this] (const CObject* a, const CObject* b) {
	const auto order = [this] (const CObject* object) {
	    const auto& setting = object->getObject ().sortOrder;
	    return object == this->m_bloomObject ? std::numeric_limits<float>::infinity ()
		: setting != nullptr             ? setting->value->getFloat ()
						 : 0.0f;
	};
	return order (a) < order (b);
    };
    if (!std::ranges::is_sorted (this->m_objectsByRenderOrder, before)) {
	std::ranges::stable_sort (this->m_objectsByRenderOrder, before);
    }
}

glm::ivec2 CScene::getScreenSize () const {
    return this->m_viewport.x > 0 ? this->m_viewport : this->largestOutputSize ();
}

glm::vec3 CScene::getCursorScenePosition () const {
    const glm::vec2 half (this->m_camera->getWidth () / 2.0f, this->m_camera->getHeight () / 2.0f);
    const glm::vec2 fromMiddle = this->m_mousePositionNormalized * 2.0f - 1.0f;
    if (this->m_camera->isOrthogonal ()) {
	const glm::vec2 middle (this->m_canvasWidth / 2.0f, this->m_canvasHeight / 2.0f);
	const glm::vec3 pan = this->m_camera->getPan ();
	return glm::vec3 (middle + fromMiddle * half + glm::vec2 (pan), 0.0f);
    }
    const glm::vec3& eye = this->m_camera->getEye ();
    const glm::vec3 forward = glm::normalize (this->m_camera->getCenter () - eye);
    const glm::vec3 right = glm::normalize (glm::cross (forward, this->m_camera->getUp ()));
    const float reach = std::tan (glm::radians (this->m_camera->getFov ()) / 2.0f);
    return eye
	+ glm::normalize (
	       forward + right * (fromMiddle.x * reach * half.x / half.y)
	       + glm::cross (right, forward) * (fromMiddle.y * reach)
	);
}

void CScene::simulateParticles () {
    ZoneScopedN ("particles");
    static const bool s_serial = getenv ("LWE_NOPARSIM") != nullptr;
    // the pool pays off once a frame's serial particle work outweighs its wake and join
    constexpr double PARALLEL_COST_FLOOR_US = 1000.0;
    std::vector<std::function<void ()>> tasks;
    std::vector<double> costs;
    std::vector<Objects::CParticle*> systems;

    for (const auto& cur : this->m_objectsByRenderOrder) {
	// One in a hidden group stands still, like a hidden one
	if (auto* system = dynamic_cast<Objects::CParticle*> (cur);
	    system != nullptr && this->groupAncestorsVisible (cur->getObject ())) {
	    systems.push_back (system);
	}
    }

    if (systems.empty ()) {
	return;
    }

    costs.resize (systems.size ());
    for (size_t slot = 0; slot < systems.size (); slot++) {
	tasks.emplace_back ([system = systems[slot], cost = &costs[slot]] {
	    const auto start = std::chrono::steady_clock::now ();
	    system->simulate ();
	    *cost = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now () - start).count ();
	});
    }

    if (s_serial || tasks.size () < 2 || this->m_particleSimCostUs < PARALLEL_COST_FLOOR_US) {
	for (const auto& task : tasks) {
	    task ();
	}
    } else {
	Utils::WorkPool::instance ().run (std::move (tasks));
    }

    double total = 0.0;
    for (const double cost : costs) {
	total += cost;
    }

    this->m_particleSimCostUs = 0.8 * this->m_particleSimCostUs + 0.2 * total;
}

void CScene::tickAnimations () {
    ZoneScopedN ("animations");
    // The events run after every property has its value for this frame, as their scripts may read any of them
    for (const auto& [object, event] : this->m_animations.tick (this->getDeltaTime (), g_Daytime)) {
	this->getScriptEngine ().notifyAnimationEvent (object, event);
    }
}

std::shared_ptr<const CFBO> CScene::getActiveRenderTarget () const {
    return this->m_compositionRenderTarget != nullptr ? this->m_compositionRenderTarget : this->getFBO ();
}

std::shared_ptr<const CFBO> CScene::resolveRenderTarget (const std::shared_ptr<const CFBO>& requested) const {
    if (requested == this->getFBO () && this->m_compositionRenderTarget != nullptr) {
	return this->m_compositionRenderTarget;
    }
    return requested;
}

bool CScene::isRenderingToComposition () const { return this->m_compositionRenderTarget != nullptr; }

bool CScene::hasAuthoredChildren (const int parentId) const {
    const auto isChild = [parentId] (const auto& object) { return object != nullptr && object->parent == parentId; };
    return std::ranges::any_of (this->getScene ().objects, isChild)
	|| std::ranges::any_of (this->m_createdObjects, isChild);
}

Render::CObject* CScene::createObject (const Object& object) {
    Render::CObject* renderObject = nullptr;

    // ensure the item is not loaded already
    if (const auto current = this->m_objects.find (object.id); current != this->m_objects.end ()) {
	return current->second;
    }

    renderObject = this->dispatchObjectType (object);

    if (renderObject != nullptr) {
	this->m_objects.emplace (renderObject->getId (), renderObject);
    }

    return renderObject;
}

CreationWalk::CreationWalk (
    const ObjectList& objects, std::function<bool (int)> created, std::function<void (const Object&)> create
) : m_created (std::move (created)), m_create (std::move (create)) {
    for (const auto& object : objects) {
	this->m_firstById.emplace (object->id, object.get ());
    }
}

size_t CreationWalk::steps () const { return this->m_steps; }

void CreationWalk::enter (const Object& object) {
    this->m_steps++;

    if (this->m_attempted.contains (&object) || this->m_created (object.id)) {
	return;
    }

    if (!this->m_resolving.insert (object.id).second) {
	sLog.error (
	    "Scene graph cycle detected: object ", object.id,
	    " is already being resolved (dependency/parent cycle) - skipping this edge to break the cycle"
	);
	return;
    }

    this->m_stack.push_back ({ &object, 0 });
}

void CreationWalk::visit (const Object& root) {
    this->enter (root);

    while (!this->m_stack.empty ()) {
	auto& frame = this->m_stack.back ();
	const Object& object = *frame.object;

	// check dependencies too!
	if (frame.next < object.dependencies.size ()) {
	    const int cur = object.dependencies[frame.next++];

	    // self-dependency is a possibility...
	    if (cur == object.id) {
		continue;
	    }

	    if (const auto dep = this->m_firstById.find (cur); dep != this->m_firstById.end ()) {
		this->enter (*dep->second);
	    }

	    continue;
	}

	// check if the item has any parent and also create it first
	if (frame.next == object.dependencies.size ()) {
	    frame.next++;

	    if (object.parent.has_value ()) {
		const int parentId = object.parent.value ();
		const auto dep = this->m_firstById.find (parentId);

		if (dep == this->m_firstById.end ()) {
		    sLog.exception ("Cannot find parent ", parentId, " for object ", object.id);
		}

		this->enter (*dep->second);
		continue;
	    }
	}

	this->m_stack.pop_back ();
	this->m_create (object);
	this->m_resolving.erase (object.id);
	this->m_attempted.insert (&object);
    }
}

void CScene::setupShadowStage () {
    this->m_shadowStageBuilt = true;

    if (this->m_camera->isOrthogonal ()) {
	return;
    }

    int featureCount = 0;
    int pointShadowCount = 0;
    for (const auto* light : m_lights) {
	if (!light->castShadow) {
	    continue;
	}
	if (light->lightType == "lspot" && featureCount + 1 <= MAX_SHADOW_FEATURES) {
	    m_spotFeatureByLight[light->id] = featureCount++;
	} else if (light->lightType == "ldirectional" && featureCount + 3 <= MAX_SHADOW_FEATURES) {
	    m_dirFeaturesByLight[light->id] = glm::ivec3 (featureCount, featureCount + 1, featureCount + 2);
	    featureCount += 3;
	} else if (light->lightType == "lpoint" && pointShadowCount < MAX_POINT_SHADOWS) {
	    m_pointSlotByLight[light->id] = pointShadowCount++;
	}
    }

    this->m_shadowStage.featureCount = featureCount;
    this->m_shadowStage.viewCount = featureCount + pointShadowCount * 6;

    if (this->m_shadowStage.viewCount == 0) {
	return;
    }

    // the real atlas replaces the load-time placeholder (same provider name); depth
    // sampling rides our hardware-compare depth-texture attachment
    this->_rt_shadowAtlas = this->create (
	"_rt_shadowAtlas", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { SHADOW_ATLAS_SIZE, SHADOW_ATLAS_SIZE },
	{ SHADOW_ATLAS_SIZE, SHADOW_ATLAS_SIZE }
    );
    this->_rt_shadowAtlas->ensureDepthTextureAttachment ();

    // grow-grid packer, verbatim: 2x3 point blocks first, then 1x1 feature cells
    int grid = static_cast<int> (std::ceil (std::sqrt (static_cast<float> (this->m_shadowStage.viewCount))));
    std::vector<glm::ivec2> pointBlocks (pointShadowCount, glm::ivec2 (-1));
    std::vector<glm::ivec2> featureCells (featureCount, glm::ivec2 (-1));

    while (true) {
	std::vector<bool> occupied (static_cast<size_t> (grid) * grid, false);
	const auto reserveBlock = [&occupied, grid] (const int width, const int height) -> std::optional<glm::ivec2> {
	    for (int y = 0; y <= grid - height; y++) {
		for (int x = 0; x <= grid - width; x++) {
		    bool available = true;
		    for (int row = 0; row < height && available; row++) {
			for (int column = 0; column < width; column++) {
			    available = !occupied[(y + row) * grid + x + column];
			    if (!available) {
				break;
			    }
			}
		    }
		    if (!available) {
			continue;
		    }
		    for (int row = 0; row < height; row++) {
			for (int column = 0; column < width; column++) {
			    occupied[(y + row) * grid + x + column] = true;
			}
		    }
		    return glm::ivec2 (x, y);
		}
	    }
	    return std::nullopt;
	};

	bool packed = true;
	for (int pointIndex = 0; pointIndex < pointShadowCount; pointIndex++) {
	    const auto block = reserveBlock (2, 3);
	    if (!block.has_value ()) {
		packed = false;
		break;
	    }
	    pointBlocks[pointIndex] = *block;
	}
	for (int feature = 0; packed && feature < featureCount; feature++) {
	    const auto cell = reserveBlock (1, 1);
	    if (!cell.has_value ()) {
		packed = false;
		break;
	    }
	    featureCells[feature] = *cell;
	}
	if (packed) {
	    break;
	}
	grid++;
    }

    const int tileSize = SHADOW_ATLAS_SIZE / glm::max (grid, 1);
    for (int pointIndex = 0; pointIndex < pointShadowCount; pointIndex++) {
	const glm::ivec2 block = pointBlocks[pointIndex];
	this->m_shadowStage.pointTransforms[pointIndex] = glm::vec4 (
	    static_cast<float> (block.x * tileSize) / SHADOW_ATLAS_SIZE,
	    static_cast<float> (block.y * tileSize) / SHADOW_ATLAS_SIZE,
	    static_cast<float> (tileSize * 2) / SHADOW_ATLAS_SIZE, static_cast<float> (tileSize * 3) / SHADOW_ATLAS_SIZE
	);
	for (int face = 0; face < 6; face++) {
	    this->m_shadowStage.pointViewports[pointIndex][face]
		= glm::ivec4 ((block.x + face % 2) * tileSize, (block.y + face / 2) * tileSize, tileSize, tileSize);
	}
    }
    for (int feature = 0; feature < featureCount; feature++) {
	const glm::ivec2 cell = featureCells[feature];
	const glm::ivec4 viewport (
	    cell.x * tileSize + SHADOW_ATLAS_GUARD, cell.y * tileSize + SHADOW_ATLAS_GUARD,
	    tileSize - SHADOW_ATLAS_GUARD * 2, tileSize - SHADOW_ATLAS_GUARD * 2
	);
	this->m_shadowStage.viewports[feature] = viewport;
	this->m_shadowStage.transforms[feature] = glm::vec4 (
	    static_cast<float> (viewport.x) / SHADOW_ATLAS_SIZE, static_cast<float> (viewport.y) / SHADOW_ATLAS_SIZE,
	    static_cast<float> (viewport.z) / SHADOW_ATLAS_SIZE, static_cast<float> (viewport.w) / SHADOW_ATLAS_SIZE
	);
    }

    sLog.out (
	"shadow stage: ", featureCount, " features + ", pointShadowCount, " point blocks on a ", grid, "x", grid,
	" atlas grid"
    );
}

void CScene::stageShadowMatrices () {
    if (this->m_shadowStage.viewCount == 0) {
	return;
    }

    this->m_shadowStage.enabled.fill (0.0f);
    this->m_shadowStage.pointEnabled.fill (0.0f);

    const glm::vec3 cameraEye = this->m_camera->getEye ();
    const glm::vec3 cameraCenter = this->m_camera->getCenter ();
    const glm::vec3 cameraUp = this->m_camera->getUp ();
    const float fov = this->m_camera->getFov ();
    const float aspect = static_cast<float> (this->m_camera->getWidth ())
	/ std::max (1.0f, static_cast<float> (this->m_camera->getHeight ()));

    for (const auto& sl : m_lightState) {
	if (!sl.castShadow) {
	    continue;
	}

	if (sl.type == SceneLight::Type::Spot && sl.spotShadowFeature >= 0) {
	    const int feature = sl.spotShadowFeature;
	    this->m_shadowStage.matrices[feature] = Objects::CLight::calculateSpotShadowViewProjection (
		sl.position, sl.direction, sl.outerConeDeg, sl.radius
	    );
	    const float far = std::max (std::abs (sl.radius), 1.01f);
	    this->m_shadowStage.ranges[feature] = { std::clamp (far * 0.001f, 0.01f, far * 0.1f), far, 0.0f, 0.0f };
	    this->m_shadowStage.enabled[feature] = 1.0f;
	} else if (sl.type == SceneLight::Type::Directional && sl.dirShadowFeatures.x >= 0) {
	    // three nested cascades: (0..d0), (d0..d1), (d1..d2)
	    const glm::vec3 travel = -sl.direction; // sl.direction is TO-LIGHT for directionals
	    float nearDistance = 0.01f;
	    for (int cascade = 0; cascade < 3; cascade++) {
		const int feature = sl.dirShadowFeatures[cascade];
		const float farDistance = sl.cascadeDistances[cascade];
		this->m_shadowStage.matrices[feature] = Objects::CLight::calculateDirectionalShadowViewProjection (
		    cameraEye, cameraCenter, cameraUp, fov, aspect, 1.0f, nearDistance, farDistance, travel,
		    this->m_shadowStage.viewports[feature].z
		);
		this->m_shadowStage.enabled[feature] = 1.0f;
		nearDistance = farDistance;
	    }
	} else if (sl.type == SceneLight::Type::Point && sl.pointShadowSlot >= 0) {
	    const int slot = sl.pointShadowSlot;
	    this->m_shadowStage.pointMatrices[slot]
		= Objects::CLight::calculatePointShadowViewProjections (sl.position, sl.radius, sl.sourceSize);
	    const float far = std::max (std::abs (sl.radius), 1.01f);
	    this->m_shadowStage.pointRanges[slot]
		= { std::clamp (std::max (sl.sourceSize, far * 0.001f), 0.01f, far * 0.5f), far, 0.0f, 0.0f };
	    this->m_shadowStage.pointProjections[slot]
		= Objects::CLight::calculatePointShadowProjectionInfo (sl.radius);
	    this->m_shadowStage.pointEnabled[slot] = 1.0f;
	}
    }
}

namespace {
bool isVisible (const Object& object) {
    // these kinds have a setting of their own, which scripts and user settings change
    const auto& visible = object.is<Image> () ? object.as<Image> ()->visible
	: object.is<Text> ()                  ? object.as<Text> ()->visible
	: object.is<Particle> ()              ? object.as<Particle> ()->visible
	: object.is<ModelObject> ()           ? object.as<ModelObject> ()->visible
					      : object.groupVisible;
    return visible->value->getBool ();
}
} // namespace

bool CScene::groupAncestorsVisible (const Object& object) const {
    const Object* child = &object;
    for (int depth = 0; child->parent.has_value () && depth < 32; depth++) {
	const auto* parent = this->getObject (*child->parent);
	if (parent == nullptr) {
	    break;
	}
	child = &parent->getObject ();
	if (!isVisible (*child)) {
	    return false;
	}
    }

    return true;
}

void CScene::renderShadowAtlas () {
    if (this->m_shadowStage.viewCount == 0 || this->_rt_shadowAtlas == nullptr) {
	return;
    }

#if !NDEBUG
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Scene shadow atlas");
#endif

    glBindFramebuffer (GL_FRAMEBUFFER, this->_rt_shadowAtlas->getFramebuffer ());
    glViewport (0, 0, SHADOW_ATLAS_SIZE, SHADOW_ATLAS_SIZE);
    glColorMask (false, false, false, false);
    glDisable (GL_BLEND);
    glEnable (GL_DEPTH_TEST);
    glDepthFunc (GL_LEQUAL);
    glDepthMask (true);
    glClearDepth (1.0);
    glClear (GL_DEPTH_BUFFER_BIT);
    glEnable (GL_POLYGON_OFFSET_FILL);
    glPolygonOffset (2.0f, 4.0f);

    for (int feature = 0; feature < this->m_shadowStage.featureCount; feature++) {
	if (this->m_shadowStage.enabled[feature] < 0.5f) {
	    continue;
	}

	const glm::ivec4& viewport = this->m_shadowStage.viewports[feature];
	glViewport (viewport.x, viewport.y, viewport.z, viewport.w);

	for (auto* object : this->m_objectsByRenderOrder) {
	    if (auto* model = dynamic_cast<Objects::CModel*> (object);
		model != nullptr && this->groupAncestorsVisible (model->getObject ())) {
		model->renderShadow (this->m_shadowStage.matrices[feature]);
	    }
	}
    }

    for (int slot = 0; slot < MAX_POINT_SHADOWS; slot++) {
	if (this->m_shadowStage.pointEnabled[slot] < 0.5f) {
	    continue;
	}

	for (int face = 0; face < 6; face++) {
	    const glm::ivec4& viewport = this->m_shadowStage.pointViewports[slot][face];
	    glViewport (viewport.x, viewport.y, viewport.z, viewport.w);
	    for (auto* object : this->m_objectsByRenderOrder) {
		if (auto* model = dynamic_cast<Objects::CModel*> (object);
		    model != nullptr && this->groupAncestorsVisible (model->getObject ())) {
		    model->renderShadow (this->m_shadowStage.pointMatrices[slot][face]);
		}
	    }
	}
    }

    glDisable (GL_POLYGON_OFFSET_FILL);
    glDisable (GL_CULL_FACE);
    glDisable (GL_DEPTH_TEST);
    glFrontFace (GL_CCW);
    glColorMask (true, true, true, true);
    glDepthMask (true);
    glUseProgram (GL_NONE);

#if !NDEBUG
    glPopDebugGroup ();
#endif
}

glm::vec4
CScene::calculateFogParams (const float start, const float end, const float startDensity, const float endDensity) {
    return glm::vec4 (start, end - start, startDensity, endDensity - startDensity);
}

void CScene::updateFogState () {
    const auto& fog = this->getScene ().fog;
    const bool perspective = this->getScene ().camera.projection.isPerspective;
    this->m_fog.distanceEnabled = perspective && fog.distance.enabled->value->getBool ();
    this->m_fog.heightEnabled = perspective && fog.height.enabled->value->getBool ();
    this->m_fog.distanceParams = calculateFogParams (
	fog.distance.start->value->getFloat (), fog.distance.end->value->getFloat (),
	fog.distance.startDensity->value->getFloat (), fog.distance.endDensity->value->getFloat ()
    );
    this->m_fog.heightParams = calculateFogParams (
	fog.height.start->value->getFloat (), fog.height.end->value->getFloat (),
	fog.height.startDensity->value->getFloat (), fog.height.endDensity->value->getFloat ()
    );
}

bool CScene::loadCookie (const std::string& name) {
    if (m_cookie.name != name) {
	m_cookie.name = name;
	m_cookie.texture = nullptr;
	try {
	    m_cookie.texture = this->getContext ().resolveTexture (this->getScene ().project, name);
	} catch (const std::exception& e) {
	    sLog.error ("Cannot load the picture a light projects, ", name, ": ", e.what ());
	}
    }
    return m_cookie.texture != nullptr;
}

void CScene::updateLights () {
    if (!this->m_shadowStageBuilt) {
	this->setupShadowStage ();
    }

    m_lightState.clear ();
    m_beams.clear ();
    m_cookie.lightId = -1;

    static const int s_killLight = [] () -> int {
	const char* v = getenv ("LWE_KILLLIGHT");
	return v != nullptr ? atoi (v) : -1;
    }();

    for (const auto* light : m_lights) {
	if (light->id == s_killLight) {
	    continue;
	}
	if (!light->groupVisible->value->getBool () || !this->groupAncestorsVisible (*light)) {
	    continue;
	}
	// where the light is among the models, whatever groups it is in
	const auto* object = this->getObject (light->id);
	if (object == nullptr) {
	    continue;
	}
	const glm::mat4 world = object->worldMatrix ();
	const glm::vec3 position = world[3];
	const glm::vec3 travel = glm::normalize (glm::vec3 (world[0]));

	const glm::vec3 rgb = light->color->value->getVec3 () * light->intensity->value->getFloat ();

	SceneLight sl {};
	sl.position = position;
	// directionals: TO-LIGHT = -travel; spots/points: travel = beam axis
	sl.direction = travel;
	sl.color = rgb;
	sl.radius = light->radius->value->getFloat ();
	sl.exponent = light->exponent->value->getFloat ();
	sl.lightId = light->id;
	sl.castShadow = light->castShadow;
	sl.sourceSize = light->sourceSize;
	sl.cascadeDistances = light->cascadeDistances;

	if (light->lightType == "ldirectional") {
	    sl.type = SceneLight::Type::Directional;
	    sl.direction = -travel;
	    if (const auto it = m_dirFeaturesByLight.find (light->id); it != m_dirFeaturesByLight.end ()) {
		sl.dirShadowFeatures = it->second;
	    }
	    m_lightState.push_back (sl);
	} else if (light->lightType == "lspot") {
	    sl.type = SceneLight::Type::Spot;
	    sl.innerConeDeg = light->innercone->value->getFloat ();
	    sl.outerConeDeg = light->outercone->value->getFloat ();
	    if (const auto it = m_spotFeatureByLight.find (light->id); it != m_spotFeatureByLight.end ()) {
		sl.spotShadowFeature = it->second;
	    }
	    m_lightState.push_back (sl);
	} else if (light->lightType == "ltube") {
	    sl.type = SceneLight::Type::Tube;
	    sl.tubeEnd = glm::vec3 (world * glm::vec4 (light->controlPoint, 1.0f));
	    m_lightState.push_back (sl);
	} else if (light->lightType == "lpoint") {
	    sl.type = SceneLight::Type::Point;
	    if (const auto it = m_pointSlotByLight.find (light->id); it != m_pointSlotByLight.end ()) {
		sl.pointShadowSlot = it->second;
	    }
	    m_lightState.push_back (sl);
	}

	if (light->lightType == "lspot" && !light->cookie.empty () && m_cookie.lightId < 0
	    && this->loadCookie (light->cookie)) {
	    m_cookie.lightId = light->id;
	    m_cookie.matrix
		= Objects::CLight::calculateSpotShadowViewProjection (position, travel, sl.outerConeDeg, sl.radius);
	}

	if (light->castVolumetrics && m_lighting != nullptr && light->lightType != "ltube") {
	    const bool sun = light->lightType == "ldirectional";
	    m_beams.push_back ({
		.shape = sun ? SceneLighting::Beam::Shape::Directional
		    : light->lightType == "lspot" ? SceneLighting::Beam::Shape::Spot
						  : SceneLighting::Beam::Shape::Point,
		.position = position,
		.axis = travel,
		.color = rgb * light->volumetricsScattering->value->getFloat (),
		.reach = std::max (0.001f, sun ? light->volumetricsDistance->value->getFloat () : sl.radius),
		.falloff = light->volumetricsExponent->value->getFloat (),
		.thickness = light->density->value->getFloat (),
		.cosInner = std::max (
		    std::cos (glm::radians (sl.innerConeDeg)), std::cos (glm::radians (sl.outerConeDeg)) + 1e-4f
		),
		.cosOuter = std::cos (glm::radians (sl.outerConeDeg)),
		.shadow = !light->castShadow ? -1
		    : sun		     ? sl.dirShadowFeatures.x
		    : light->lightType == "lspot" ? sl.spotShadowFeature
						  : sl.pointShadowSlot,
	    });
	}

	static const bool s_lightDump = getenv ("LWE_LIGHTDUMP") != nullptr;
	static int s_lightDumpCount = 0;
	if (s_lightDump && s_lightDumpCount < 16) {
	    s_lightDumpCount++;
	    sLog.out (
		"LWE-LIGHTDUMP id=", light->id, " type=", light->lightType, " pos=(", position.x, ",", position.y, ",",
		position.z, ") travel=(", travel.x, ",", travel.y, ",", travel.z, ") rgb=(", rgb.r, ",", rgb.g, ",",
		rgb.b, ") radius=", sl.radius, " exp=", sl.exponent
	    );
	}
    }
}

size_t CScene::randomIndex (const size_t count) {
    static std::mt19937 generator { std::random_device {} () };
    return count > 1 ? std::uniform_int_distribution<size_t> (0, count - 1) (generator) : 0;
}

void CScene::updateCameras () {
    const auto visible = [this] (const Objects::CCamera* camera) {
	return camera->isVisible () && this->groupAncestorsVisible (camera->getObject ());
    };
    // the one a script picked, or else the topmost visible one
    const auto choose = [&] () -> Objects::CCamera* {
	if (this->m_pickedCamera.has_value ()) {
	    const auto picked = std::ranges::find (this->m_cameras, *this->m_pickedCamera, &Objects::CCamera::getId);
	    if (picked != this->m_cameras.end () && visible (*picked)) {
		return *picked;
	    }
	}
	for (auto* object : this->m_objectsByRenderOrder | std::views::reverse) {
	    const auto camera = std::ranges::find (this->m_cameras, static_cast<const CObject*> (object));
	    if (camera != this->m_cameras.end () && visible (*camera)) {
		return *camera;
	    }
	}
	return nullptr;
    };
    if (!this->m_cameras.empty () || this->m_activeCamera != nullptr) {
	const double seconds = this->getDeltaTime ();
	const auto* watched = choose ();
	for (auto* camera : this->m_cameras) {
	    if (visible (camera)) {
		camera->advance (seconds, camera == watched);
	    }
	}
	// one that switched itself off after its last path hands over at once
	auto* now = choose ();
	const auto* before = std::exchange (this->m_activeCamera, now);
	if (before != now && before != nullptr) {
	    this->m_scriptEngine->notifyCameraEvent (*before, "cameradeactivated");
	}
	if (before != now && now != nullptr) {
	    this->m_scriptEngine->notifyCameraEvent (*now, "cameraactivated");
	}
    }

    if (this->m_activeCamera != nullptr) {
	this->m_camera->setLayerView (this->m_activeCamera->pose ());
    } else if (this->m_scenePaths != nullptr) {
	this->m_scenePaths->advance (this->getDeltaTime ());
	this->m_camera->setLayerView (this->m_scenePaths->pose (this->m_camera->getScenePose ()));
    } else {
	this->m_camera->setLayerView (std::nullopt);
    }
}

Render::CObject* CScene::dispatchObjectType (const Object& object) {
    Render::CObject* renderObject = nullptr;

    if (object.is<Image> ()) {
	renderObject = new Objects::CImage (*this, *object.as<Image> ());
    } else if (object.is<Path> ()) {
	renderObject = new Objects::CPath (*this, *object.as<Path> ());
    } else if (object.is<Sound> ()) {
	renderObject = new Objects::CSound (*this, *object.as<Sound> ());
    } else if (object.is<Text> ()) {
	renderObject = new Objects::CText (*this, *object.as<Text> ());
    } else if (object.is<ModelObject> ()) {
	renderObject = new Objects::CModel (*this, *object.as<ModelObject> ());
    } else if (object.is<Light> ()) {
	// lights draw nothing (updateLights feeds the PerformLighting_V1 uniforms from
	// their shared DynamicValues) but need a ScriptableObject so scripted light
	// properties (color/intensity/transforms) tick
	this->m_lights.push_back (object.as<Light> ());
	renderObject = new Objects::CLight (*this, *object.as<Light> ());
    } else if (object.is<SpriteObject> ()) {
	renderObject = new Objects::CSprite (*this, *object.as<SpriteObject> ());
    } else if (object.is<CameraObject> ()) {
	auto* camera = new Objects::CCamera (*this, *object.as<CameraObject> ());
	this->m_cameras.push_back (camera);
	renderObject = camera;
    } else if (object.is<Particle> ()) {
	static const bool s_noParticles = getenv ("LWE_NOPARTICLES") != nullptr;
	if (s_noParticles) {
	    return nullptr;
	}
	const auto& particleData = *object.as<Particle> ();

	if (this->getContext ().getApp ().getContext ().settings.general.disableParticles == true) {
	    sLog.debug ("Ignoring particle system (disabled in settings): ", particleData.name);
	    return nullptr;
	}

	if (particleData.material == nullptr || particleData.material->material == nullptr) {
	    sLog.error ("Particle system has no valid material, skipping: ", particleData.name);
	    return nullptr;
	}

	renderObject = new Objects::CParticle (*this, particleData);
    } else {
	auto group = std::make_unique<PropertyOwner> (*this, object);
	group->registerProperty ("origin", *object.origin->value);
	group->registerProperty ("angles", *object.groupAngles->value);
	group->registerProperty ("scale", *object.groupScale->value);
	group->registerProperty ("visible", *object.groupVisible->value);
	renderObject = group.release ();
    }

    try {
	renderObject->setup ();
    } catch (const std::exception& e) {
	sLog.error ("Failed to setup object ", object.id, ": ", e.what ());
	delete renderObject;
	renderObject = nullptr;
    }

    return renderObject;
}

namespace {
constexpr size_t CYCLE_IDS_SHOWN = 16;

struct RenderOrderWalk {
    const std::function<bool (int)>& created;
    std::unordered_map<int, const Object*> firstById;
    std::unordered_set<const Object*> done;
    std::unordered_map<const Object*, size_t> onPath;
    std::vector<const Object*> path;
    std::vector<size_t> nextDependency;
    std::set<std::pair<const Object*, const Object*>> reportedCycles;
    std::unordered_set<int> placed;
    RenderOrder order;
};

void enterRenderOrder (const Object& object, RenderOrderWalk& walk) {
    walk.order.steps++;

    // ignores not created objects like particle systems
    if (!walk.created (object.id) || walk.done.contains (&object)) {
	return;
    }

    walk.onPath.emplace (&object, walk.path.size ());
    walk.path.push_back (&object);
    walk.nextDependency.push_back (0);
}

void reportCycle (
    RenderOrderWalk& walk, const size_t start, const Object& object, const Object& target, const int dep
) {
    if (!walk.reportedCycles.emplace (&object, &target).second) {
	return;
    }

    const size_t length = walk.path.size () - start + 1;
    std::string ids;

    for (size_t i = 0; i < std::min (length, CYCLE_IDS_SHOWN); i++) {
	ids += (i == 0 ? "" : ", ") + std::to_string (start + i < walk.path.size () ? walk.path[start + i]->id : dep);
    }

    if (length > CYCLE_IDS_SHOWN) {
	ids += ", and " + std::to_string (length - CYCLE_IDS_SHOWN) + " more";
    }

    sLog.error (
	"Dependency cycle among scene objects ", ids, ": render order ignores the dependency of ", object.id, " on ",
	dep
    );
}

void addObjectToRenderOrder (const Object& root, RenderOrderWalk& walk) {
    enterRenderOrder (root, walk);

    while (!walk.path.empty ()) {
	const Object& object = *walk.path.back ();
	auto& next = walk.nextDependency.back ();

	// take into account any dependency first
	if (next < object.dependencies.size ()) {
	    const int dep = object.dependencies[next++];

	    // self-dependency is possible
	    if (dep == object.id) {
		continue;
	    }

	    // add the dependency to the list if it's created
	    const auto depIt = walk.firstById.find (dep);

	    if (depIt == walk.firstById.end ()) {
		sLog.error ("Cannot find dependency ", dep, " for object ", object.id);
	    } else if (const auto cycle = walk.onPath.find (depIt->second); cycle != walk.onPath.end ()) {
		reportCycle (walk, cycle->second, object, *depIt->second, dep);
	    } else {
		enterRenderOrder (*depIt->second, walk);
	    }

	    continue;
	}

	walk.onPath.erase (&object);
	walk.path.pop_back ();
	walk.nextDependency.pop_back ();
	walk.done.insert (&object);

	// ensure we're added only once to the render list
	if (walk.placed.insert (object.id).second) {
	    walk.order.ids.push_back (object.id);
	}
    }
}
} // namespace

RenderOrder
WallpaperEngine::Render::Wallpapers::renderOrder (const ObjectList& objects, const std::function<bool (int)>& created) {
    RenderOrderWalk walk { .created = created };

    for (const auto& object : objects) {
	walk.firstById.emplace (object->id, object.get ());
    }

    for (const auto& object : objects) {
	addObjectToRenderOrder (*object, walk);
    }

    return walk.order;
}

ScriptEngine& CScene::getScriptEngine () const { return *this->m_scriptEngine; }
Camera& CScene::getCamera () const { return *this->m_camera; }

void CScene::setPause (const bool newState) {
    for (auto* object : this->m_objectsByRenderOrder) {
	if (object->is<Objects::CImage> ()) {
	    object->as<Objects::CImage> ()->getTexture ()->setPaused (newState);
	}
    }
    for (const auto& texture : this->getContext ().getTextureCache ().userTextures (this->getScene ().project)) {
	texture->setPaused (newState);
    }

    CWallpaper::setPause (newState);
}

void CScene::setResting (const bool resting) {
    for (auto* object : this->m_objectsByRenderOrder) {
	if (object->is<Objects::CImage> ()) {
	    object->as<Objects::CImage> ()->setResting (resting);
	}
    }
    for (const auto& texture : this->getContext ().getTextureCache ().userTextures (this->getScene ().project)) {
	texture->setResting (resting);
    }
}

void CScene::renderFrame (const glm::ivec4& viewport) {
    ZoneScopedN ("scene");
    // ensure the virtual mouse position is up to date
    this->updateMouse (viewport);

    // update the parallax position if required
    if (this->getScene ().camera.parallax.enabled->value->getBool ()
	&& !this->getContext ().getApp ().getContext ().settings.mouse.disableparallax) {
	const float influence = this->getScene ().camera.parallax.mouseInfluence->value->getFloat ();
	const float delay = this->getScene ().camera.parallax.delay->value->getFloat ();
	const float dt = g_Time - g_TimeLast;
	const float lag = delay <= 0.0f ? 1.0f : std::min (1.0f, (1.0f - delay / 3.0f) * 10.0f * dt);

	const glm::vec2 centeredMouse = this->m_mousePosition - glm::vec2 (0.5f, 0.5f);
	if (lag > 0.0f) {
	    this->m_parallaxDisplacement = glm::mix (this->m_parallaxDisplacement, centeredMouse * influence, lag);
	}
    }

    // g_ParallaxPosition rides the same smoothed, influence-scaled displacement;
    // stays at the 0.5,0.5 neutral center whenever camera parallax is disabled
    this->m_parallaxPosition = glm::vec2 (0.5f, 0.5f) + this->m_parallaxDisplacement;

    // run a tick in the javascript logic
    this->getScriptEngine ().tick ();

    this->removeDestroyed ();
    this->tickAnimations ();
    this->removeDestroyed ();
    this->sortByOrder ();
    this->updateCameras ();
    // particles, which aim at it, and everything after see this frame's view
    this->m_camera->update (g_Time);

    // Works the curves out here, as particle systems that use the same one may run side by side
    for (const auto* object : this->m_objectsByRenderOrder) {
	if (const auto* path = dynamic_cast<const Objects::CPath*> (object)) {
	    (void) path->getCurve ();
	}
    }
    this->simulateParticles ();

    this->updateBloom ();

    for (const auto& texture : this->getContext ().getTextureCache ().userTextures (this->getScene ().project)) {
	texture->update ();
    }

    // update main textures for images
    for (const auto& cur : this->m_objectsByRenderOrder) {
	if (!cur->is<Objects::CImage> ()) {
	    continue;
	}

	const Objects::CImage* image = cur->as<Objects::CImage> ();

#if !NDEBUG
	const std::string message = "Updating texture " + image->getImage ().model->filename;

	glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, message.c_str ());
#endif

	image->getTexture ()->update ();

#if !NDEBUG
	glPopDebugGroup ();
#endif
    }

    // bind the vertex array
    glBindVertexArray (this->m_vaoBuffer);
    // use the scene's framebuffer by default
    glBindFramebuffer (GL_FRAMEBUFFER, this->getWallpaperFramebuffer ());
    {
	static int n = 0;
	if (n++ < 3) {
	    GLint internalFormat = 0;
	    glBindTexture (GL_TEXTURE_2D, this->m_sceneFBO->getTextureID (0));
	    glGetTexLevelParameteriv (GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internalFormat);
	    sLog.error (
		"LWE-SCENEFB camW=", this->m_camera->getWidth (), " camH=", this->m_camera->getHeight (),
		" fboReal=", this->m_sceneFBO->getRealWidth (), "x", this->m_sceneFBO->getRealHeight (),
		" fboTex=", this->m_sceneFBO->getTextureWidth (0), "x", this->m_sceneFBO->getTextureHeight (0),
		" internalFmt=0x", std::hex, internalFormat, std::dec
	    );
	}
    }
    // ensure we render over the whole framebuffer
    glViewport (0, 0, this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());

    glDepthMask (true);
    glColorMask (true, true, true, true);

    const glm::vec3 frameClearColor = this->getScene ().colors.clear->value->getVec3 ();
    glClearColor (frameClearColor.r, frameClearColor.g, frameClearColor.b, 1.0f);

    static const bool s_clearProbe = getenv ("LWE_CLEARPROBE") != nullptr;
    if (s_clearProbe && this->m_clearProbeCount < 3) {
	this->m_clearProbeCount++;
	GLfloat cc[4] = {};
	GLboolean mask[4] = {};
	glGetFloatv (GL_COLOR_CLEAR_VALUE, cc);
	glGetBooleanv (GL_COLOR_WRITEMASK, mask);
	sLog.out (
	    "LWE-CLEARPROBE frame scene=", static_cast<const void*> (this), " clearColor=", cc[0], ",", cc[1], ",",
	    cc[2], ",", cc[3], " mask=", static_cast<int> (mask[0]), static_cast<int> (mask[1]),
	    static_cast<int> (mask[2]), static_cast<int> (mask[3])
	);
    }

    glClear (GL_COLOR_BUFFER_BIT | (this->m_sceneFBO->getDepthbuffer () != GL_NONE ? GL_DEPTH_BUFFER_BIT : 0));

    this->updateLights ();

    this->updateFogState ();

    if (this->m_shadowStage.viewCount > 0) {
	this->stageShadowMatrices ();
	this->renderShadowAtlas ();
	glBindFramebuffer (GL_FRAMEBUFFER, this->getWallpaperFramebuffer ());
	glViewport (0, 0, this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());
	glEnable (GL_BLEND);
    }

    if (this->m_lighting != nullptr) {
	this->m_lighting->prepare (this->m_beams);
    }

    static const bool s_ledger = getenv ("LWE_LEDGER") != nullptr;
    static int s_ledgerFrame = 0;
    const bool ledgerActive = s_ledger && ++s_ledgerFrame <= 2;
    const auto ledgerDirty = [this, ledgerActive] () -> long {
	if (!ledgerActive) {
	    return 0;
	}
	const int fw = static_cast<int> (this->m_sceneFBO->getRealWidth ());
	const int fh = static_cast<int> (this->m_sceneFBO->getRealHeight ());
	std::vector<unsigned char> px (static_cast<size_t> (fw) * fh * 4);
	GLint prevRead = 0;
	glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &prevRead);
	glBindFramebuffer (GL_READ_FRAMEBUFFER, this->getWallpaperFramebuffer ());
	glReadPixels (0, 0, fw, fh, GL_RGBA, GL_UNSIGNED_BYTE, px.data ());
	glBindFramebuffer (GL_READ_FRAMEBUFFER, prevRead);
	long sum = 0;
	for (size_t i = 0; i < px.size (); i += 16) {
	    sum += px[i] + px[i + 1] + px[i + 2];
	}
	return sum;
    };
    long ledgerPrev = ledgerDirty ();

    const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
    const auto enabledByDebug = [&debug] (const CObject* object) {
	if (debug.objectFilter.has_value () && object->getId () != debug.objectFilter.value ()) {
	    return false;
	}
	return std::ranges::find (debug.skipObjects, object->getId ()) == debug.skipObjects.end ();
    };
    const auto compositionAncestor = [this] (const CObject* object) -> Objects::CImage* {
	const Object* current = &object->getObject ();
	for (int depth = 0; current->parent.has_value () && depth < 32; depth++) {
	    const auto parentIt = this->m_objects.find (*current->parent);
	    if (parentIt == this->m_objects.end ()) {
		break;
	    }
	    if (auto* image = dynamic_cast<Objects::CImage*> (parentIt->second);
		image != nullptr && image->isCompositionLayer () && image->getCompositionFBO () != nullptr) {
		return image;
	    }
	    current = &parentIt->second->getObject ();
	}
	return nullptr;
    };
    std::set<int> compositionSubmitted;
    const auto renderCompositionImpl = [&] (Objects::CImage* composition, const auto& self) -> void {
	if (composition == nullptr || !compositionSubmitted.insert (composition->getId ()).second) {
	    return;
	}

	const auto target = composition->getCompositionFBO ();
	if (target == nullptr) {
	    if (enabledByDebug (composition)) {
		composition->render ();
	    }
	    return;
	}

	const auto previousTarget = this->m_compositionRenderTarget;
	const auto source = this->getActiveRenderTarget ();
	GLfloat previousClearColor[4];
	glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
	glBindFramebuffer (GL_FRAMEBUFFER, target->getFramebuffer ());
	glViewport (
	    0, 0, static_cast<GLsizei> (target->getRealWidth ()), static_cast<GLsizei> (target->getRealHeight ())
	);
	glColorMask (true, true, true, true);
	glDepthMask (true);
	glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
	glClear (GL_COLOR_BUFFER_BIT | (target->getDepthbuffer () != GL_NONE ? GL_DEPTH_BUFFER_BIT : 0));
	glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);

	if (composition->copiesCompositionBackground () && source != nullptr && source != target) {
	    glBindFramebuffer (GL_READ_FRAMEBUFFER, source->getFramebuffer ());
	    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, target->getFramebuffer ());
	    glBlitFramebuffer (
		0, 0, static_cast<GLint> (source->getRealWidth ()), static_cast<GLint> (source->getRealHeight ()), 0, 0,
		static_cast<GLint> (target->getRealWidth ()), static_cast<GLint> (target->getRealHeight ()),
		GL_COLOR_BUFFER_BIT, GL_LINEAR
	    );
	}

	this->m_compositionRenderTarget = target;
	for (CObject* child : this->m_objectsByRenderOrder) {
	    if (compositionSubmitted.contains (child->getId ()) || !this->groupAncestorsVisible (child->getObject ())
		|| compositionAncestor (child) != composition) {
		continue;
	    }
	    if (auto* nested = dynamic_cast<Objects::CImage*> (child);
		nested != nullptr && nested->isCompositionLayer ()) {
		self (nested, self);
	    } else {
		compositionSubmitted.insert (child->getId ());
		if (enabledByDebug (child)) {
		    child->render ();
		}
	    }
	}
	this->m_compositionRenderTarget = previousTarget;

	if (enabledByDebug (composition)) {
	    composition->render ();
	}
    };
    const auto renderComposition
	= [&] (Objects::CImage* composition) { renderCompositionImpl (composition, renderCompositionImpl); };

    bool beamsDrawn = false;
    const auto beams = [this, &beamsDrawn] {
	if (!beamsDrawn && this->m_lighting != nullptr) {
	    this->m_lighting->addBeams (this->m_beams);
	}
	beamsDrawn = true;
    };
    for (const auto& cur : this->m_objectsByRenderOrder) {
	if (cur == m_bloomObject) {
	    beams ();
	}
	if (cur == m_bloomObject && !this->getScene ().camera.bloom.enabled->value->getBool ()) {
	    continue;
	}
	if (compositionSubmitted.contains (cur->getId ())) {
	    continue;
	}
	// A sound draws nothing; this applies its volume, which a hidden group does not change
	if (dynamic_cast<Objects::CSound*> (cur) != nullptr) {
	    cur->render ();
	    continue;
	}
	if (!this->groupAncestorsVisible (cur->getObject ())) {
	    continue;
	}
	if (auto* ancestor = compositionAncestor (cur); ancestor != nullptr) {
	    renderComposition (ancestor);
	    continue;
	}
	if (auto* image = dynamic_cast<Objects::CImage*> (cur);
	    image != nullptr && image->isCompositionLayer () && image->getCompositionFBO () != nullptr) {
	    renderComposition (image);
	    continue;
	}
	if (debug.objectFilter.has_value () && cur->getId () != debug.objectFilter.value ()) {
	    if (ledgerActive) {
		sLog.out ("LWE-LEDGER f", s_ledgerFrame, " id=", cur->getId (), " SKIP(filter)");
	    }
	    continue;
	}
	if (std::ranges::find (debug.skipObjects, cur->getId ()) != debug.skipObjects.end ()) {
	    if (ledgerActive) {
		sLog.out ("LWE-LEDGER f", s_ledgerFrame, " id=", cur->getId (), " SKIP(skiplist)");
	    }
	    continue;
	}

	cur->render ();

	if (ledgerActive) {
	    const long now = ledgerDirty ();
	    sLog.out ("LWE-LEDGER f", s_ledgerFrame, " id=", cur->getId (), " DRAW dirty=", now - ledgerPrev);
	    ledgerPrev = now;
	}

	static const char* s_objProbe = getenv ("LWE_OBJPROBE");
	static int s_objProbeRuns = 0;
	if (s_objProbe != nullptr) {
	    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, skip = 0;
	    const int nf = sscanf (s_objProbe, "%d %d %d %d %d", &x0, &y0, &x1, &y1, &skip);
	    if (nf >= 4 && x1 > x0 && y1 > y0 && s_objProbeRuns++ >= skip && s_objProbeRuns < skip + 200) {
		const int rw = x1 - x0, rh = y1 - y0;
		// LWE_OBJPROBE_FLOAT=1: raw float readback (FP16 targets hold pre-clamp
		// >1 values that a UNSIGNED_BYTE read would clamp away)
		static const bool s_floatRead = getenv ("LWE_OBJPROBE_FLOAT") != nullptr;
		std::vector<float> fpx;
		std::vector<unsigned char> px (static_cast<size_t> (rw) * rh * 4);
		GLint prevRead = 0;
		glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &prevRead);
		glBindFramebuffer (GL_READ_FRAMEBUFFER, this->getWallpaperFramebuffer ());
		if (s_floatRead) {
		    fpx.resize (static_cast<size_t> (rw) * rh * 4);
		    glReadPixels (x0, y0, rw, rh, GL_RGBA, GL_FLOAT, fpx.data ());
		    float maxV = 0.0f;
		    size_t over1 = 0;
		    for (size_t i = 0; i < fpx.size (); i += 4) {
			const float m = std::max (fpx[i], std::max (fpx[i + 1], fpx[i + 2]));
			maxV = std::max (maxV, m);
			over1 += m > 1.001f ? 1 : 0;
		    }
		    sLog.out ("LWE-OBJPROBE-FLOAT max=", maxV, " over1px=", over1, "/", fpx.size () / 4);
		    for (size_t i = 0; i < px.size (); i++) {
			px[i] = static_cast<unsigned char> (std::min (255.0f, fpx[i] * 100.0f));
		    }
		}
		if (!s_floatRead) {
		    glReadPixels (x0, y0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, px.data ());
		}
		glBindFramebuffer (GL_READ_FRAMEBUFFER, prevRead);
		double sum[4] = {};
		for (size_t i = 0; i < px.size (); i += 4) {
		    for (int c = 0; c < 4; c++) {
			sum[c] += px[i + c];
		    }
		}
		const double n = static_cast<double> (rw) * rh;
		sLog.out (
		    "LWE-OBJPROBE obj=", cur->getId (), " rect mean=", sum[0] / n, ",", sum[1] / n, ",", sum[2] / n,
		    ",", sum[3] / n
		);
	    }
	}
    }
    beams ();

    static const char* s_fbDump = getenv ("LWE_FBDUMP");
    if (s_fbDump != nullptr) {
	static int s_dumpFrame = 0;
	static const char* s_dumpFrameEnv = getenv ("LWE_FBDUMP_FRAME");
	static const int s_refreshFrame = s_dumpFrameEnv != nullptr ? std::max (4, atoi (s_dumpFrameEnv)) : 150;
	++s_dumpFrame;
	if (s_dumpFrame == 3 || s_dumpFrame == s_refreshFrame) {
	    const int fw = static_cast<int> (this->m_sceneFBO->getRealWidth ());
	    const int fh = static_cast<int> (this->m_sceneFBO->getRealHeight ());
	    std::vector<unsigned char> px (static_cast<size_t> (fw) * fh * 4);
	    GLint prevRead = 0;
	    glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &prevRead);
	    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->getWallpaperFramebuffer ());
	    glReadPixels (0, 0, fw, fh, GL_RGBA, GL_UNSIGNED_BYTE, px.data ());
	    glBindFramebuffer (GL_READ_FRAMEBUFFER, prevRead);
	    const std::string path = std::string (s_fbDump) + ".ppm";
	    FILE* f = fopen (path.c_str (), "wb");
	    if (f != nullptr) {
		fprintf (f, "P6\n%d %d\n255\n", fw, fh);
		// FBO row 0 = top of presented content (scene space is y-down)
		for (int y = 0; y < fh; y++) {
		    for (int x = 0; x < fw; x++) {
			fwrite (&px[(static_cast<size_t> (y) * fw + x) * 4], 1, 3, f);
		    }
		}
		fclose (f);
		sLog.out ("LWE-FBDUMP wrote ", path, " (", fw, "x", fh, ")");
	    } else {
		sLog.error ("LWE-FBDUMP cannot open ", path);
	    }
	}
    }

    static const bool s_fbProfile = getenv ("LWE_FBPROFILE") != nullptr;
    if (s_fbProfile) {
	static int s_frame = 0;
	if (++s_frame == 150) {
	    const int fw = static_cast<int> (this->m_sceneFBO->getRealWidth ());
	    const int fh = static_cast<int> (this->m_sceneFBO->getRealHeight ());
	    std::vector<unsigned char> px (static_cast<size_t> (fw) * fh * 4);
	    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->getWallpaperFramebuffer ());
	    glReadPixels (0, 0, fw, fh, GL_RGBA, GL_UNSIGNED_BYTE, px.data ());
	    double cols[32] = {}, rows[32] = {};
	    for (int y = 0; y < fh; y += 4) {
		for (int x = 0; x < fw; x += 4) {
		    const size_t o = (static_cast<size_t> (y) * fw + x) * 4;
		    const double lum = 0.299 * px[o] + 0.587 * px[o + 1] + 0.114 * px[o + 2];
		    cols[x * 32 / fw] += lum;
		    rows[y * 32 / fh] += lum;
		}
	    }
	    std::ostringstream c, r;
	    for (int i = 0; i < 32; i++) {
		c << static_cast<int> (cols[i] / (fh / 4.0 * (fw / 32.0 / 4.0))) << (i < 31 ? "," : "");
		r << static_cast<int> (rows[i] / (fw / 4.0 * (fh / 32.0 / 4.0))) << (i < 31 ? "," : "");
	    }
	    sLog.out ("LWE-FBPROFILE cols=", c.str ());
	    sLog.out ("LWE-FBPROFILE rows=", r.str ());
	}
    }
}

void CScene::updateMouse (const glm::ivec4& viewport) {
    // LWE_MOUSE_CLICK scripts the left button for off-screen tests, which have no pointer
    static const glm::ivec2 s_clickFrames = parseClickFrames (getenv ("LWE_MOUSE_CLICK"));
    const int frame = ++this->m_mouseFrame;
    const bool down = s_clickFrames.x > 0
	? frame >= s_clickFrames.x && frame <= s_clickFrames.y
	: this->getContext ().getInputContext ().getMouseInput ().leftClick () == Input::MouseClickStatus::Clicked;
    this->m_pointerState = Objects::Effects::EngineUniforms::pointerState (down, this->m_pointerDown);
    this->m_pointerDown = down;

    // LWE_MOUSE_POS pins the pointer for off-screen tests, as a driver would report it: y down
    static const std::optional<glm::dvec2> s_mousePin = parseMousePin (getenv ("LWE_MOUSE_POS"));
    const glm::dvec2 n = s_mousePin.value_or (this->getContext ().getInputContext ().getMouseInput ().normalized ());

    this->m_viewport = glm::ivec2 (viewport.z, viewport.w);
    this->m_cursorScreen = glm::vec2 (n) * glm::vec2 (this->m_viewport);

    // rollover the position to the last
    this->m_mousePositionLast = this->m_mousePosition;

    const double mouseX = n.x;
    // Normalize Y coordinate (OpenGL convention: 0=bottom, 1=top)
    // Particle code expects this convention: 0=bottom results in negative Y (down), 1=top results in positive Y (up)
    const double normalizedMouseY = 1.0 - n.y;

    // Account for UV cropping when using fill/fit scaling modes
    // The scene may be rendered larger than viewport and cropped via UVs
    const auto uvs = this->getState ().getTextureUVs ();

    // Map mouse position from viewport space to scene UV space
    // UVs define what portion of the scene texture is visible
    this->m_mousePositionNormalized.x = uvs.ustart + mouseX * (uvs.uend - uvs.ustart);
    this->m_mousePositionNormalized.y = uvs.vstart + normalizedMouseY * (uvs.vend - uvs.vstart);

    // Invert previous normalization of Y to match what the shader expects
    double mouseY = 1.0 - normalizedMouseY;

    this->m_mousePosition.x = this->m_mousePositionNormalized.x;
    this->m_mousePosition.y = uvs.vstart + mouseY * (uvs.vend - uvs.vstart);
}

const Scene& CScene::getScene () const { return *this->getWallpaperData ().as<Scene> (); }

glm::ivec2 WallpaperEngine::Render::Wallpapers::parseOutputSize (const char* text) {
    if (text == nullptr) {
	return { 0, 0 };
    }
    int w = 0, h = 0;
    char tail = 0;
    if (sscanf (text, "%dx%d%c", &w, &h, &tail) != 2 || w < 1 || h < 1) {
	return { 0, 0 };
    }
    return { w, h };
}

std::optional<glm::dvec2> WallpaperEngine::Render::Wallpapers::parseMousePin (const char* text) {
    if (text == nullptr) {
	return std::nullopt;
    }
    double x = 0.0, y = 0.0;
    int end = 0;
    if (sscanf (text, "%lf,%lf%n", &x, &y, &end) != 2 || static_cast<size_t> (end) != strlen (text)) {
	return std::nullopt;
    }
    return glm::clamp (glm::dvec2 (x, y), 0.0, 1.0);
}

glm::ivec2 WallpaperEngine::Render::Wallpapers::parseClickFrames (const char* text) {
    if (text == nullptr) {
	return { 0, 0 };
    }
    int first = 0, last = 0, end = 0;
    const size_t length = strlen (text);
    if (sscanf (text, "%d%n", &first, &end) == 1 && static_cast<size_t> (end) == length) {
	last = first;
    } else if (sscanf (text, "%d-%d%n", &first, &last, &end) != 2 || static_cast<size_t> (end) != length) {
	return { 0, 0 };
    }
    if (first < 1 || last < first) {
	return { 0, 0 };
    }
    return { first, last };
}

glm::ivec2 CScene::largestOutputSize () const {
    static const glm::ivec2 override_ = parseOutputSize (getenv ("LWE_CLAMPOUTPUT"));
    if (override_.x > 0) {
	return override_;
    }
    const glm::ivec2 screen = this->getContext ().getOutput ().largestScreenSize ();
    int outW = screen.x, outH = screen.y;

    if (outW <= 0 || outH <= 0) {
	outW = this->getContext ().getOutput ().getFullWidth ();
	outH = this->getContext ().getOutput ().getFullHeight ();
    }

    return { outW, outH };
}

glm::vec2 CScene::clampToCap (glm::vec2 size) const { return this->clampToFactor (size, this->m_ssfactor); }

glm::vec2 CScene::clampToEffectCap (glm::vec2 size) const {
    return this->clampToFactor (size, this->m_clampComposites);
}

glm::vec2 CScene::clampToFactor (glm::vec2 size, float factor) const {
    if (factor <= 0.0f || size.x <= 0.0f || size.y <= 0.0f) {
	return size; // disabled (escape hatch) or degenerate -> legacy behavior
    }
    const glm::ivec2 out = this->largestOutputSize ();
    const float capW = static_cast<float> (out.x) * factor;
    const float capH = static_cast<float> (out.y) * factor;
    if (capW <= 0.0f || capH <= 0.0f) {
	return size;
    }
    const float rw = capW / size.x;
    const float rh = capH / size.y;
    // Mode-aware scale: fit/stretch shrink to fit INSIDE the cap (s_min); fill/default must COVER the
    // cap so the visible (cropped) region still samples >=1:1 (s_max). Matches the present-pass UV mode.
    const WallpaperState::TextureUVsScaling mode = this->getState ().getTextureUVsScaling ();
    const bool cover
	= (mode == WallpaperState::TextureUVsScaling::ZoomFillUVs
	   || mode == WallpaperState::TextureUVsScaling::DefaultUVs);
    const float s = cover ? std::min (1.0f, std::max (rw, rh)) : std::min ({ 1.0f, rw, rh });
    return s < 1.0f ? size * s : size;
}

void CScene::collectSharedComposites (const Scene& scene) {
    static const std::string prefix = "_rt_imageLayerComposite_";
    const auto scan = [this] (int ownerId, const std::string& name) {
	if (name.rfind (prefix, 0) != 0) {
	    return;
	}
	std::string rest = name.substr (prefix.size ()); // "<id>_a" / "<id>_b"
	const auto us = rest.find_last_of ('_');
	if (us != std::string::npos) {
	    rest = rest.substr (0, us);
	}
	try {
	    const int refId = std::stoi (rest);
	    if (refId != ownerId) {
		this->m_sharedCompositeIds.insert (refId);
	    }
	} catch (...) { }
    };

    for (const auto& obj : scene.objects) {
	const Image* img = effectImage (*obj);
	if (img == nullptr) {
	    continue;
	}
	const int oid = img->id;
	for (const auto& ie : img->effects) {
	    if (ie->effect != nullptr) {
		for (const auto& p : ie->effect->passes) {
		    if (p->target.has_value ()) {
			scan (oid, p->target.value ());
		    }
		    if (p->source.has_value ()) {
			scan (oid, p->source.value ());
		    }
		    for (const auto& name : p->binds | std::views::values) {
			scan (oid, name);
		    }
		}
	    }
	    for (const auto& po : ie->passOverrides) {
		for (const auto& name : po->textures | std::views::values) {
		    scan (oid, name);
		}
		for (const auto& name : po->usertextures | std::views::values) {
		    scan (oid, name);
		}
	    }
	}
    }
}

std::pair<std::shared_ptr<CFBO>, std::shared_ptr<CFBO>>
CScene::leaseCompositePair (int id, glm::vec2 size, uint32_t flags, TextureFormat format) {
    // Escape hatch (default ON): LWE_FBOPOOL=0 dedicates every layer = exact legacy allocation.
    static const bool poolDisabled = [] () {
	const char* e = getenv ("LWE_FBOPOOL");
	return e != nullptr && std::string (e) == "0";
    }();
    if (poolDisabled) {
	return { nullptr, nullptr };
    }
    // SHARED layer composites are read by name from other objects -> must stay dedicated.
    if (this->m_sharedCompositeIds.contains (id)) {
	this->m_poolDedicatedCount++;
	return { nullptr, nullptr };
    }
    const auto w = static_cast<uint32_t> (size.x);
    const auto h = static_cast<uint32_t> (size.y);
    if (w == 0 || h == 0) {
	this->m_poolDedicatedCount++;
	return { nullptr, nullptr };
    }
    flags &= TextureFlags_ClampUVs | TextureFlags_ClampUVsBorder | TextureFlags_NoInterpolation;
    std::ostringstream key;
    key << w << "x" << h << "_" << flags << "_" << static_cast<int> (format);
    if (const auto it = this->m_compositePool.find (key.str ()); it != this->m_compositePool.end ()) {
	this->m_poolLeaseCount[key.str ()]++;
	return it->second;
    }
    std::ostringstream na, nb;
    na << "_rt_pool_composite_" << key.str () << "_a";
    nb << "_rt_pool_composite_" << key.str () << "_b";
    auto a = this->create (na.str (), format, flags, 1, { size.x, size.y }, { size.x, size.y });
    auto b = this->create (nb.str (), format, flags, 1, { size.x, size.y }, { size.x, size.y });
    auto pair = std::make_pair (a, b);
    this->m_compositePool.emplace (key.str (), pair);
    this->m_poolLeaseCount[key.str ()]++;
    return pair;
}

std::shared_ptr<CFBO> CScene::getRefractFBO () {
    if (this->m_refractFBO == nullptr) {
	const glm::vec2 size { this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight () };
	this->m_refractFBO
	    = this->create ("_rt_refractCopy", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, size, size);
    }
    return this->m_refractFBO;
}

void CScene::releaseComposites (const std::shared_ptr<const CFBO>& first, const std::shared_ptr<const CFBO>& second) {
    const auto pair = std::ranges::find_if (this->m_compositePool, [&first] (const auto& entry) {
	return entry.second.first == first;
    });
    if (pair != this->m_compositePool.end ()) {
	if (--this->m_poolLeaseCount[pair->first] > 0) {
	    return;
	}
	this->m_poolLeaseCount.erase (pair->first);
	this->m_compositePool.erase (pair);
    }
    this->remove (first);
    this->remove (second);
}

void CScene::reportPoolHighWater () const {
    static const bool on = [] () {
	const char* e = getenv ("LWE_POOL_HWM");
	return e != nullptr && std::string (e) == "1";
    }();
    if (!on) {
	return;
    }
    int totalLeases = 0;
    int maxReuse = 0;
    for (const auto& [key, count] : this->m_poolLeaseCount) {
	totalLeases += count;
	maxReuse = std::max (maxReuse, count);
    }
    sLog.out (
	"LWE-POOLHWM pooledPairs=", this->m_compositePool.size (), " pooledLeases=", totalLeases,
	" maxReusePerPair=", maxReuse, " dedicated=", this->m_poolDedicatedCount
    );
    for (const auto& [key, count] : this->m_poolLeaseCount) {
	sLog.out ("LWE-POOLHWM   class ", key, " leases=", count);
    }
}

void CScene::setAudioVolume (const int volume) {
    CWallpaper::setAudioVolume (volume);

    // a paused scene draws no frame that would pick it up
    for (auto* object : this->m_objectsByRenderOrder) {
	if (dynamic_cast<Objects::CSound*> (object) != nullptr) {
	    object->render ();
	}
    }
}

int CScene::getWidth () const { return this->m_canvasWidth; }

int CScene::getHeight () const { return this->m_canvasHeight; }

float CScene::getTime () const { return g_Time; }

float CScene::getDeltaTime () const { return g_Time - g_TimeLast; }

Objects::PuppetModel::Weather CScene::getWeather () const {
    const auto& physics = this->getScene ().physics;
    Objects::PuppetModel::Weather weather;
    weather.gravity
	= glm::vec2 (physics.gravityDirection->value->getVec3 ()) * physics.gravityStrength->value->getFloat ();
    return weather;
}

float CScene::getFps () const {
    const float dt = g_Time - g_TimeLast;
    // Guard against the first frame (where g_TimeLast is 0 so dt == g_Time)
    // and division by zero on the very first call.
    if (dt <= 1e-6f) {
	return 60.0f;
    }
    return 1.0f / dt;
}

const glm::vec2* CScene::getMousePosition () const { return &this->m_mousePosition; }

const glm::vec2* CScene::getMousePositionLast () const { return &this->m_mousePositionLast; }

const glm::vec2* CScene::getMousePositionNormalized () const { return &this->m_mousePositionNormalized; }

const glm::vec4* CScene::getPointerState () const { return &this->m_pointerState; }

const glm::vec2* CScene::getParallaxDisplacement () const { return &this->m_parallaxDisplacement; }

glm::vec2 CScene::parallaxOffset (const Object& object) const {
    const auto& camera = this->getScene ().camera;
    if (!camera.parallax.enabled->value->getBool ()
	|| this->getContext ().getApp ().getContext ().settings.mouse.disableparallax) {
	return glm::vec2 (0.0f);
    }

    const Object* root = &object;
    for (int depth = 0; root->parent.has_value () && depth < 32; depth++) {
	const CObject* parent = this->getObject (root->parent.value ());
	if (parent == nullptr) {
	    break;
	}
	root = &parent->getObject ();
    }

    glm::vec2 depth (1.0f);
    if (root->is<Image> ()) {
	depth = root->as<Image> ()->parallaxDepth->value->getVec2 ();
    } else if (root->is<Particle> ()) {
	depth = root->as<Particle> ()->parallaxDepth->value->getVec2 ();
    }

    const float amount = camera.parallax.amount->value->getFloat ();
    const float width = static_cast<float> (this->getWidth ());
    const float height = static_cast<float> (this->getHeight ());
    glm::vec2 offset { -depth.x * amount * this->m_parallaxDisplacement.x * width,
		       depth.y * amount * this->m_parallaxDisplacement.y * height };

    if (!camera.projection.isPerspective) {
	const glm::vec3 origin = root->origin->value->getVec3 ();
	const glm::vec3 eye = camera.configuration.eye->value->getVec3 ();
	offset.x += (origin.x - width / 2.0f - eye.x) * amount * depth.x;
	offset.y += (origin.y - height / 2.0f - eye.y) * amount * depth.y;
    }

    return offset;
}

const glm::vec2* CScene::getParallaxPosition () const { return &this->m_parallaxPosition; }

const std::vector<CObject*>& CScene::getObjectsByRenderOrder () const { return this->m_objectsByRenderOrder; }

const CObject* CScene::getObject (int id) const {
    const auto object = this->m_objects.find (id);
    return object == this->m_objects.end () ? nullptr : object->second;
}
