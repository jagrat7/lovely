#pragma once

#include <array>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "AnimationTimeline.h"
#include "DynamicValue.h"
#include "Effect.h"
#include "Material.h"
#include "Model.h"
#include "ParticleFields.h"
#include "Types.h"
#include "UserSetting.h"
#include "WallpaperEngine/Data/Utils/TypeCaster.h"
#include "WallpaperEngine/Render/MotionPlayer.h"
#include <memory>

namespace WallpaperEngine::Render::Objects {
class PuppetModel;
}
namespace WallpaperEngine::Data::Model {
using namespace WallpaperEngine::Data::Utils;

/** Keeps an object on the curve of a path layer (scene.json's pathsource, pathfollow, pathprogress, pathalign) */
struct PathFollow {
    /** The path layer's id */
    int source;
    UserSettingUniquePtr enabled;
    UserSettingUniquePtr progress;
    /** Turns the object to face along the path */
    UserSettingUniquePtr align;
};

/** What becomes of a layer that bends along a path, as scene.json numbers it */
enum class PathDeformMode { FixedLength = 0, Stretch = 1, Reveal = 2, Characters = 3, Words = 4 };

/** Bends a picture or a text along the curve of a path layer (scene.json's pathdeform*) */
struct PathDeform {
    int source;
    UserSettingUniquePtr enabled;
    UserSettingUniquePtr mode;
    UserSettingUniquePtr progress;
    /** On an open path, stays on it from 0% and up to 100% instead of sliding in and out */
    UserSettingUniquePtr stayAtStart;
    UserSettingUniquePtr stayAtEnd;
    /** Across the path and along it, in pixels; 0 = the layer's own height and width */
    UserSettingUniquePtr width;
    UserSettingUniquePtr length;
    /** Softens the end of a layer that is being revealed, in pixels */
    UserSettingUniquePtr feather;
    /** Turns characters and words to face along the path */
    UserSettingUniquePtr align;

    [[nodiscard]] PathDeformMode getMode () const { return static_cast<PathDeformMode> (mode->value->getInt ()); }
};

struct ObjectData {
    int id;
    std::string name;
    std::vector<int> dependencies;
    /** Scripts can move a layer to another parent */
    mutable std::optional<int> parent;
    /** A named point on the parent's bones it moves with, instead of the parent itself. */
    mutable std::string attachment;
    /** The point of origin of the object */
    UserSettingUniquePtr origin;
    /** Transform fields for generic scene/group objects. Typed objects keep their own transform fields. */
    UserSettingUniquePtr groupScale;
    UserSettingUniquePtr groupAngles;
    UserSettingUniquePtr groupVisible;
    std::unique_ptr<PathFollow> pathFollow = nullptr;
    /** Whether the cursor meets the layer, and whether it goes on to the ones below */
    UserSettingUniquePtr solid = nullptr;
    UserSettingUniquePtr disablePropagation = nullptr;
    /** Its place in scenes that sort layers themselves, low to high */
    UserSettingUniquePtr sortOrder = nullptr;
    /** The layer's entry in scene.json, which scripts can read and copy. Empty for the engine's own layers */
    std::string config = {};
};

/**
 * Base class for all objects, represents a single object in the scene
 *
 * @see Image
 * @see Sound
 * @see Particle
 * @see Text
 * @see Light
 */
class Object : public TypeCaster, public ObjectData {
public:
    explicit Object (ObjectData data) noexcept : TypeCaster (), ObjectData (std::move (data)) { };
    ~Object () override = default;
};

/**
 * Overrides effect's passes configuration
 *
 * @see ImageEffect
 * @see EffectPass
 */
struct ImageEffectPassOverride {
    int id;
    ComboMap combos;
    ShaderConstantMap constants;
    TextureMap textures;
    TextureMap usertextures;
    std::optional<std::string> shaderOverride; // Overrides MaterialPass::shader when set
};

/**
 * Override information for an specific effect
 *
 * @see ImageEffect
 * @see Effect
 * @see EffectPass
 * @see ImageEffectPass
 */
struct ImageEffect {
    /** Not sure what it's used for */
    int id;
    /** Effect's name for the editor */
    std::string name;
    /** If this effect is visible or not */
    UserSettingUniquePtr visible;
    /** The instance's own combos, which the effect's "conditions" test */
    ComboMap combos;
    /** Pass overrides to apply to the effect's passes */
    std::vector<ImageEffectPassOverrideUniquePtr> passOverrides;
    /** The effect definition */
    EffectUniquePtr effect;
};

/**
 * Animation layers for the puppet warp
 */
struct ImageAnimationLayer {
    int id;
    /** What scripts know it by */
    std::string name;
    UserSettingUniquePtr rate;
    UserSettingUniquePtr visible;
    UserSettingUniquePtr blend;
    /** Clip id inside the puppet .mdl (MDLA animation id) */
    UserSettingUniquePtr animation;
    /** Add frame-relative motion to the shared layer pose instead of overriding it */
    bool additive;
    /** Fade in when it starts and out at its ends, over `blendTime` seconds */
    bool blendIn, blendOut;
    float blendTime;
    /** Holds a frame, from 0 up; an editor's preview sets it, scenes have no such field */
    UserSettingUniquePtr frame;
    /** What it plays instead of a clip: one of the model's blend animations, or its state machines */
    std::optional<int> blendAnimation, stateMachine;
    /** The target a state machine starts at, by its id; -1 leaves that to the machine */
    UserSettingUniquePtr target;
    /** Values for blend parameters, by their id */
    std::map<std::string, UserSettingUniquePtr> parameters;
};

struct ImageData {
    /** The scale of the image */
    UserSettingUniquePtr scale;
    /** The rotation of the image */
    UserSettingUniquePtr angles;
    /** If the image is visible or not */
    UserSettingUniquePtr visible;
    /** The alpha of the image */
    UserSettingUniquePtr alpha;
    /** The color of the image */
    UserSettingUniquePtr color;
    // TODO: WRITE A COUPLE OF ENUMS FOR THIS
    /** The alignment of the image */
    UserSettingUniquePtr alignment;
    /** The size of the image in pixels */
    glm::vec2 size;
    /** Whether the scene gives it a size of zero, unlike one it doesn't give a size */
    bool empty = false;
    /** Parallax depth used for parallax scrolling */
    UserSettingUniquePtr parallaxDepth;
    /** The color blending mode for this image */
    UserSettingUniquePtr colorBlendMode;
    /** The brightness of the image */
    UserSettingUniquePtr brightness;
    bool copyBackground;
    /** The material in use for this image */
    ModelUniquePtr model;
    /** The effects applied to this image after the material is rendered */
    std::vector<ImageEffectUniquePtr> effects;
    /** The animation layers used in the puppet warp */
    std::vector<ImageAnimationLayerUniquePtr> animationLayers;
    bool perspective;
    /** Shared with the text whose layer this is, if it is one */
    std::shared_ptr<PathDeform> pathDeform = nullptr;
};

class Image : public Object, public ImageData {
public:
    explicit Image (ObjectData data, ImageData imageData) noexcept :
	Object (std::move (data)), ImageData (std::move (imageData)) { };
    ~Image () override = default;
};

/** A curve for other layers to follow, bend along or send particles down. It draws nothing itself. */
struct PathData {
    struct Point {
	/** 0 auto, 1 mirror, 2 independent, 3 corner */
	int handles;
	/** Relative to the layer, y up; the handles relative to the position */
	UserSettingUniquePtr position;
	UserSettingUniquePtr incoming;
	UserSettingUniquePtr outgoing;
	/** Names the point's properties, as in `point3_position` */
	std::string id;
    };
    std::vector<Point> points;
    bool closed;
    /** 0 to 2 */
    UserSettingUniquePtr quality;
};

class Path : public Object, public PathData {
public:
    explicit Path (ObjectData data, PathData pathData) noexcept :
	Object (std::move (data)), PathData (std::move (pathData)) { };
    ~Path () override = default;
};

struct SoundData {
    /** "loop", "random" or "single"; anything else plays once too */
    std::optional<std::string> playbackmode;
    /** One of these is picked at random each time the layer plays */
    std::vector<std::string> sounds;
    UserSettingUniquePtr volume;
    /** Seconds of silence between two sounds in random mode */
    float mintime = 1.0f;
    float maxtime = 5.0f;
    /** Waits for a script to start it */
    bool startsilent = false;
    /** Plays a mono sound from where the layer is */
    bool spatialization = false;
    float attenuation = 1.0f;
    float mindistance = 1.0f;
};

class Sound : public Object, public SoundData {
public:
    explicit Sound (ObjectData data, SoundData soundData) noexcept :
	Object (std::move (data)), SoundData (std::move (soundData)) { };
    ~Sound () override = default;
};

/**
 * Particle control points for forces and positions
 */
struct ParticleControlPoint {
    int id;
    uint32_t flags;
    glm::vec3 offset;
    bool lockToPointer;
    /** Mirror the parent system's control point at this index (child systems; -1 = none) */
    int parentControlPoint;
    glm::vec3 angles;
};

/**
 * Particle initializer base and implementations
 */
class ParticleInitializerBase : public TypeCaster {
public:
    virtual ~ParticleInitializerBase () = default;
};

class ColorRandomInitializer : public ParticleInitializerBase {
public:
    ColorRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class SizeRandomInitializer : public ParticleInitializerBase {
public:
    SizeRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class AlphaRandomInitializer : public ParticleInitializerBase {
public:
    AlphaRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class LifetimeRandomInitializer : public ParticleInitializerBase {
public:
    LifetimeRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class VelocityRandomInitializer : public ParticleInitializerBase {
public:
    VelocityRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class RotationRandomInitializer : public ParticleInitializerBase {
public:
    RotationRandomInitializer (UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent) :
	min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class AngularVelocityRandomInitializer : public ParticleInitializerBase {
public:
    AngularVelocityRandomInitializer (
	UserSettingUniquePtr min, UserSettingUniquePtr max, UserSettingUniquePtr exponent
    ) : min (std::move (min)), max (std::move (max)), exponent (std::move (exponent)) { }
    UserSettingUniquePtr min;
    UserSettingUniquePtr max;
    UserSettingUniquePtr exponent;
};

class TurbulentVelocityRandomInitializer : public ParticleInitializerBase {
public:
    TurbulentVelocityRandomInitializer (
	UserSettingUniquePtr speedMin, UserSettingUniquePtr speedMax, UserSettingUniquePtr scale,
	UserSettingUniquePtr offset, UserSettingUniquePtr forward, UserSettingUniquePtr timeScale,
	UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax, UserSettingUniquePtr right
    ) :
	speedMin (std::move (speedMin)), speedMax (std::move (speedMax)), scale (std::move (scale)),
	offset (std::move (offset)), forward (std::move (forward)), timeScale (std::move (timeScale)),
	phaseMin (std::move (phaseMin)), phaseMax (std::move (phaseMax)), right (std::move (right)) { }
    UserSettingUniquePtr speedMin;
    UserSettingUniquePtr speedMax;
    UserSettingUniquePtr scale;
    UserSettingUniquePtr offset;
    UserSettingUniquePtr forward;
    UserSettingUniquePtr timeScale;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
    UserSettingUniquePtr right;
};

/** An initializer read by the names of its fields; see CParticleElements.cpp */
class FieldsInitializer : public ParticleInitializerBase {
public:
    explicit FieldsInitializer (ParticleFields fields) : fields (std::move (fields)) { }
    ParticleFields fields;
};

using ParticleInitializerUniquePtr = std::unique_ptr<ParticleInitializerBase>;

/**
 * Particle operator base and implementations
 */
class ParticleOperatorBase : public TypeCaster {
public:
    virtual ~ParticleOperatorBase () = default;
    /** The operator as the file writes it; its blend times are read from here */
    ParticleFields fields;
};

/** An operator read by the names of its fields; see CParticleElements.cpp */
class FieldsOperator : public ParticleOperatorBase { };

class MovementOperator : public ParticleOperatorBase {
public:
    MovementOperator (UserSettingUniquePtr drag, UserSettingUniquePtr gravity) :
	drag (std::move (drag)), gravity (std::move (gravity)) { }
    UserSettingUniquePtr drag;
    UserSettingUniquePtr gravity;
};

class AngularMovementOperator : public ParticleOperatorBase {
public:
    AngularMovementOperator (UserSettingUniquePtr drag, UserSettingUniquePtr force) :
	drag (std::move (drag)), force (std::move (force)) { }
    UserSettingUniquePtr drag;
    UserSettingUniquePtr force;
};

class AlphaFadeOperator : public ParticleOperatorBase {
public:
    AlphaFadeOperator (UserSettingUniquePtr fadeInTime, UserSettingUniquePtr fadeOutTime) :
	fadeInTime (std::move (fadeInTime)), fadeOutTime (std::move (fadeOutTime)) { }
    UserSettingUniquePtr fadeInTime;
    UserSettingUniquePtr fadeOutTime;
};

class SizeChangeOperator : public ParticleOperatorBase {
public:
    SizeChangeOperator (
	UserSettingUniquePtr startTime, UserSettingUniquePtr endTime, UserSettingUniquePtr startValue,
	UserSettingUniquePtr endValue
    ) :
	startTime (std::move (startTime)), endTime (std::move (endTime)), startValue (std::move (startValue)),
	endValue (std::move (endValue)) { }
    UserSettingUniquePtr startTime;
    UserSettingUniquePtr endTime;
    UserSettingUniquePtr startValue;
    UserSettingUniquePtr endValue;
};

class AlphaChangeOperator : public ParticleOperatorBase {
public:
    AlphaChangeOperator (
	UserSettingUniquePtr startTime, UserSettingUniquePtr endTime, UserSettingUniquePtr startValue,
	UserSettingUniquePtr endValue
    ) :
	startTime (std::move (startTime)), endTime (std::move (endTime)), startValue (std::move (startValue)),
	endValue (std::move (endValue)) { }
    UserSettingUniquePtr startTime;
    UserSettingUniquePtr endTime;
    UserSettingUniquePtr startValue;
    UserSettingUniquePtr endValue;
};

class ColorChangeOperator : public ParticleOperatorBase {
public:
    ColorChangeOperator (
	UserSettingUniquePtr startTime, UserSettingUniquePtr endTime, UserSettingUniquePtr startValue,
	UserSettingUniquePtr endValue
    ) :
	startTime (std::move (startTime)), endTime (std::move (endTime)), startValue (std::move (startValue)),
	endValue (std::move (endValue)) { }
    UserSettingUniquePtr startTime;
    UserSettingUniquePtr endTime;
    UserSettingUniquePtr startValue;
    UserSettingUniquePtr endValue;
};

class TurbulenceOperator : public ParticleOperatorBase {
public:
    TurbulenceOperator (
	UserSettingUniquePtr scale, UserSettingUniquePtr speedMin, UserSettingUniquePtr speedMax,
	UserSettingUniquePtr timeScale, UserSettingUniquePtr mask, UserSettingUniquePtr phaseMin,
	UserSettingUniquePtr phaseMax, UserSettingUniquePtr audioProcessingMode,
	UserSettingUniquePtr audioProcessingBounds, UserSettingUniquePtr audioProcessingExponent,
	UserSettingUniquePtr audioProcessingFrequencyStart, UserSettingUniquePtr audioProcessingFrequencyEnd
    ) :
	scale (std::move (scale)), speedMin (std::move (speedMin)), speedMax (std::move (speedMax)),
	timeScale (std::move (timeScale)), mask (std::move (mask)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)), audioProcessingMode (std::move (audioProcessingMode)),
	audioProcessingBounds (std::move (audioProcessingBounds)),
	audioProcessingExponent (std::move (audioProcessingExponent)),
	audioProcessingFrequencyStart (std::move (audioProcessingFrequencyStart)),
	audioProcessingFrequencyEnd (std::move (audioProcessingFrequencyEnd)) { }
    UserSettingUniquePtr scale;
    UserSettingUniquePtr speedMin;
    UserSettingUniquePtr speedMax;
    UserSettingUniquePtr timeScale;
    UserSettingUniquePtr mask;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
    UserSettingUniquePtr audioProcessingMode;
    UserSettingUniquePtr audioProcessingBounds;
    UserSettingUniquePtr audioProcessingExponent;
    UserSettingUniquePtr audioProcessingFrequencyStart;
    UserSettingUniquePtr audioProcessingFrequencyEnd;
};

class OscillateAlphaOperator : public ParticleOperatorBase {
public:
    OscillateAlphaOperator (
	UserSettingUniquePtr frequencyMin, UserSettingUniquePtr frequencyMax, UserSettingUniquePtr scaleMin,
	UserSettingUniquePtr scaleMax, UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax
    ) :
	frequencyMin (std::move (frequencyMin)), frequencyMax (std::move (frequencyMax)),
	scaleMin (std::move (scaleMin)), scaleMax (std::move (scaleMax)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)) { }
    UserSettingUniquePtr frequencyMin;
    UserSettingUniquePtr frequencyMax;
    UserSettingUniquePtr scaleMin;
    UserSettingUniquePtr scaleMax;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
};

class OscillateSizeOperator : public ParticleOperatorBase {
public:
    OscillateSizeOperator (
	UserSettingUniquePtr frequencyMin, UserSettingUniquePtr frequencyMax, UserSettingUniquePtr scaleMin,
	UserSettingUniquePtr scaleMax, UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax
    ) :
	frequencyMin (std::move (frequencyMin)), frequencyMax (std::move (frequencyMax)),
	scaleMin (std::move (scaleMin)), scaleMax (std::move (scaleMax)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)) { }
    UserSettingUniquePtr frequencyMin;
    UserSettingUniquePtr frequencyMax;
    UserSettingUniquePtr scaleMin;
    UserSettingUniquePtr scaleMax;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
};

class OscillatePositionOperator : public ParticleOperatorBase {
public:
    OscillatePositionOperator (
	UserSettingUniquePtr frequencyMin, UserSettingUniquePtr frequencyMax, UserSettingUniquePtr scaleMin,
	UserSettingUniquePtr scaleMax, UserSettingUniquePtr phaseMin, UserSettingUniquePtr phaseMax,
	UserSettingUniquePtr mask
    ) :
	frequencyMin (std::move (frequencyMin)), frequencyMax (std::move (frequencyMax)),
	scaleMin (std::move (scaleMin)), scaleMax (std::move (scaleMax)), phaseMin (std::move (phaseMin)),
	phaseMax (std::move (phaseMax)), mask (std::move (mask)) { }
    UserSettingUniquePtr frequencyMin;
    UserSettingUniquePtr frequencyMax;
    UserSettingUniquePtr scaleMin;
    UserSettingUniquePtr scaleMax;
    UserSettingUniquePtr phaseMin;
    UserSettingUniquePtr phaseMax;
    UserSettingUniquePtr mask;
};

using ParticleOperatorUniquePtr = std::unique_ptr<ParticleOperatorBase>;

/**
 * Particle renderer configuration
 */
struct ParticleRenderer {
    std::string name;
    float length;
    float maxLength;
    float minLength;
    float subdivision;
    float segments; // ropetrail: number of history segments per particle
    float uvScale;
    bool uvScrolling;
    bool uvSmoothing; // rope only: reduces flickering when lifetimes are identical
    bool fadeAlpha; // ropetrail: fade alpha along trail
    bool fadeSize; // ropetrail: fade size along trail
    std::string orientation; // screen, upright or fixed
    glm::vec3 axis; // the way fixed particles face
};

struct ParticleChild {
    std::string type;
    std::string name;
    int maxCount;
    int controlPointStartIndex;
    float probability;
    glm::vec3 angles;
    glm::vec3 origin;
    glm::vec3 scale;
    /** 1 places this child's control points on the parent's particles, 2 restarts it with the parent's emission */
    uint32_t flags;
    std::string particleFile;
    /** Fully parsed child system definition (null when the file failed to resolve) */
    ParticleUniquePtr definition;
};

/**
 * Instance override values
 */
struct ParticleInstanceOverride {
    UserSettingUniquePtr enabled;
    UserSettingUniquePtr alpha;
    UserSettingUniquePtr size;
    UserSettingUniquePtr lifetime;
    UserSettingUniquePtr rate;
    UserSettingUniquePtr speed;
    UserSettingUniquePtr count;
    UserSettingUniquePtr color;
    UserSettingUniquePtr colorn;
    bool colornAuthored { false };
    /** Where the layer puts each control point, and its angles; null where the definition decides */
    std::array<UserSettingUniquePtr, 8> controlPoints {};
    std::array<UserSettingUniquePtr, 8> controlPointAngles {};
};

struct ParticleData {
    /** Position and transformation */
    UserSettingUniquePtr scale;
    UserSettingUniquePtr angles;
    UserSettingUniquePtr visible;

    /** Parallax depth */
    UserSettingUniquePtr parallaxDepth;

    /** Reference to particle definition file */
    std::string particleFile;

    /** Particle system configuration */
    std::string animationMode;
    float sequenceMultiplier;
    uint32_t maxCount;
    uint32_t startTime;
    uint32_t flags;

    /** Material for rendering */
    ModelUniquePtr material;

    /** Emitters, initializers, operators, renderers */
    std::vector<ParticleFields> emitters;
    std::vector<ParticleInitializerUniquePtr> initializers;
    std::vector<ParticleOperatorUniquePtr> operators;
    std::vector<ParticleRenderer> renderers;
    std::vector<ParticleControlPoint> controlPoints;
    std::vector<ParticleChild> children;

    /** The path and picture layers its elements use, by object id */
    std::optional<int> pathId;
    std::optional<int> imageId;

    /** Instance override */
    ParticleInstanceOverride instanceOverride;
};

class Particle : public Object, public ParticleData {
public:
    explicit Particle (ObjectData data, ParticleData particleData) noexcept :
	Object (std::move (data)), ParticleData (std::move (particleData)) { };
    ~Particle () override = default;
};

/**
 * Text object data. Phase 1 of text support covers only static text;
 * dynamic (script-driven) text captures the script source for a future
 * pass but renders whatever initial value the scene provides.
 */
struct TextData {
    /** Initial text content to render (for scripted text, this is the `value` placeholder) */
    UserSettingUniquePtr text;
    /** Font reference from scene (e.g. "fonts/VCR_OSD_MONO.ttf" or "systemfont_arial") */
    UserSettingUniquePtr font;
    /** Font size in points, optionally bound to a user setting or script */
    UserSettingUniquePtr pointSize;
    /** Bounding box size */
    glm::vec2 size;
    /** Scale (x, y, z) */
    UserSettingUniquePtr scale;
    /** Text color as linear-space RGB */
    UserSettingUniquePtr color;
    /** Alpha multiplier */
    UserSettingUniquePtr alpha;
    /** Whether the text is visible */
    UserSettingUniquePtr visible;
    /** Horizontal alignment: "left", "center", "right" */
    UserSettingUniquePtr alignment;
    /** Vertical alignment: "top", "center", "bottom" */
    UserSettingUniquePtr verticalalign;
    /** Screen edge the text keeps its distance to: "none", "center", "top", "topright", ... */
    UserSettingUniquePtr anchor;
    /** Draws backgroundcolor behind the text, padding pixels past it on every side */
    UserSettingUniquePtr opaquebackground;
    UserSettingUniquePtr backgroundcolor;
    /** How bright the background is in an HDR scene */
    UserSettingUniquePtr backgroundBrightness;
    UserSettingUniquePtr padding;
    /** Wrap rows at maxwidth pixels, before the object's scale */
    UserSettingUniquePtr limitwidth;
    UserSettingUniquePtr maxwidth;
    /** Draw at most maxrows rows, ending cut text with an ellipsis if limituseellipsis is set */
    UserSettingUniquePtr limitrows;
    UserSettingUniquePtr maxrows;
    UserSettingUniquePtr limituseellipsis;
    bool perspective = false;
    /** Pixels added after every glyph and between rows */
    UserSettingUniquePtr spacing;
    /** Widens the blanks of wrapped rows until they fill maxwidth */
    UserSettingUniquePtr blockalign;
    /** Draws glyphs from a distance field, which stays sharp at any scale and is what the font effects below use */
    UserSettingUniquePtr msdf;
    UserSettingUniquePtr outline;
    UserSettingUniquePtr outlineThickness;
    UserSettingUniquePtr outlineColor;
    UserSettingUniquePtr blur;
    UserSettingUniquePtr blurSize;
    UserSettingUniquePtr dropShadow;
    UserSettingUniquePtr dropShadowSize;
    UserSettingUniquePtr dropShadowOpacity;
    UserSettingUniquePtr dropShadowColor;
    /** Pixels right and down */
    UserSettingUniquePtr dropShadowOffset;
    /**
     * The image the text is drawn into, which holds its effects and blend mode. The text keeps its size and
     * place up to date. Null when it has neither
     */
    std::unique_ptr<Image> layer;
};

class Text : public Object, public TextData {
public:
    explicit Text (ObjectData data, TextData textData) noexcept :
	Object (std::move (data)), TextData (std::move (textData)) { };
    ~Text () override = default;
};

/** The image that runs an object's effects: the object itself, or the layer of a text; null for the rest */
inline const Image* effectImage (const Object& object) {
    if (const auto* text = dynamic_cast<const Text*> (&object)) {
	return text->layer.get ();
    }
    return dynamic_cast<const Image*> (&object);
}

/** A flat picture in a 3D scene that turns towards the viewer. */
struct SpriteData {
    MaterialUniquePtr material;
    /** Its width before the layer's scale; its height follows its picture */
    UserSettingUniquePtr size;
    UserSettingUniquePtr color;
    UserSettingUniquePtr alpha;
    UserSettingUniquePtr brightness;
    /** 0 faces the screen, 1 turns about `axis` only, 2 faces along it */
    UserSettingUniquePtr orientation;
    UserSettingUniquePtr axis;
    /** The point of the picture that is where the layer is */
    UserSettingUniquePtr pivot;
    /** Degrees, about where it faces */
    UserSettingUniquePtr rotation;
    /** `axis` stays put when the layer turns */
    bool worldSpace = true;
    /** Goes where the camera goes, as if infinitely far */
    bool cameraRelative = false;
    /** Its top points to the middle of the screen */
    bool towardsCenter = false;
    /** Shrinks and fades as models cover it */
    bool occlusion = true;
    UserSettingUniquePtr occlusionScale;
};

class SpriteObject : public Object, public SpriteData {
public:
    explicit SpriteObject (ObjectData data, SpriteData spriteData) noexcept :
	Object (std::move (data)), SpriteData (std::move (spriteData)) { };
    ~SpriteObject () override = default;
};

/** One shot of a camera. A channel without keys keeps the camera's own value. */
struct CameraPath {
    std::string id;
    std::string name;
    bool visible = true;
    float rate = 1.0f;
    AnimationTimeline center;
    AnimationTimeline eye;
    AnimationTimeline up;
    AnimationTimeline zoom;
    AnimationTimeline fov;
    /** Carries the length, speed, mode and events every channel shares */
    AnimationTimeline clock;
};

/** A camera layer. Its place and turn live in the ObjectData base. */
struct CameraObjectData {
    /** Degrees, for 3D scenes */
    UserSettingUniquePtr fov;
    /** For 2D scenes */
    UserSettingUniquePtr zoom;
    std::vector<CameraPath> paths;
    /** Plays the paths in their order rather than at random */
    bool sequential = false;
    bool repeatSequence = true;
    bool disableAfterCompletion = false;
    /** Paths go on while another camera has the view */
    bool backgroundPlay = true;
};

class CameraObject : public Object, public CameraObjectData {
public:
    explicit CameraObject (ObjectData data, CameraObjectData cameraData) noexcept :
	Object (std::move (data)), CameraObjectData (std::move (cameraData)) { };
    ~CameraObject () override = default;
};

struct ModelObjectData {
    UserSettingUniquePtr scale;
    UserSettingUniquePtr angles;
    UserSettingUniquePtr visible;
    UserSettingUniquePtr alpha;
    UserSettingUniquePtr color;
    std::string modelFile;
    std::shared_ptr<Render::Objects::PuppetModel> geometry;
    std::vector<ImageAnimationLayerUniquePtr> animationLayers;
    /** Material of the FIRST submesh (also the renderable's material) */
    MaterialUniquePtr material;
    /** Materials of submeshes 1..N-1 (multi-submesh .mdl; empty for single-mesh models) */
    std::vector<MaterialUniquePtr> extraMaterials;
    bool perspective;
    bool castShadow = true;
    /** Blends and state machines its animation layers can play; null without */
    std::unique_ptr<Render::ModelMotion> motion;
    /** Moves the whole model the way its root bone goes */
    UserSettingUniquePtr rootMotion;
};

class ModelObject : public Object, public ModelObjectData {
public:
    explicit ModelObject (ObjectData data, ModelObjectData modelData) noexcept :
	Object (std::move (data)), ModelObjectData (std::move (modelData)) { };
    ~ModelObject () override = default;
};

/**
 * Scene light source ("light": "lpoint"/"lspot"/"ltube"/"ldirectional").
 * Position/angles/parent live in the ObjectData base (origin/groupAngles/parent).
 */
struct LightData {
    /** Authored light type string: lpoint, lspot, ltube, ldirectional */
    std::string lightType;
    UserSettingUniquePtr color;
    UserSettingUniquePtr intensity;
    /** Falloff radius (world units) */
    UserSettingUniquePtr radius;
    UserSettingUniquePtr exponent;
    /** Spot inner cone (degrees) */
    UserSettingUniquePtr innercone;
    /** Spot outer cone (degrees) */
    UserSettingUniquePtr outercone;
    glm::vec3 controlPoint;
    glm::vec3 cascadeDistances;
    bool castShadow;
    /** Nothing nearer to a point light than this shades it */
    float sourceSize;
    /** The texture a spot light projects; empty without */
    std::string cookie;
    bool castVolumetrics;
    UserSettingUniquePtr density;
    UserSettingUniquePtr volumetricsScattering;
    UserSettingUniquePtr volumetricsExponent;
    /** How far off a directional light shows in the air */
    UserSettingUniquePtr volumetricsDistance;
};

class Light : public Object, public LightData {
public:
    explicit Light (ObjectData data, LightData lightData) noexcept :
	Object (std::move (data)), LightData (std::move (lightData)) { };
    ~Light () override = default;
};
} // namespace WallpaperEngine::Data::Model
