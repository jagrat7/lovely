// The emitters, and the initializers and operators read by the names of their fields. Names, defaults, flags and
// formulas follow wallpaper64.exe 2.9.74: the loader at 0x1401daaa0, emission at 0x140211f50, initializers at
// 0x140215b90 and operators at 0x140219a10. A definition counts Y up and a system's own space counts it down, so
// every vector read from one goes through authored ().

#include "CImage.h"
#include "CParticle.h"
#include "CPath.h"
#include "Effects/EngineUniforms.h"

#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Maths.h"

#include <GL/glew.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/noise.hpp>

extern float g_Time;
extern float g_Daytime;

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Maths::randomFloat;

namespace {
glm::vec3 authored (const glm::vec3& value) { return { value.x, -value.y, value.z }; }

glm::vec3 unit (const glm::vec3& value, const glm::vec3& fallback = glm::vec3 (0.0f)) {
    const float length = glm::length (value);
    return length > 1e-6f ? value / length : fallback;
}

void kill (ParticleInstance& p) { p.age = p.lifetime; }

template <size_t N> int indexOf (const std::array<std::string_view, N>& names, const std::string& name) {
    const auto it = std::ranges::find (names, name);
    return it == names.end () ? 0 : static_cast<int> (it - names.begin ());
}

// The order both remap elements count their values in: scalars up to COLOR, vectors from there
enum Remap {
    LIFETIME_FRACTION,
    MAX_LIFETIME,
    SIZE,
    OPACITY,
    SPEED,
    ROTATION,
    ANGULAR_SPEED,
    DISTANCE_TO_CONTROL_POINT,
    DISTANCE_TO_CAMERA,
    POSITION_BETWEEN,
    RUNTIME,
    TIME_OF_DAY,
    SYSTEM_TIME,
    LAYER_TIME,
    COLOR,
    POSITION,
    VELOCITY,
    CONTROL_POINT,
    DELTA_TO_CONTROL_POINT,
    DIRECTION_TO_CONTROL_POINT,
    LAYER_ORIGIN,
};
constexpr std::array<std::string_view, 21> REMAP_VALUES = { "lifetimefraction",
							    "maxlifetime",
							    "size",
							    "opacity",
							    "speed",
							    "rotation",
							    "angularspeed",
							    "distancetocontrolpoint",
							    "distancetocamera",
							    "positionbetweentwocontrolpoints",
							    "runtime",
							    "timeofday",
							    "particlesystemtime",
							    "layertime",
							    "color",
							    "position",
							    "velocity",
							    "controlpoint",
							    "deltatocontrolpoint",
							    "directiontocontrolpoint",
							    "layerorigin" };
constexpr std::array<std::string_view, 4> REMAP_OPERATIONS = { "remap", "multiply", "add", "subtract" };
constexpr std::array<std::string_view, 8> REMAP_COMPONENTS = { "all", "x", "y", "z", "sum", "average", "max", "min" };
constexpr std::array<std::string_view, 7> REMAP_TRANSFORMS
    = { "none", "sine", "square", "saw", "triangle", "simplexnoise", "fbmnoise" };
constexpr std::array<std::string_view, 14> EVENT_VALUES
    = { "setcolor",           "multiplycolor",     "setopacity",
	"multiplyopacity",    "setcoloropacity",   "multiplycoloropacity",
	"setvelocity",        "addvelocity",       "setsize",
	"multiplysize",       "setrotation",       "addrotation",
	"setangularvelocity", "addangularvelocity" };
/** Those from setopacity to multiplycoloropacity */
constexpr bool inheritsOpacity (const int value) { return value >= 2 && value <= 5; }

float operate (const int operation, const float current, const float value) {
    switch (operation) {
	case 1:
	    return current * value;
	case 2:
	    return current + value;
	case 3:
	    return current - value;
	default:
	    return value;
    }
}

float fbm (float x, float y, const int octaves) {
    float sum = 0.0f, amplitude = 1.0f, total = 0.0f;
    for (int i = 0; i < std::clamp (octaves, 1, 8); i++) {
	sum += glm::simplex (glm::vec2 (x, y)) * amplitude;
	total += amplitude;
	amplitude *= 0.5f;
	x *= 2.0f;
	y *= 2.0f;
    }
    return sum / total;
}

float transformed (const int transform, const float value, const float scale, const int octaves) {
    const float x = value * scale;
    switch (transform) {
	case 1:
	    return std::sin (x * glm::pi<float> ()) * 0.5f + 0.5f;
	case 2:
	    return std::round (x - std::floor (x));
	case 3:
	    return x - std::floor (x);
	case 4:
	    return 1.0f - std::abs (2.0f * (std::abs (x) - std::floor (std::abs (x))) - 1.0f);
	case 5:
	    return fbm (x, 0.0f, 1) * 0.5f + 0.5f;
	case 6:
	    return fbm (x, 0.0f, octaves) * 0.5f + 0.5f;
	default:
	    return value;
    }
}

glm::vec3 fromHsv (float hue, const float saturation, const float value) {
    hue = (hue - std::floor (hue)) * 6.0f;
    const glm::vec3 pure = glm::clamp (
	glm::vec3 (std::abs (hue - 3.0f) - 1.0f, 2.0f - std::abs (hue - 2.0f), 2.0f - std::abs (hue - 4.0f)), 0.0f, 1.0f
    );
    return value * glm::mix (glm::vec3 (1.0f), pure, saturation);
}

glm::vec3 toHsv (const glm::vec3& color) {
    const float high = std::max ({ color.r, color.g, color.b }), low = std::min ({ color.r, color.g, color.b });
    const float range = high - low;
    float hue = 0.0f;
    if (range > 0.0f) {
	hue = high == color.r ? (color.g - color.b) / range
	    : high == color.g ? 2.0f + (color.b - color.r) / range
			      : 4.0f + (color.r - color.g) / range;
	hue /= 6.0f;
    }
    return { hue - std::floor (hue), high > 0.0f ? range / high : 0.0f, high };
}
} // namespace

bool CParticle::isElementSupported (const std::string_view group, const std::string_view name) {
    static constexpr std::array<std::string_view, 7> INITIALIZERS = { "hsvcolorrandom",
								      "colorlist",
								      "positionoffsetrandom",
								      "inheritcontrolpointvelocity",
								      "mapsequencearoundcontrolpoint",
								      "mapsequencebetweencontrolpoints",
								      "remapinitialvalue" };
    static constexpr std::array<std::string_view, 17> OPERATORS
	= { "movementpath", "forcepath", "controlpointattract", "maintaindistancetocontrolpoint",
	    "maintaindistancebetweencontrolpoints", "reducemovementnearcontrolpoint", "vortex", "vortex_v2", "boids",
	    "capvelocity", "remapvalue", "inheritvaluefromevent", "collisionplane", "collisionsphere",
	    "collisionbounds", "collisionquad",
	    // Wallpaper Engine reads it and does nothing with it
	    "collisionbox" };
    return group == "initializer"
	? name == "inheritinitialvaluefromevent" || std::ranges::find (INITIALIZERS, name) != INITIALIZERS.end ()
	: std::ranges::find (OPERATORS, name) != OPERATORS.end ();
}

int CParticle::disabledOverrides (const ParticleFields& fields) const {
    const int own = fields.integer ("disabledinstanceoverrides", 0);
    return static_cast<int> (this->m_particle.flags & 0xF8u) | ((own & 1) != 0 ? OverrideSize : 0)
	| ((own & 2) != 0 ? OverrideLifetime : 0) | ((own & 4) != 0 ? OverrideColor : 0)
	| ((own & 8) != 0 ? OverrideSpeed : 0);
}

float CParticle::override (const Override kind, const int disabled) const {
    if ((disabled & kind) != 0) {
	return 1.0f;
    }
    const auto& values = this->m_particle.instanceOverride;
    switch (kind) {
	case OverrideSize:
	    return values.size->value->getFloat () * this->m_inhSize;
	case OverrideSpeed:
	    return values.speed->value->getFloat () * this->m_inhSpeed;
	case OverrideCount:
	    return values.count->value->getFloat ();
	case OverrideLifetime:
	    return values.lifetime->value->getFloat () * this->m_inhLifetime;
	default:
	    return 1.0f;
    }
}

std::function<float ()> CParticle::audioResponse (const ParticleFields& fields) const {
    const int mode = fields.integer ("audioprocessingmode", 0);
    if (mode < 1 || mode > 3) {
	return [] { return 1.0f; };
    }
    const glm::vec3 bounds = fields.vector ("audioprocessingbounds", glm::vec3 (0.8f, 1.0f, 0.0f));
    const float exponent = fields.number ("audioprocessingexponent", 2.0f);
    const int from = std::clamp (fields.integer ("audioprocessingfrequencystart", 0), 0, 15);
    const int to = std::clamp (fields.integer ("audioprocessingfrequencyend", 1), from, 15);

    return [this, mode, bounds, exponent, from, to] {
	const auto& recorder = this->getScene ().getAudioContext ().getRecorder ();
	float level = 0.0f;
	for (int band = from; band <= to; band++) {
	    const float left = recorder.audio16Left[band], right = recorder.audio16Right[band];
	    level = std::max (level, mode == 1 ? left : mode == 2 ? right : (left + right) * 0.5f);
	}
	const float t = std::clamp ((level - bounds.x) / std::max (bounds.y - bounds.x, 1e-6f), 0.0f, 1.0f);
	return std::clamp (std::pow (t * t * (3.0f - 2.0f * t), exponent), 0.0f, 1.0f);
    };
}

const ControlPointData& CParticle::controlPoint (const int index) const {
    return this->m_controlPoints[static_cast<size_t> (std::clamp (index, 0, 7))];
}

const ParticlePath* CParticle::path () {
    if (this->m_pathTime != this->m_time) {
	this->m_pathTime = this->m_time;
	const auto id = this->rootSystem ()->m_particle.pathId;
	const auto* object = id.has_value () ? this->getScene ().getObject (*id) : nullptr;
	if (object != nullptr && object->is<CPath> ()) {
	    const auto transform = object->getTransform ();
	    const auto place = [this, &transform] (const glm::vec3& point) {
		return this->sceneToSystem (transform.origin + transform.rotation * (point * transform.scale));
	    };
	    const auto& curve = object->as<CPath> ()->getCurve ();
	    // Measured again only when the curve changed, or where it is, which these four points tell
	    const PathPlace now { object->as<CPath> ()->getVersion (), place (glm::vec3 (0.0f)),
				  place (glm::vec3 (1.0f, 0.0f, 0.0f)), place (glm::vec3 (0.0f, 1.0f, 0.0f)),
				  place (glm::vec3 (0.0f, 0.0f, 1.0f)) };
	    if (now != this->m_pathPlace) {
		this->m_pathPlace = now;
		this->m_path = ParticlePath (curve, place);
	    }
	} else {
	    this->m_path = {};
	    this->m_pathPlace = {};
	}
    }
    return this->m_path.empty () ? nullptr : &this->m_path;
}

// ========== EMITTERS ==========

void CParticle::setupEmitters () {
    for (const auto& emitter : this->m_particle.emitters) {
	PlaceFunc place;

	if (emitter.name == "sphererandom" || emitter.name == "instant") {
	    place = this->createSpherePlace (emitter);
	} else if (emitter.name == "boxrandom") {
	    place = this->createBoxPlace (emitter);
	} else if (emitter.name == "layerpath") {
	    place = this->createPathPlace (emitter);
	} else if (emitter.name == "layerimage") {
	    place = this->createImagePlace (emitter);
	} else {
	    sLog.out ("Unknown emitter type: ", emitter.name);
	    continue;
	}

	this->m_emitters.push_back (this->createEmitter (emitter, std::move (place)));

	if (emitter.number ("duration", 0.0f) > 0.0f && emitter.number ("rate", 10.0f) > 0.0f) {
	    this->m_burstSeconds
		= std::max (this->m_burstSeconds, emitter.number ("delay", 0.0f) + emitter.number ("duration", 0.0f));
	}
    }
}

EmitterFunc CParticle::createEmitter (const ParticleFields& emitter, PlaceFunc place) {
    // emission as the file writes it; `instant` is Linux's own spelling of a sphere that fires once
    const bool instant = emitter.name == "instant";
    const float rate = emitter.number ("rate", instant ? 0.0f : 10.0f);
    const int instantaneous = emitter.integer ("instantaneous", instant ? emitter.integer ("count", 0) : 0);
    const float delay = emitter.number ("delay", 0.0f), duration = emitter.number ("duration", 0.0f);
    const bool onePerFrame = emitter.flag (2), periodic = emitter.flag (4);
    const auto range = [&emitter] (const char* low, const char* high, const float a, const float b) {
	const float to = emitter.number (high, b);
	return glm::vec2 (std::min (emitter.number (low, a), to), to);
    };
    const glm::vec2 on = range ("minperiodicduration", "maxperiodicduration", 2.0f, 3.0f);
    const glm::vec2 off = range ("minperiodicdelay", "maxperiodicdelay", 1.0f, 2.0f);
    const int perPeriod = emitter.integer ("maxtoemitperperiod", 0);

    return [this, place = std::move (place), audio = this->audioResponse (emitter), rate, instantaneous, delay,
	    duration, onePerFrame, periodic, on, off, perPeriod, disabled = this->disabledOverrides (emitter),
	    pending = 0.0f, waited = 0.0f, elapsed = 0.0f, burst = instantaneous, period = 0.0f, inPeriod = 0] (
	       std::vector<ParticleInstance>& particles, uint32_t& count, const float dt, const EmitContext& ctx
	   ) mutable {
	int amount = 0;

	if (ctx.burst) {
	    amount = instantaneous > 0 ? instantaneous : duration > 0.0f && rate > 0.0f ? 0 : 1;
	    burst = 0;
	} else {
	    if (waited < delay) {
		waited += dt;
		return;
	    }
	    if (duration > 0.0f && elapsed >= duration) {
		return;
	    }
	    elapsed += dt;

	    float flow = rate * this->override (OverrideCount, disabled) * audio ();
	    if (periodic) {
		// above zero while it emits, below while it waits
		if (period <= 0.0f) {
		    period += dt;
		    if (period < 0.0f) {
			return;
		    }
		    period = std::max (randomFloat (this->m_rng, on.x, on.y), 1e-4f);
		    burst = instantaneous;
		    inPeriod = 0;
		    this->m_periods++;
		} else {
		    period -= dt;
		    if (period <= 0.0f) {
			period = -std::max (randomFloat (this->m_rng, off.x, off.y), 1e-4f);
		    }
		}
	    }

	    pending += flow * dt;
	    // never more at once than a system may hold
	    amount = static_cast<int> (std::clamp (pending, 0.0f, 1e6f));
	    pending = std::max (pending - static_cast<float> (amount), 0.0f);
	    if (onePerFrame) {
		amount = std::min (amount, 1);
	    }
	    if (periodic && perPeriod > 0) {
		amount = std::min (amount, std::max (0, perPeriod - inPeriod));
		inPeriod += amount;
	    }
	    amount += std::clamp (burst, 0, 1000000);
	    burst = 0;
	}

	amount = std::min (amount, std::max (0, ctx.budget));
	for (int i = 0; i < amount && count < particles.size (); i++) {
	    auto& p = particles[count];
	    this->resetParticle (p, ctx.tag);
	    this->m_eventUid = ctx.eventUid;
	    if (!place (p, ctx.anchor)) {
		return;
	    }
	    for (auto& initializer : this->m_initializers) {
		initializer (p);
	    }
	    count++;
	}
    };
}

void CParticle::resetParticle (ParticleInstance& p, const uint16_t tag) {
    auto trail = std::move (p.trail);
    trail.clear ();
    p = ParticleInstance {};
    p.trail = std::move (trail);

    const auto& values = this->m_particle.instanceOverride;
    const int disabled = static_cast<int> (this->m_particle.flags & 0xF8u);
    if ((disabled & OverrideColor) == 0) {
	p.color = values.colorn->value->getVec3 () * this->m_inhColorN;
    }
    p.alpha = values.alpha->value->getFloat () * this->m_inhAlpha;
    p.size = 20.0f * this->override (OverrideSize, disabled) / this->worldSizeDivisor ();
    p.lifetime = this->override (OverrideLifetime, disabled);
    p.alive = true;
    p.frame = -1.0f;
    p.uid = this->m_nextUid++;
    if (this->m_nextUid == 0) {
	this->m_nextUid = 1;
    }
    p.ownerTag = tag;
    p.initial = { p.color, p.alpha, p.size, p.lifetime };
}

int CParticle::emitterControlPoint (const ParticleFields& emitter) const {
    // a missing field is control point 0, the system's origin unless the file ties it to the pointer
    return emitter.integer ("controlpoint", 0);
}

glm::vec3 CParticle::emitterOrigin (const ParticleFields& emitter) const {
    glm::vec3 origin = authored (emitter.vector ("origin", glm::vec3 (0.0f)));
    if ((this->m_particle.flags & 1) != 0) {
	const glm::vec3 scale = this->rootSystem ()->m_place.scale;
	for (int axis = 0; axis < 3; axis++) {
	    if (std::abs (scale[axis]) > 1e-6f) {
		origin[axis] /= scale[axis];
	    }
	}
    }
    return origin;
}

PlaceFunc CParticle::createSpherePlace (const ParticleFields& emitter) {
    const glm::vec3 directions = emitter.vector ("directions", glm::vec3 (1.0f, 1.0f, 0.0f));
    const glm::vec3 sign = authored (emitter.vector ("sign", glm::vec3 (0.0f)));
    const bool instant = emitter.name == "instant";
    const float near = emitter.vector ("distancemin", glm::vec3 (0.0f)).x;
    const float far = emitter.vector ("distancemax", glm::vec3 (instant ? 0.0f : 256.0f)).x;
    // 0 is the whole sphere and 1 a line along +X
    const float cone = std::clamp (emitter.number ("cone", 0.0f), 0.0f, 1.0f) * 2.0f - 1.0f;
    const float slow = emitter.number ("speedmin", 0.0f), fast = emitter.number ("speedmax", 0.0f);

    return [this, directions, sign, near, far, cone, slow, fast, origin = this->emitterOrigin (emitter),
	    point = this->emitterControlPoint (emitter)] (ParticleInstance& p, const glm::vec3& anchor) {
	const float x = randomFloat (this->m_rng, cone, 1.0f),
		    turn = randomFloat (this->m_rng, 0.0f, glm::two_pi<float> ());
	const float around = std::sqrt (std::max (0.0f, 1.0f - x * x));
	glm::vec3 offset = glm::vec3 (x, around * std::sin (turn), around * std::cos (turn)) * directions
	    * std::cbrt (randomFloat (this->m_rng, 0.0f, 1.0f));
	for (int axis = 0; axis < 3; axis++) {
	    if (sign[axis] != 0.0f) {
		offset[axis] = std::copysign (offset[axis], sign[axis]);
	    }
	}
	// a point on the centre still leaves in some direction
	glm::vec3 away = unit (offset);
	offset = away * (glm::length (offset) * (far - near) + near);
	if (glm::dot (offset, offset) < 1e-4f) {
	    away = unit (
		glm::vec3 (
		    randomFloat (this->m_rng, -1.0f, 1.0f), randomFloat (this->m_rng, -1.0f, 1.0f),
		    randomFloat (this->m_rng, -1.0f, 1.0f)
		)
		* directions
	    );
	}
	const auto& cp = this->controlPoint (point);
	p.position = cp.position + cp.rotation * offset + origin + anchor;
	p.velocity = cp.rotation * away * randomFloat (this->m_rng, slow, fast);
	return true;
    };
}

PlaceFunc CParticle::createBoxPlace (const ParticleFields& emitter) {
    const glm::vec3 directions = emitter.vector ("directions", glm::vec3 (1.0f, 1.0f, 0.0f));
    const glm::vec3 near = emitter.vector ("distancemin", glm::vec3 (0.0f));
    const glm::vec3 far = emitter.vector ("distancemax", glm::vec3 (256.0f, 256.0f, 0.0f));
    const float slow = emitter.number ("speedmin", 0.0f), fast = emitter.number ("speedmax", 0.0f);

    return [this, directions, near, far, slow, fast, origin = this->emitterOrigin (emitter),
	    point = this->emitterControlPoint (emitter)] (ParticleInstance& p, const glm::vec3& anchor) {
	glm::vec3 offset;
	for (int axis = 0; axis < 3; axis++) {
	    const float side = randomFloat (this->m_rng, -1.0f, 1.0f);
	    offset[axis]
		= std::copysign (near[axis] + std::abs (side) * (far[axis] - near[axis]), side) * directions[axis];
	}
	const auto& cp = this->controlPoint (point);
	p.position = cp.position + cp.rotation * offset + origin + anchor;
	p.velocity = cp.rotation * unit (offset) * randomFloat (this->m_rng, slow, fast);
	return true;
    };
}

PlaceFunc CParticle::createPathPlace (const ParticleFields& emitter) {
    const float start = std::clamp (emitter.number ("start", 0.0f), 0.0f, 1.0f);
    const float end = std::clamp (emitter.number ("end", 1.0f), 0.0f, 1.0f);
    const float exponent = emitter.number ("exponent", 1.0f);
    const bool sequential = emitter.number ("sequential", 0.0f) != 0.0f;
    const bool mirror = emitter.text ("limitbehavior", "repeat") == "mirror";
    const int count = std::max (1, emitter.integer ("sequencecount", 32));
    const float slow = emitter.number ("speedmin", 0.0f), fast = emitter.number ("speedmax", 0.0f);
    // along the path, to its side, and out of the canvas
    const glm::vec3 direction = emitter.vector ("direction", glm::vec3 (1.0f, 0.0f, 0.0f));

    return [this, start, end, exponent, sequential, mirror, count, slow, fast, direction, index = 0, step = 1,
	    period = this->m_periods] (ParticleInstance& p, const glm::vec3& anchor) mutable {
	const ParticlePath* curve = this->path ();
	if (curve == nullptr) {
	    return false;
	}
	float t;
	if (sequential) {
	    if (period != this->m_periods) {
		period = this->m_periods;
		index = 0;
		step = 1;
	    }
	    // the ends of a whole closed path are one place
	    const bool loop = curve->closed () && !mirror && std::abs (end - start) > 0.999999f;
	    t = count > 1 ? static_cast<float> (index) / static_cast<float> (loop ? count : count - 1) : 0.0f;
	    index += step;
	    if (index >= count || index < 0) {
		step = mirror ? -step : step;
		index = mirror ? std::clamp (index + 2 * step, 0, count - 1) : 0;
	    }
	} else {
	    t = std::pow (randomFloat (this->m_rng, 0.0f, 1.0f), exponent);
	}
	p.pathProgress = start + (end - start) * t;
	const auto sample = curve->at (p.pathProgress);
	const glm::vec3 side
	    = unit (glm::cross (sample.tangent, glm::vec3 (0.0f, 0.0f, 1.0f)), glm::vec3 (0.0f, -1.0f, 0.0f));
	p.position = sample.position + anchor;
	p.velocity = (sample.tangent * direction.x + side * direction.y + glm::vec3 (0.0f, 0.0f, direction.z))
	    * randomFloat (this->m_rng, slow, fast);
	return true;
    };
}

PlaceFunc CParticle::createImagePlace (const ParticleFields& emitter) {
    struct Pixel {
	glm::vec2 offset;
	glm::vec3 color;
    };
    auto pixels = std::make_shared<std::vector<Pixel>> ();
    const CImage* image = nullptr;

    if (const auto id = this->rootSystem ()->m_particle.imageId; id.has_value ()) {
	if (const CObject* object = this->getScene ().getObject (*id); object != nullptr && object->is<CImage> ()) {
	    image = object->as<CImage> ();
	}
    }
    if (image == nullptr || image->getTexture () == nullptr) {
	sLog.out ("Particle system ", this->getId (), " has no picture layer to emit from");
	return [] (ParticleInstance&, const glm::vec3&) { return false; };
    }

    const auto texture = image->getTexture ();
    GLint bound = 0, width = 0, height = 0;
    glGetIntegerv (GL_TEXTURE_BINDING_2D, &bound);
    glBindTexture (GL_TEXTURE_2D, texture->getTextureID (0));
    glGetTexLevelParameteriv (GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv (GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    std::vector<uint8_t> data (static_cast<size_t> (width) * static_cast<size_t> (height) * 4);
    GLint alignment = 4;
    glGetIntegerv (GL_PACK_ALIGNMENT, &alignment);
    glPixelStorei (GL_PACK_ALIGNMENT, 1);
    glGetTexImage (GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data ());
    glPixelStorei (GL_PACK_ALIGNMENT, alignment);
    glBindTexture (GL_TEXTURE_2D, static_cast<GLuint> (bound));

    // the picture without the padding a power-of-two texture adds, sampled at no more than 256 points a side
    const int drawnWidth = std::min<int> (width, static_cast<int> (texture->getRealWidth ()));
    const int drawnHeight = std::min<int> (height, static_cast<int> (texture->getRealHeight ()));
    const int stride = std::max (1, (std::max (drawnWidth, drawnHeight) + 255) / 256);
    const glm::vec2 size = image->getImage ().size;
    for (int y = stride / 2; y < drawnHeight; y += stride) {
	for (int x = stride / 2; x < drawnWidth; x += stride) {
	    const uint8_t* rgba = &data[(static_cast<size_t> (y) * width + x) * 4];
	    if (rgba[3] >= 128) {
		const glm::vec2 at ((x + 0.5f) / drawnWidth - 0.5f, 0.5f - (y + 0.5f) / drawnHeight);
		pixels->push_back ({ at * size, glm::vec3 (rgba[0], rgba[1], rgba[2]) / 255.0f });
	    }
	}
    }

    // copying the picture's colour is on unless the file says otherwise
    const bool colored = emitter.flag (0x10000, 0x10000);
    const bool carried = emitter.flag (0x40000), scattered = emitter.flag (0x80000);
    const float slow = emitter.number ("speedmin", 0.1f), fast = emitter.number ("speedmax", 0.2f);
    const glm::vec3 low = authored (emitter.vector ("offsetmin", glm::vec3 (-5.0f, -5.0f, 0.0f)));
    const glm::vec3 high = authored (emitter.vector ("offsetmax", glm::vec3 (5.0f, 5.0f, 0.0f)));

    // where the layer was the frame before, for the movement its particles take on
    struct Layer {
	double time = -1.0;
	ResolvedTransform now {}, before {};
    };
    // A script may remove the picture
    return [this, pixels, id = image->getId (), colored, carried, scattered, slow, fast, low, high,
	    layer = Layer {}] (ParticleInstance& p, const glm::vec3& anchor) mutable {
	if (pixels->empty ()) {
	    return false;
	}
	if (layer.time != this->m_time) {
	    const CObject* image = this->getScene ().getObject (id);
	    if (image == nullptr) {
		return false;
	    }
	    layer.before = layer.now;
	    layer.now = image->getTransform ();
	    if (layer.time < 0.0) {
		layer.before = layer.now;
	    }
	    layer.time = this->m_time;
	}
	const auto& pixel = (*pixels)[std::uniform_int_distribution<size_t> (0, pixels->size () - 1) (this->m_rng)];
	const auto at = [&] (const ResolvedTransform& place) {
	    return this->sceneToSystem (place.origin + place.rotation * (glm::vec3 (pixel.offset, 0.0f) * place.scale));
	};
	p.position = at (layer.now) + anchor;
	if (scattered) {
	    p.position += WallpaperEngine::Maths::randomVec3 (this->m_rng, low, high);
	}
	if (carried && this->m_dtReal > 0.0f) {
	    p.velocity = (at (layer.now) - at (layer.before)) / this->m_dtReal * randomFloat (this->m_rng, slow, fast);
	}
	if (colored) {
	    p.color *= pixel.color;
	    p.initial.color = p.color;
	}
	return true;
    };
}

// ========== INITIALIZERS ==========

InitializerFunc CParticle::createFieldsInitializer (const ParticleFields& fields) {
    const int disabled = this->disabledOverrides (fields);

    if (fields.name == "hsvcolorrandom") {
	const glm::vec2 hue (fields.number ("huemin", 0.0f), fields.number ("huemax", 1.0f));
	const glm::vec2 saturation (fields.number ("saturationmin", 0.5f), fields.number ("saturationmax", 1.0f));
	const glm::vec2 value (fields.number ("valuemin", 0.5f), fields.number ("valuemax", 1.0f));
	const int steps = std::max (1, fields.integer ("huesteps", 6));
	return [this, hue, saturation, value, steps] (ParticleInstance& p) {
	    const int step = std::uniform_int_distribution<int> (0, std::max (0, steps - 1)) (this->m_rng);
	    p.color *= fromHsv (
		hue.x + (hue.y - hue.x) * static_cast<float> (step) / static_cast<float> (steps),
		randomFloat (this->m_rng, saturation.x, saturation.y), randomFloat (this->m_rng, value.x, value.y)
	    );
	    p.initial.color = p.color;
	};
    }

    if (fields.name == "colorlist") {
	auto colors = fields.vectors ("colors");
	if (colors.empty ()) {
	    colors.emplace_back (1.0f);
	}
	for (auto& color : colors) {
	    color = toHsv (color);
	}
	const glm::vec3 noise (
	    fields.number ("huenoise", 0.0f), fields.number ("saturationnoise", 0.0f),
	    fields.number ("valuenoise", 0.0f)
	);
	return [this, colors, noise] (ParticleInstance& p) {
	    glm::vec3 hsv = colors[std::uniform_int_distribution<size_t> (0, colors.size () - 1) (this->m_rng)];
	    hsv += WallpaperEngine::Maths::randomVec3 (this->m_rng, -noise, noise);
	    p.color *= fromHsv (hsv.x, std::clamp (hsv.y, 0.0f, 1.0f), std::clamp (hsv.z, 0.0f, 1.0f));
	    p.initial.color = p.color;
	};
    }

    if (fields.name == "positionoffsetrandom") {
	const glm::vec3 directions = fields.vector ("directions", glm::vec3 (1.0f, 1.0f, 0.0f));
	const glm::vec3 sign = fields.vector ("sign", glm::vec3 (0.0f));
	const float distance = fields.number ("distance", 100.0f), scale = fields.number ("scale", 0.001f);
	const float speed = fields.number ("timescale", 1.0f);
	const int octaves = fields.integer ("octaves", 6);
	return [this, directions, sign, distance, scale, speed, octaves] (ParticleInstance& p) {
	    const float time = static_cast<float> (this->m_sysTime) * speed;
	    glm::vec3 offset = directions
		* glm::vec3 (fbm (scale * p.position.x, time, octaves), fbm (time, scale * p.position.y, octaves),
			     fbm (scale * p.position.z + 57.3f, time, octaves));
	    for (int axis = 0; axis < 3; axis++) {
		if (sign[axis] != 0.0f) {
		    offset[axis] = std::copysign (offset[axis], sign[axis]);
		}
	    }
	    p.position += authored (offset) * distance;
	};
    }

    if (fields.name == "inheritcontrolpointvelocity") {
	const float low = fields.number ("min", 0.1f), high = fields.number ("max", 0.2f);
	return [this, low, high, point = fields.integer ("controlpoint", 0)] (ParticleInstance& p) {
	    if (this->m_dtReal > 0.0f) {
		const auto& cp = this->controlPoint (point);
		p.velocity += (cp.position - cp.previous) / this->m_dtReal * randomFloat (this->m_rng, low, high);
	    }
	};
    }

    if (fields.name == "mapsequencearoundcontrolpoint" || fields.name == "mapsequencebetweencontrolpoints") {
	return this->createSequenceInitializer (fields, disabled);
    }
    if (fields.name == "remapinitialvalue") {
	return this->createRemap (fields, false);
    }
    if (fields.name == "inheritinitialvaluefromevent") {
	const int value = indexOf (EVENT_VALUES, fields.text ("input", "setcolor"));
	this->m_inheritsOpacity |= inheritsOpacity (value);
	return [this, value] (ParticleInstance& p) {
	    if (const auto* event = this->eventSource (); event != nullptr) {
		this->inheritValue (p, *event, value);
		p.initial = { p.color, p.alpha, p.size, p.lifetime };
	    }
	};
    }

    return nullptr;
}

void CParticle::inheritValue (ParticleInstance& p, const ParticleInstance& from, const int value) const {
    switch (value) {
	case 0:
	    p.color = from.color;
	    break;
	case 1:
	    p.color *= from.color;
	    break;
	case 2:
	    p.alpha = from.alpha;
	    break;
	case 3:
	    p.alpha *= from.alpha;
	    break;
	case 4:
	    p.color = from.color;
	    p.alpha = from.alpha;
	    break;
	case 5:
	    p.color *= from.color;
	    p.alpha *= from.alpha;
	    break;
	case 6:
	    p.velocity = from.velocity;
	    break;
	case 7:
	    p.velocity += from.velocity;
	    break;
	case 8:
	    p.size = from.size;
	    break;
	case 9:
	    p.size *= from.size;
	    break;
	case 10:
	    p.rotation = from.rotation;
	    break;
	case 11:
	    p.rotation += from.rotation;
	    break;
	case 12:
	    p.angularVelocity = from.angularVelocity;
	    break;
	default:
	    p.angularVelocity += from.angularVelocity;
	    break;
    }
}

InitializerFunc CParticle::createSequenceInitializer (const ParticleFields& fields, const int disabled) {
    const bool around = fields.name == "mapsequencearoundcontrolpoint";
    const float count = fields.number ("count", 32.0f);
    const bool mirror = fields.text ("limitbehavior", "repeat") == "mirror";
    const bool scaled = fields.flag (around ? 1 : 16), restarts = fields.flag (around ? 2 : 32);
    const glm::vec3 bounds = fields.vector ("bounds", glm::vec3 (0.0f, 1.0f, 0.0f));

    // the next place in the sequence, from 0 to 1 within the bounds
    auto next = [this, around, count, mirror, scaled, restarts, bounds, disabled, at = 0.0f, direction = 1.0f,
		 period = this->m_periods] () mutable {
	if (restarts && period != this->m_periods) {
	    period = this->m_periods;
	    at = 0.0f;
	    direction = 1.0f;
	}
	const float places = std::max (1.0f, count * (scaled ? this->override (OverrideCount, disabled) : 1.0f));
	const float result = bounds.x + at * (bounds.y - bounds.x);
	// a line reaches both its ends, while the ends of a circle are one place
	at += direction / std::max (1.0f, around && !mirror ? places : places - 1.0f);
	if (at > 1.0f + 1e-4f || (around && !mirror && at > 1.0f - 1e-4f)) {
	    if (mirror) {
		direction = -direction;
		at = std::max (0.0f, 2.0f - at);
	    } else {
		at = around ? at - 1.0f : 0.0f;
	    }
	} else if (at < -1e-4f) {
	    direction = -direction;
	    at = -at;
	}
	return result;
    };

    if (around) {
	const glm::vec3 axis
	    = unit (authored (fields.vector ("axis", glm::vec3 (0.0f, 0.0f, 1.0f))), glm::vec3 (0, 0, 1));
	const glm::vec3 low = fields.vector ("speedmin", glm::vec3 (0.0f)),
			high = fields.vector ("speedmax", glm::vec3 (0.0f));
	return [this, next, axis, low, high, disabled,
		point = fields.integer ("controlpoint", 0)] (ParticleInstance& p) mutable {
	    const auto& cp = this->controlPoint (point);
	    const glm::vec3 normal = cp.rotation * axis;
	    const glm::vec3 right
		= unit (glm::cross (std::abs (normal.z) > 0.999f ? glm::vec3 (0, 1, 0) : glm::vec3 (0, 0, 1), normal));
	    const glm::vec3 up = glm::cross (normal, right);
	    const glm::vec3 offset = p.position - cp.position;
	    const glm::vec3 height = normal * glm::dot (offset, normal);
	    const float angle = next () * glm::two_pi<float> ();
	    const glm::vec3 out = right * std::sin (angle) - up * std::cos (angle);
	    p.position = cp.position + height + out * glm::length (offset - height);
	    // along the circle, away from it, and along its axis
	    const glm::vec3 speed = WallpaperEngine::Maths::randomVec3 (this->m_rng, low, high)
		* this->override (OverrideSpeed, disabled);
	    p.velocity += glm::cross (out, normal) * speed.x + out * speed.y + normal * speed.z;
	};
    }

    const float arc = fields.flag (8) ? fields.number ("arcamount", 0.3f) : 0.0f;
    const glm::vec3 bulge = authored (fields.vector ("arcdirection", glm::vec3 (0.0f, 1.0f, 0.0f)));
    const float shrink = fields.flag (4) ? fields.number ("sizereductionamount", 0.9f) : 0.0f;
    return [this, next, arc, bulge, shrink, from = fields.integer ("controlpointstart", 0),
	    to = fields.integer ("controlpointend", 1), narrows = fields.flag (1),
	    calms = fields.flag (2)] (ParticleInstance& p) mutable {
	const glm::vec3 start = this->controlPoint (from).position, line = this->controlPoint (to).position - start;
	const float length = std::max (glm::length (line), 1e-6f), at = next ();
	const glm::vec3 along = line / length;
	glm::vec3 offset = p.position - start;
	offset -= along * glm::dot (offset, along);
	const float edge = std::abs (at * 2.0f - 1.0f), middle = 1.0f - edge * edge;
	p.position = start + line * at + offset * (narrows ? middle : 1.0f) + bulge * (middle * length * arc);
	if (calms) {
	    p.velocity *= middle;
	}
	p.size *= 1.0f - shrink + shrink * middle;
	p.initial.size = p.size;
    };
}

std::function<void (ParticleInstance&)> CParticle::createRemap (const ParticleFields& fields, const bool operates) {
    const int input = indexOf (REMAP_VALUES, fields.text ("input", operates ? "lifetimefraction" : "maxlifetime"));
    const int output = indexOf (REMAP_VALUES, fields.text ("output", "size"));
    const int operation = indexOf (REMAP_OPERATIONS, fields.text ("operation", "multiply"));
    const int from = indexOf (REMAP_COMPONENTS, fields.text ("inputcomponent", "all"));
    const int to = indexOf (REMAP_COMPONENTS, fields.text ("outputcomponent", "all"));
    const int transform = indexOf (REMAP_TRANSFORMS, fields.text ("transformfunction", "none"));
    const float scale = fields.number ("transforminputscale", 2.0f);
    const int octaves = fields.integer ("transformoctaves", 3);
    const glm::vec3 inputLow = fields.vector ("inputrangemin", glm::vec3 (0.0f));
    const glm::vec3 inputSpan = fields.vector ("inputrangemax", glm::vec3 (1.0f)) - inputLow;
    const glm::vec3 outputLow = fields.vector ("outputrangemin", glm::vec3 (0.0f));
    const glm::vec3 outputSpan = fields.vector ("outputrangemax", glm::vec3 (1.0f)) - outputLow;
    const int in0 = fields.integer ("inputcontrolpoint0", 0), in1 = fields.integer ("inputcontrolpoint1", 1);
    const int out0 = fields.integer ("outputcontrolpoint0", 0), out1 = fields.integer ("outputcontrolpoint1", 1);

    return [=, this, clampsInput = fields.flag (1), clampsOutput = fields.flag (2)] (ParticleInstance& p) {
	// ── read, with Y up like the numbers in the file
	glm::vec3 value (0.0f);
	switch (input) {
	    case LIFETIME_FRACTION:
		value = glm::vec3 (p.getLifetimePos ());
		break;
	    case MAX_LIFETIME:
		value = glm::vec3 (p.lifetime);
		break;
	    case SIZE:
		value = glm::vec3 (p.size * 2.0f * this->worldSizeDivisor ());
		break;
	    case OPACITY:
		value = glm::vec3 (p.alpha);
		break;
	    case SPEED:
		value = glm::vec3 (glm::length (p.velocity));
		break;
	    case ROTATION:
		value = glm::vec3 (p.rotation.z);
		break;
	    case ANGULAR_SPEED:
		value = glm::vec3 (p.angularVelocity.z);
		break;
	    case DISTANCE_TO_CONTROL_POINT:
		value = glm::vec3 (glm::distance (p.position, this->controlPoint (in0).position));
		break;
	    case DISTANCE_TO_CAMERA:
		value = glm::vec3 (glm::distance (this->systemToCanvas (p.position), this->cameraPosition ()));
		break;
	    case POSITION_BETWEEN:
		{
		    const glm::vec3 start = this->controlPoint (in0).position;
		    const glm::vec3 line = this->controlPoint (in1).position - start;
		    value = glm::vec3 (glm::dot (p.position - start, line) / std::max (glm::dot (line, line), 1e-6f));
		    break;
		}
	    case RUNTIME:
	    case LAYER_TIME:
		value = glm::vec3 (g_Time);
		break;
	    case TIME_OF_DAY:
		value = glm::vec3 (g_Daytime);
		break;
	    case SYSTEM_TIME:
		value = glm::vec3 (static_cast<float> (this->m_sysTime));
		break;
	    case COLOR:
		value = p.color;
		break;
	    case POSITION:
		value = authored (p.position);
		break;
	    case VELOCITY:
		value = authored (p.velocity);
		break;
	    case CONTROL_POINT:
		value = authored (this->controlPoint (in0).position);
		break;
	    case DELTA_TO_CONTROL_POINT:
		value = authored (this->controlPoint (in0).position - p.position);
		break;
	    case DIRECTION_TO_CONTROL_POINT:
		value = authored (unit (this->controlPoint (in0).position - p.position));
		break;
	    default:
		value = this->rootSystem ()->m_place.origin;
	}

	if (input >= COLOR) {
	    switch (from) {
		case 1:
		case 2:
		case 3:
		    value = glm::vec3 (value[from - 1]);
		    break;
		case 4:
		    value = glm::vec3 (value.x + value.y + value.z);
		    break;
		case 5:
		    value = glm::vec3 ((value.x + value.y + value.z) / 3.0f);
		    break;
		case 6:
		    value = glm::vec3 (std::max ({ value.x, value.y, value.z }));
		    break;
		case 7:
		    value = glm::vec3 (std::min ({ value.x, value.y, value.z }));
		    break;
		default:
		    break;
	    }
	}

	// ── from the input range, through the wave, to the output range
	for (int axis = 0; axis < 3; axis++) {
	    float& x = value[axis];
	    x = inputSpan[axis] != 0.0f ? (x - inputLow[axis]) / inputSpan[axis] : 0.0f;
	    if (clampsInput) {
		x = std::clamp (x, 0.0f, 1.0f);
	    }
	    // noise that every axis shares would only move particles along one diagonal
	    x = transformed (
		transform, transform >= 5 && axis > 0 && output >= COLOR ? x + 17.31f * axis : x, scale, octaves
	    );
	    x = x * outputSpan[axis] + outputLow[axis];
	    if (clampsOutput) {
		x = std::clamp (x, 0.0f, 1.0f);
	    }
	}

	// ── write
	const auto change = [&] (glm::vec3 current) {
	    for (int axis = 0; axis < 3; axis++) {
		if (to == 0 || to == axis + 1) {
		    current[axis] = operate (operation, current[axis], value[axis]);
		}
	    }
	    return current;
	};
	switch (output) {
	    case MAX_LIFETIME:
		p.lifetime = std::max (operate (operation, p.lifetime, value.x), 0.001f);
		break;
	    case SIZE:
		// sizes in a file are widths, and a particle keeps half of one
		p.size = operate (
		    operation, p.size, operation == 1 ? value.x : value.x * 0.5f / this->worldSizeDivisor ()
		);
		break;
	    case OPACITY:
		p.alpha = operate (operation, p.alpha, value.x);
		break;
	    case SPEED:
		{
		    const float speed = glm::length (p.velocity);
		    if (speed > 0.0f) {
			p.velocity *= operate (operation, speed, value.x) / speed;
		    }
		    break;
		}
	    case ROTATION:
		p.rotation.z = operate (operation, p.rotation.z, value.x);
		break;
	    case ANGULAR_SPEED:
		p.angularVelocity.z = operate (operation, p.angularVelocity.z, value.x);
		break;
	    case DISTANCE_TO_CONTROL_POINT:
		{
		    const glm::vec3 center = this->controlPoint (out0).position, offset = p.position - center;
		    p.position = center + unit (offset) * operate (operation, glm::length (offset), value.x);
		    break;
		}
	    case POSITION_BETWEEN:
		{
		    const glm::vec3 start = this->controlPoint (out0).position;
		    const glm::vec3 line = this->controlPoint (out1).position - start;
		    const float at = glm::dot (p.position - start, line) / std::max (glm::dot (line, line), 1e-6f);
		    p.position += line * (operate (operation, at, value.x) - at);
		    break;
		}
	    case COLOR:
		p.color = change (p.color);
		break;
	    case POSITION:
		p.position = authored (change (authored (p.position)));
		break;
	    case VELOCITY:
		p.velocity = authored (change (authored (p.velocity)));
		break;
	    case CONTROL_POINT:
		{
		    auto& cp = this->m_controlPoints[static_cast<size_t> (std::clamp (out0, 0, 7))];
		    cp.position = authored (change (authored (cp.position)));
		    break;
		}
	    case DELTA_TO_CONTROL_POINT:
		{
		    const glm::vec3 center = this->controlPoint (out0).position;
		    p.position = center - authored (change (authored (center - p.position)));
		    break;
		}
	    case DIRECTION_TO_CONTROL_POINT:
		{
		    const glm::vec3 center = this->controlPoint (out0).position, offset = center - p.position;
		    p.position = center - unit (authored (change (authored (unit (offset))))) * glm::length (offset);
		    break;
		}
	    default:
		break;
	}
	if (!operates) {
	    p.initial = { p.color, p.alpha, p.size, p.lifetime };
	}
    };
}

// ========== OPERATORS ==========

OperatorFunc CParticle::blended (const ParticleFields& fields, OperatorFunc apply) {
    if (!fields.has ("blendinstart") && !fields.has ("blendinend") && !fields.has ("blendoutstart")
	&& !fields.has ("blendoutend")) {
	return apply;
    }
    const float inEnd = fields.number ("blendinend", 0.0f);
    const float inStart = std::min (fields.number ("blendinstart", 0.0f), inEnd - 0.0001f);
    const float outStart = fields.number ("blendoutstart", 1.0f);
    const float outEnd = std::max (fields.number ("blendoutend", 1.0f), outStart + 0.0001f);

    // what an operator may change, to go only part of the way there
    struct State {
	glm::vec3 position, velocity, rotation, angularVelocity, color;
	float alpha, size;
    };
    return [apply = std::move (apply), inStart, inEnd, outStart, outEnd, before = std::vector<State> {}] (
	       std::vector<ParticleInstance>& particles, const uint32_t count,
	       const std::vector<ControlPointData>& points, const float time, const float dt
	   ) mutable {
	before.resize (count);
	for (uint32_t i = 0; i < count; i++) {
	    const auto& p = particles[i];
	    before[i] = { p.position, p.velocity, p.rotation, p.angularVelocity, p.color, p.alpha, p.size };
	}
	apply (particles, count, points, time, dt);
	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    const float life = p.getLifetimePos ();
	    const float in = std::clamp ((life - inStart) / (inEnd - inStart), 0.0f, 1.0f);
	    const float out = std::clamp ((outEnd - life) / (outEnd - outStart), 0.0f, 1.0f);
	    const float amount = in * out;
	    const auto& was = before[i];
	    p.position = glm::mix (was.position, p.position, amount);
	    p.velocity = glm::mix (was.velocity, p.velocity, amount);
	    p.rotation = glm::mix (was.rotation, p.rotation, amount);
	    p.angularVelocity = glm::mix (was.angularVelocity, p.angularVelocity, amount);
	    p.color = glm::mix (was.color, p.color, amount);
	    p.alpha = glm::mix (was.alpha, p.alpha, amount);
	    p.size = glm::mix (was.size, p.size, amount);
	}
    };
}

OperatorFunc CParticle::createFieldsOperator (const ParticleFields& fields) {
    const int disabled = this->disabledOverrides (fields);
    const std::string& name = fields.name;

    if (name == "movementpath") {
	return this->createPathMovement (fields, disabled);
    }
    if (name == "vortex" || name == "vortex_v2") {
	return this->createVortex (fields, disabled);
    }
    if (name == "boids") {
	return this->createBoids (fields);
    }
    if (name.starts_with ("collision")) {
	return this->createCollision (fields);
    }

    if (name == "remapvalue") {
	return [remap = this->createRemap (fields, true)] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    for (uint32_t i = 0; i < count; i++) {
		remap (particles[i]);
	    }
	};
    }

    if (name == "inheritvaluefromevent") {
	const int value = indexOf (EVENT_VALUES, fields.text ("input", "setcoloropacity"));
	this->m_inheritsOpacity |= inheritsOpacity (value);
	return [this, value] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const auto* parent = this->followedParticle (p.ownerTag);
		if (parent == nullptr) {
		    continue;
		}
		this->inheritValue (p, *parent, value);
	    }
	};
    }

    if (name == "capvelocity") {
	return [most = fields.number ("maxspeed", 100.0f)] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    for (uint32_t i = 0; i < count; i++) {
		if (const float speed = glm::length (particles[i].velocity); speed > most) {
		    particles[i].velocity *= most / speed;
		}
	    }
	};
    }

    if (name == "forcepath") {
	const float start = fields.number ("start", 0.0f), end = fields.number ("end", 1.0f);
	const float push = fields.number ("strength", 10.0f) * (start <= end ? 1.0f : -1.0f);
	const float pull = fields.number ("attraction", 10.0f), damping = fields.number ("damping", 0.0f);
	return [this, start, end, push, pull, damping, radius = fields.number ("radius", 0.0f), disabled] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, const float dt
	       ) {
	    const ParticlePath* curve = this->path ();
	    if (curve == nullptr) {
		return;
	    }
	    const float speed = this->override (OverrideSpeed, disabled) * dt;
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const auto sample = curve->at (curve->nearest (p.position, start, end));
		const glm::vec3 toPath = sample.position - p.position;
		const float reach = radius > 0.0f ? 1.0f - glm::length (toPath) / radius : 1.0f;
		if (reach > 0.0f) {
		    p.velocity += (sample.tangent * push + toPath * pull - p.velocity * damping) * (reach * speed);
		}
	    }
	};
    }

    const int point = fields.integer ("controlpoint", 0);

    if (name == "controlpointattract") {
	const glm::vec3 origin = authored (fields.vector ("origin", glm::vec3 (0.0f)));
	const float scale = fields.number ("scale", 512.0f),
		    reach = std::max (fields.number ("threshold", 512.0f), 1e-3f);
	const float center = fields.number ("deletethreshold", 15.0f);
	const float lift = fields.number ("lift", 0.0f), falling = fields.number ("maxdownwardspeed", 0.0f);
	const bool ray = fields.flag (4);
	return [this, point, origin, scale, reach, center, lift, falling, ray, deletes = fields.flag (1),
		settles = fields.flag (2, 2), disabled] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, const float dt
	       ) {
	    const glm::vec3 target = (ray ? this->pointerPosition () : this->controlPoint (point).position) + origin;
	    const float speed = this->override (OverrideSpeed, disabled) * dt;
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		glm::vec3 offset = p.position - target;
		if (ray) {
		    // the pointer is a line into the canvas
		    offset.z = 0.0f;
		}
		const float distance = glm::length (offset);
		// a system's own space counts Y down, so a falling particle's Y grows
		if (ray && falling > 0.0f && p.velocity.y > falling) {
		    continue;
		}
		if (distance > 1e-6f && distance < reach) {
		    float force = (1.0f - distance / reach) * scale * speed;
		    if (settles) {
			force = std::min (force, distance);
		    }
		    p.velocity -= offset / distance * force;
		    if (ray) {
			p.velocity.y -= lift * (1.0f - distance / reach) * speed;
		    }
		}
		if (deletes) {
		    // the closest it came to the centre this frame
		    const glm::vec3 step = p.velocity * dt;
		    const float length = glm::dot (step, step);
		    const float at = length > 0.0f ? std::clamp (glm::dot (offset, step) / length, 0.0f, 1.0f) : 0.0f;
		    if (glm::length (offset - step * at) < center) {
			kill (p);
		    }
		}
	    }
	};
    }

    if (name == "maintaindistancetocontrolpoint") {
	return [this, point, distance = fields.number ("distance", 200.0f),
		strength = fields.number ("variablestrength", 0.0f)] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, const float dt
	       ) {
	    const auto& cp = this->controlPoint (point);
	    const float amount = strength == 0.0f ? 1.0f : std::clamp (strength * dt, 0.0f, 1.0f);
	    for (uint32_t i = 0; i < count; i++) {
		// it goes along with the control point, and turns with it
		const glm::vec3 offset
		    = cp.rotation * glm::transpose (cp.previousRotation) * (particles[i].position - cp.previous);
		const float length = glm::length (offset);
		particles[i].position
		    = cp.position + unit (offset, glm::vec3 (1, 0, 0)) * glm::mix (length, distance, amount);
	    }
	};
    }

    if (name == "maintaindistancebetweencontrolpoints") {
	return [this, from = fields.integer ("controlpointstart", 0), to = fields.integer ("controlpointend", 1)] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    const auto &a = this->controlPoint (from), &b = this->controlPoint (to);
	    const glm::vec3 was = b.previous - a.previous, line = b.position - a.position;
	    const float length = glm::dot (was, was);
	    if (length < 1e-8f || glm::dot (line, line) < 1e-8f) {
		return;
	    }
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const float at = glm::dot (p.position - a.previous, was) / length;
		p.position += a.position - a.previous - was * at + line * std::clamp (at, 0.0f, 1.0f);
	    }
	};
    }

    if (name == "reducemovementnearcontrolpoint") {
	const float inner = fields.number ("distanceinner", 100.0f), outer = fields.number ("distanceouter", 350.0f);
	const float strong = fields.number ("reductioninner", 100.0f), weak = fields.number ("reductionouter", 0.0f);
	return [this, point, inner, outer, strong, weak] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, const float dt
	       ) {
	    const glm::vec3 center = this->controlPoint (point).position;
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const float t = std::clamp (
		    (glm::distance (p.position, center) - inner) / std::max (outer - inner, 1e-3f), 0.0f, 1.0f
		);
		p.velocity *= 1.0f - std::clamp (glm::mix (strong, weak, t) * dt, 0.0f, 1.0f);
	    }
	};
    }

    return nullptr;
}

OperatorFunc CParticle::createPathMovement (const ParticleFields& fields, const int disabled) {
    enum { DISTANCE, PROGRESS, LIFETIME };
    enum { AUTOMATIC, STOP, REPEAT, MIRROR, DELETE, RELEASE };
    const float start = std::clamp (fields.number ("start", 0.0f), 0.0f, 1.0f);
    const float end = std::clamp (fields.number ("end", 1.0f), 0.0f, 1.0f);
    const float slow = fields.number ("speedmin", 100.0f), fast = fields.number ("speedmax", 100.0f);
    const int travel = fields.integer ("travelmode", 0), ending = fields.integer ("endbehavior", 0);
    const float laps = fields.number ("laps", 1.0f), drag = fields.number ("drag", 0.0f);
    const glm::vec3 gravity = authored (fields.vector ("gravity", glm::vec3 (0.0f)));

    return
	[this, start, end, slow, fast, travel, ending, laps, drag, gravity, additive = fields.integer ("mode", 0) == 1,
	 level = fields.flag (1) || (this->m_particle.flags & 1) != 0, disabled] (
	    std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&, float,
	    const float dt
	) {
	    const ParticlePath* curve = this->path ();
	    if (dt <= 0.0f) {
		return;
	    }
	    const float speed = this->override (OverrideSpeed, disabled);
	    const glm::vec3 pull = (level ? this->toSystemDirection (gravity) : gravity) * (speed * dt);
	    const float kept = 1.0f - std::min (drag * dt, 1.0f);
	    const float low = std::min (start, end), high = std::max (start, end), span = high - low;
	    const float forward = start <= end ? 1.0f : -1.0f;

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const bool loose = p.pathReleased || curve == nullptr;
		if (additive || loose) {
		    p.velocity += pull;
		    p.position += p.velocity * dt;
		    p.velocity *= kept;
		}
		if (loose || span <= 0.0f) {
		    continue;
		}
		if (p.pathProgress < 0.0f) {
		    p.pathProgress = curve->nearest (p.position, start, end);
		}
		if (p.pathDirection == 0.0f) {
		    p.pathDirection = forward;
		    p.pathSpeed = randomFloat (this->m_rng, slow, fast);
		}

		const int behavior = ending != AUTOMATIC ? ending : curve->closed () ? REPEAT : STOP;
		p.pathProgress = std::clamp (p.pathProgress, low, high);
		if (p.pathStart < 0.0f) {
		    p.pathStart = p.pathProgress;
		}
		float rate = p.pathSpeed * speed * (travel == DISTANCE ? 1.0f / curve->length () : 0.01f);
		if (travel == LIFETIME) {
		    const bool goesRound = behavior == REPEAT || behavior == MIRROR;
		    rate = (goesRound ? span * laps : std::abs (end - p.pathStart)) / std::max (p.lifetime, 0.001f);
		}
		const auto before = curve->at (p.pathProgress);
		float at = p.pathProgress + rate * p.pathDirection * dt;

		if (at > high || at < low) {
		    switch (behavior) {
			case REPEAT:
			    at = low + (at - low) - span * std::floor ((at - low) / span);
			    break;
			case MIRROR:
			    at = at > high ? 2.0f * high - at : 2.0f * low - at;
			    p.pathDirection = -p.pathDirection;
			    break;
			case DELETE:
			    kill (p);
			    break;
			case RELEASE:
			    p.pathReleased = true;
			    break;
			default:
			    break;
		    }
		    at = std::clamp (at, low, high);
		}
		p.pathProgress = at;
		const auto now = curve->at (at);
		if (additive) {
		    // a jump back to the start is not a movement
		    if (glm::distance (now.position, before.position)
			<= std::abs (rate) * dt * curve->length () * 1.5f + 1e-3f) {
			p.position += now.position - before.position;
		    }
		} else {
		    p.position = now.position;
		    p.velocity = now.tangent * (rate * p.pathDirection * curve->length ());
		}
	    }
	};
}

OperatorFunc CParticle::createVortex (const ParticleFields& fields, const int disabled) {
    const bool newer = fields.name == "vortex_v2";
    // Y counts down here, which turns the spin around, so the axis goes the other way on X and Z
    const glm::vec3 written = fields.vector ("axis", glm::vec3 (0.0f, 0.0f, 1.0f));
    const glm::vec3 axis = unit (glm::vec3 (-written.x, written.y, -written.z), glm::vec3 (0.0f, 0.0f, -1.0f));
    const glm::vec3 origin = authored (fields.vector ("offset", glm::vec3 (0.0f)));
    const float inner = fields.number ("speedinner", 2500.0f), outer = fields.number ("speedouter", 0.0f);
    const bool ring = newer && fields.flag (4);
    const float radius = fields.number ("ringradius", 300.0f), pull = fields.number ("ringpullforce", 10.0f);
    const float near = ring ? fields.number ("ringwidth", 50.0f) : fields.number ("distanceinner", 500.0f);
    const float far = ring ? near + fields.number ("ringpulldistance", 50.0f) : fields.number ("distanceouter", 650.0f);
    const float hold = newer && fields.flag (2) ? fields.number ("centerforce", 1.0f) : 0.0f;

    return [this, axis, origin, inner, outer, ring, radius, pull, near, far, hold, flat = fields.flag (1),
	    audio = this->audioResponse (fields), point = fields.integer ("controlpoint", 0), disabled] (
	       std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
	       float, const float dt
	   ) {
	const auto& cp = this->controlPoint (point);
	const glm::vec3 center = cp.position + origin, normal = cp.rotation * axis;
	const float speed = this->override (OverrideSpeed, disabled) * audio () * dt;
	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    // around the axis, or around the centre
	    const auto away = [&] (const glm::vec3& position) {
		const glm::vec3 offset = position - center;
		return flat ? offset - normal * glm::dot (offset, normal) : offset;
	    };
	    const glm::vec3 offset = away (p.position);
	    const float distance = glm::length (offset);
	    if (distance < 1e-4f) {
		continue;
	    }
	    const float measured = ring ? std::abs (radius - distance) : distance;
	    const float t = std::clamp ((measured - near) / std::max (far - near, 0.1f), 0.0f, 1.0f);
	    const glm::vec3 next = away (p.position + p.velocity * dt);
	    const float length = std::max (glm::length (next), 1e-4f);
	    glm::vec3 change = glm::cross (offset / distance, normal) * (glm::mix (inner, outer, t) * speed);
	    if (hold > 0.0f && dt > 0.0f) {
		change += next * ((distance / length - 1.0f) * std::min (hold, 1.0f) / dt);
	    }
	    if (ring && t < 1.0f) {
		change += next / length * std::copysign ((1.0f - t) * pull, radius - distance) * dt * length;
	    }
	    p.velocity += change;
	}
    };
}

OperatorFunc CParticle::createBoids (const ParticleFields& fields) {
    const float apart = fields.number ("separationthreshold", 20.0f), near = fields.number ("neighborthreshold", 50.0f);
    const float separation = fields.number ("separationfactor", 0.0f),
		alignment = fields.number ("alignmentfactor", 1.0f);
    const float cohesion = fields.number ("cohesionfactor", 2.0f), most = fields.number ("maxspeed", 500.0f);

    return [apart, near, separation, alignment, cohesion, most, clamps = fields.flag (1, 1), turn = 0u] (
	       std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
	       float, const float dt
	   ) mutable {
	// a large flock takes turns, and each turn counts for the frames skipped
	const uint32_t turns = count / 200 + 1;
	const float step = dt * static_cast<float> (turns);
	turn = (turn + 1) % turns;
	for (uint32_t i = turn; i < count; i += turns) {
	    auto& p = particles[i];
	    glm::vec3 push (0.0f), velocity (0.0f), position (0.0f);
	    float close = 0.0f, neighbors = 0.0f;
	    for (uint32_t j = 0; j < count; j++) {
		const auto& other = particles[j];
		const glm::vec3 offset = p.position - other.position;
		const float distance = glm::length (offset);
		if (distance < near) {
		    velocity += other.velocity;
		    position += other.position;
		    neighbors += 1.0f;
		}
		if (distance > 0.0f && distance < apart) {
		    push += offset * (apart / distance - 1.0f);
		    close += 1.0f;
		}
	    }
	    const float before = glm::length (p.velocity);
	    if (close > 0.0f) {
		p.velocity += push / close * (separation * step);
	    }
	    if (neighbors > 0.0f) {
		const glm::vec3 own = p.velocity;
		p.velocity += (velocity / neighbors - own) * std::min (alignment * step, 1.0f)
		    + (position / neighbors - p.position) * (cohesion * step);
	    }
	    if (const float speed = glm::length (p.velocity); clamps && speed > std::max (before, most)) {
		p.velocity *= most / speed;
	    }
	}
    };
}

OperatorFunc CParticle::createCollision (const ParticleFields& fields) {
    enum { BOUNCE, SLIDE, STOP, DELETE };
    static constexpr std::array<std::string_view, 4> BEHAVIORS = { "bounce", "slide", "stop", "delete" };
    const int behavior = indexOf (BEHAVIORS, fields.text ("collisionbehavior", "bounce"));
    const float bounce = fields.number ("bouncefactor", 0.5f);
    const int point = fields.flag (1) ? fields.integer ("controlpoint", 0) : -1;
    const bool settles = fields.flag (2), edges = fields.flag (4);

    // moves a particle `depth` out of what it went into, and does what the element says about its movement
    const auto hit = [behavior, bounce, settles] (ParticleInstance& p, const glm::vec3& normal, const float depth) {
	if (behavior == DELETE) {
	    kill (p);
	    return;
	}
	p.position += normal * depth;
	const float into = glm::dot (p.velocity, normal);
	if (behavior == STOP) {
	    p.velocity = glm::vec3 (0.0f);
	} else if (into < 0.0f) {
	    p.velocity -= normal * (into * (behavior == SLIDE ? 1.0f : 1.0f + bounce));
	}
	if (settles) {
	    p.angularVelocity = glm::vec3 (0.0f);
	}
    };
    const auto reach = [edges, this] (const ParticleInstance& p) {
	return edges ? p.size * this->worldSizeDivisor () * 0.5f : 0.0f;
    };

    if (fields.name == "collisionplane") {
	const glm::vec3 plane
	    = unit (authored (fields.vector ("plane", glm::vec3 (0.0f, 1.0f, 0.0f))), glm::vec3 (0, -1, 0));
	return [this, hit, reach, plane, point, distance = fields.number ("distance", -150.0f)] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    const glm::vec3 normal = point < 0 ? plane : this->controlPoint (point).rotation * plane;
	    const float level = distance + (point < 0 ? 0.0f : glm::dot (normal, this->controlPoint (point).position));
	    for (uint32_t i = 0; i < count; i++) {
		const float depth = level + reach (particles[i]) - glm::dot (particles[i].position, normal);
		if (depth > 0.0f) {
		    hit (particles[i], normal, depth);
		}
	    }
	};
    }

    if (fields.name == "collisionsphere") {
	const glm::vec3 origin = authored (fields.vector ("origin", glm::vec3 (0.0f, -150.0f, 0.0f)));
	return [this, hit, reach, origin, point, radius = fields.number ("radius", 50.0f)] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    const glm::vec3 center = point < 0 ? origin : this->controlPoint (point).position;
	    for (uint32_t i = 0; i < count; i++) {
		const glm::vec3 offset = particles[i].position - center;
		const float depth = radius + reach (particles[i]) - glm::length (offset);
		if (depth > 0.0f) {
		    hit (particles[i], unit (offset, glm::vec3 (0.0f, -1.0f, 0.0f)), depth);
		}
	    }
	};
    }

    if (fields.name == "collisionquad") {
	const glm::vec3 origin = authored (fields.vector ("origin", glm::vec3 (0.0f, -150.0f, 0.0f)));
	const glm::vec3 plane
	    = unit (authored (fields.vector ("plane", glm::vec3 (0.0f, 1.0f, 0.0f))), glm::vec3 (0, -1, 0));
	const glm::vec3 forward = authored (fields.vector ("forward", glm::vec3 (0.0f, 0.0f, 1.0f)));
	const glm::vec3 size = fields.vector ("size", glm::vec3 (200.0f, 200.0f, 0.0f)) * 0.5f;
	return [this, hit, reach, origin, plane, forward, size, point] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, const float dt
	       ) {
	    const glm::mat3 turned = point < 0 ? glm::mat3 (1.0f) : this->controlPoint (point).rotation;
	    const glm::vec3 center = point < 0 ? origin : this->controlPoint (point).position, normal = turned * plane;
	    const glm::vec3 side = unit (glm::cross (normal, turned * forward), glm::vec3 (1.0f, 0.0f, 0.0f));
	    const glm::vec3 deep = glm::cross (side, normal);
	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		const glm::vec3 offset = p.position - center;
		const float room = reach (p), height = glm::dot (offset, normal),
			    rising = glm::dot (p.velocity, normal);
		// only those that came through it from the front this frame
		if (height < room && height - rising * dt * 1.5f >= -1e-2f && rising <= 0.0f
		    && std::abs (glm::dot (offset, side)) <= size.x + room
		    && std::abs (glm::dot (offset, deep)) <= size.y + room) {
		    hit (p, normal, room - height);
		}
	    }
	};
    }

    if (fields.name == "collisionbounds") {
	return [this, hit, reach] (
		   std::vector<ParticleInstance>& particles, const uint32_t count, const std::vector<ControlPointData>&,
		   float, float
	       ) {
	    const float width = static_cast<float> (this->getScene ().getWidth ()) * 0.5f;
	    const float height = static_cast<float> (this->getScene ().getHeight ()) * 0.5f;
	    const glm::vec3 scale = this->rootSystem ()->m_place.scale;
	    const float unitSize = std::max (std::sqrt (std::abs (scale.x * scale.y)), 1e-6f);
	    static constexpr glm::vec3 SIDES[] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 } };
	    std::array<glm::vec3, 4> normals;
	    for (int side = 0; side < 4; side++) {
		normals[side] = unit (this->toSystemDirection (SIDES[side]));
	    }
	    for (uint32_t i = 0; i < count; i++) {
		for (int side = 0; side < 4; side++) {
		    const glm::vec3 at = this->systemToCanvas (particles[i].position);
		    const float depth
			= reach (particles[i]) - (glm::dot (at, SIDES[side]) + (side < 2 ? width : height)) / unitSize;
		    if (depth > 0.0f) {
			hit (particles[i], normals[side], depth);
		    }
		}
	    }
	};
    }

    return nullptr;
}
