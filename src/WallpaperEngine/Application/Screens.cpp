#include "Screens.h"

#include <algorithm>
#include <ranges>

#include "WallpaperEngine/Application/Config.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Render/LoadQuality.h"
#include "WallpaperEngine/Render/MipResidency.h"
#include "WallpaperEngine/Render/StillPicture.h"
#include "WallpaperEngine/Render/Wallpapers/CVideo.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Application;
using Scaling = WallpaperEngine::Render::WallpaperState::TextureUVsScaling;

namespace {
constexpr const char* SPAN_PREFIX = "span:";

const char* scalingName (const Scaling scaling) {
    switch (scaling) {
	case Scaling::StretchUVs:
	    return "stretch";
	case Scaling::ZoomFitUVs:
	    return "fit";
	case Scaling::ZoomFillUVs:
	    return "fill";
	default:
	    return "default";
    }
}

Scaling scalingFromName (const std::string& name) {
    for (const auto scaling : { Scaling::StretchUVs, Scaling::ZoomFitUVs, Scaling::ZoomFillUVs }) {
	if (name == scalingName (scaling)) {
	    return scaling;
	}
    }

    return Scaling::DefaultUVs;
}

const char* clampName (const TextureFlags clamp) {
    return clamp == TextureFlags_ClampUVs ? "clamp" : clamp == TextureFlags_ClampUVsBorder ? "border" : "repeat";
}

TextureFlags clampFromName (const std::string& name) {
    return name == "clamp" ? TextureFlags_ClampUVs
	: name == "border" ? TextureFlags_ClampUVsBorder
			   : TextureFlags_NoFlags;
}

nlohmann::json ccToJson (const glm::vec4& cc) { return { cc.x, cc.y, cc.z, cc.w }; }

glm::vec4 ccFromJson (const nlohmann::json& cc) {
    return { cc[0].get<float> (), cc[1].get<float> (), cc[2].get<float> (), cc[3].get<float> () };
}

/** The settings a restart keeps on top of the show's own args, because a set-* command may be newer */
nlohmann::json playback (const Look& look) {
    return { { "volume", look.volume },
	     { "speed", look.run.speed },
	     { "mouse", look.run.mouse },
	     { "parallax", look.run.parallax },
	     { "particles", look.build.particles },
	     { "audio_processing", look.run.audioProcessing },
	     { "cc", ccToJson (look.cc) },
	     { "fit", Api::toJson (look.fit) } };
}

void applyPlayback (Look& look, const nlohmann::json& saved) {
    look.volume = std::clamp (saved.value ("volume", look.volume), 0, 128);
    look.setSpeed (saved.value ("speed", look.run.speed));
    look.run.mouse = saved.value ("mouse", look.run.mouse);
    look.run.parallax = saved.value ("parallax", look.run.parallax);
    look.build.particles = saved.value ("particles", look.build.particles);
    look.run.audioProcessing = saved.value ("audio_processing", look.run.audioProcessing);

    if (saved.contains ("cc") && saved["cc"].is_array () && saved["cc"].size () == 4) {
	look.setColorCorrection (ccFromJson (saved["cc"]));
    }

    if (saved.contains ("fit")) {
	look.fit = Api::fitFromJson (saved["fit"]);
    }
}
} // namespace

bool Look::Build::operator== (const Build& other) const {
    return this->path == other.path && this->scaling == other.scaling && this->clamp == other.clamp
	&& this->nearest == other.nearest && this->properties == other.properties
	&& this->quality.ssfactor == other.quality.ssfactor
	&& this->quality.clampComposites == other.quality.clampComposites
	&& this->quality.texcomp == other.quality.texcomp && this->quality.texdetail == other.quality.texdetail
	&& this->skipEffects == other.skipEffects && this->particles == other.particles;
}

uint32_t Look::Build::textureFlags () const {
    return this->clamp | (this->nearest ? TextureFlags_NoInterpolation : TextureFlags_NoFlags);
}

void Look::setSpeed (const float speed) { this->run.speed = std::clamp (speed, 0.0f, 20.0f); }

void Look::setColorCorrection (const glm::vec4& cc) {
    this->cc = { std::clamp (cc.x, 0.0f, 4.0f), std::clamp (cc.y, 0.0f, 4.0f), std::clamp (cc.z, 0.0f, 4.0f),
		 std::clamp (cc.w, -6.4f, 6.4f) };
}

uint32_t Look::emptyPixel () const {
    return this->color.has_value () ? Render::corrected (*this->color, this->cc) : 0xFF000000;
}

Look Look::shown (const Look& launch, const std::filesystem::path& path, const nlohmann::json& args) {
    Look next = launch;
    next.build.path = path;
    next.build.properties.clear ();
    next.build.quality = {};
    next.build.skipEffects = args.value ("skip_effects", std::vector<int> {});
    next.run.skipObjects = args.value ("skip_objects", std::vector<int> {});
    next.run.mouse = args.value ("mouse", launch.run.mouse);
    next.run.parallax = args.value ("parallax", launch.run.parallax);
    next.build.particles = args.value ("particles", launch.build.particles);
    next.run.audioProcessing = args.value ("audio_processing", launch.run.audioProcessing);
    next.volume = args.value ("volume", launch.volume);
    next.fit = args.contains ("fit") ? Api::fitFromJson (args["fit"]) : Api::Fit {};

    if (args.contains ("speed")) {
	next.setSpeed (args["speed"].get<float> ());
    }

    if (args.contains ("cc")) {
	next.setColorCorrection (ccFromJson (args["cc"]));
    }

    if (args.contains ("scaling")) {
	next.build.scaling = scalingFromName (args["scaling"].get<std::string> ());

	if (next.build.scaling == Scaling::ZoomFitUVs) {
	    // bars, not the wallpaper's edge stretched over them
	    next.build.clamp = TextureFlags_ClampUVsBorder;
	}
    }

    if (args.contains ("padding_color")) {
	next.padding = Api::colorFromHex (args["padding_color"].get<std::string> ()).value_or (launch.padding);
	// the other clamps leave nothing empty
	next.build.clamp = TextureFlags_ClampUVsBorder;
    }

    if (args.contains ("clamp")) {
	next.build.clamp = clampFromName (args["clamp"].get<std::string> ());
    }

    if (args.contains ("filter")) {
	next.build.nearest = args["filter"] == "nearest";
    }

    next.color = args.contains ("color") ? Api::colorFromHex (args["color"].get<std::string> ()) : std::nullopt;

    if (args.contains ("properties")) {
	for (const auto& [key, value] : args["properties"].items ()) {
	    next.build.properties[key] = value.is_string () ? value.get<std::string> () : value.dump ();
	}
    }

    const auto factor = [&args] (const char* key) -> std::optional<float> {
	if (!args.contains (key)) {
	    return std::nullopt;
	}

	return static_cast<float> (std::clamp (args[key].get<double> (), 0.0, 4.0));
    };
    next.build.quality.ssfactor = factor ("ssfactor");
    next.build.quality.clampComposites = factor ("clampcomposites");
    next.build.quality.texcomp = args.contains ("texcomp") ? (args["texcomp"].get<bool> () ? "1" : "0") : "";
    next.build.quality.texdetail = args.value ("texdetail", "");

    const bool file = args.contains ("path");
    next.show = { .id = file ? "" : path.filename ().string (),
		  .path = file ? path.string () : "",
		  .uiId = args.value ("ui_id", ""),
		  .args = args };
    next.show.args.erase ("screens");
    // how it came on is over by the time it is saved
    next.show.args.erase ("transition");
    return next;
}

LoadedWallpaper::LoadedWallpaper () = default;
LoadedWallpaper::~LoadedWallpaper () = default;

HeldFrame::HeldFrame (const glm::ivec2& size) : m_size (size) {
    glGenTextures (1, &this->m_texture);
    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, this->m_size.x, this->m_size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    // it is drawn pixel for pixel; with GL_LINEAR a lookup that is slightly off mixes in the pixels around it
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers (1, &this->m_framebuffer);
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_framebuffer);
    glFramebufferTexture2D (GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_texture, 0);
}

HeldFrame::HeldFrame (const glm::ivec4& viewport, const GLuint framebuffer) :
    HeldFrame (glm::ivec2 { viewport.z, viewport.w }) {
    glBindFramebuffer (GL_READ_FRAMEBUFFER, framebuffer);
    glDisable (GL_SCISSOR_TEST);
    glBlitFramebuffer (
	viewport.x, viewport.y, viewport.x + viewport.z, viewport.y + viewport.w, 0, 0, this->m_size.x, this->m_size.y,
	GL_COLOR_BUFFER_BIT, GL_NEAREST
    );
    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
}

HeldFrame::HeldFrame (const glm::ivec2& size, const std::span<const uint32_t> pixels) : HeldFrame (size) {
    // OpenGL's first row is the bottom one
    std::vector<uint32_t> rows;
    rows.reserve (pixels.size ());

    for (int y = size.y - 1; y >= 0; y--) {
	const auto row = pixels.subspan (static_cast<size_t> (y) * size.x, size.x);
	rows.insert (rows.end (), row.begin (), row.end ());
    }

    glBindTexture (GL_TEXTURE_2D, this->m_texture);
    glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, size.x, size.y, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, rows.data ());
}

HeldFrame::~HeldFrame () {
    glDeleteFramebuffers (1, &this->m_framebuffer);
    glDeleteTextures (1, &this->m_texture);
}

void HeldFrame::draw (const glm::ivec4& viewport, const GLuint framebuffer) const {
    glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_framebuffer);
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, framebuffer);
    glDisable (GL_SCISSOR_TEST);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlitFramebuffer (
	0, 0, this->m_size.x, this->m_size.y, viewport.x, viewport.y, viewport.x + viewport.z, viewport.y + viewport.w,
	GL_COLOR_BUFFER_BIT, this->m_size == glm::ivec2 { viewport.z, viewport.w } ? GL_NEAREST : GL_LINEAR
    );
    glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
}

Screens::Screens (ApplicationContext& context) : m_context (context) {
    const auto& settings = context.settings;
    const auto& general = settings.general;

    Look launch;
    launch.build.scaling = settings.render.window.scalingMode;
    launch.build.clamp = settings.render.window.clamp;
    launch.build.nearest = settings.render.window.nearest;
    launch.padding = settings.render.window.padding;
    launch.build.properties = general.properties;
    launch.build.quality = settings.render.quality;
    launch.build.skipEffects = settings.render.debug.skipEffects;
    launch.build.particles = !general.disableParticles;
    launch.run.skipObjects = settings.render.debug.skipObjects;
    launch.run.mouse = settings.mouse.enabled;
    launch.run.parallax = !settings.mouse.disableparallax;
    launch.run.audioProcessing = settings.audio.audioprocessing;
    launch.volume = settings.audio.volume;
    launch.setSpeed (Config::get ().timescale.value);
    launch.setColorCorrection (Config::get ().cc.value);
    this->m_launch = launch;

    if (general.everyScreen) {
	this->m_launch.color = Api::colorFromHex (general.defaultBackground.string ());
	this->m_launch.build.path = this->m_launch.color.has_value () ? "" : general.defaultBackground;
    }

    const auto add = [&] (
			 const std::string& name, std::vector<std::string> outputs, const bool span,
			 const std::filesystem::path& path
		     ) -> Screen& {
	auto& screen = this->m_screens[name];
	const auto& background = path.empty () ? general.defaultBackground : path;
	screen.outputs = std::move (outputs);
	screen.span = span;
	screen.launch = launch;
	screen.launch.color = Api::colorFromHex (background.string ());
	screen.launch.build.path = screen.launch.color.has_value () ? "" : background;
	return screen;
    };

    if (settings.render.mode == ApplicationContext::NORMAL_WINDOW
	|| settings.render.mode == ApplicationContext::EXPLICIT_WINDOW) {
	add ("default", { "default" }, false, "");
    } else if (!general.everyScreen) {
	for (const auto& [name, path] : general.screenBackgrounds) {
	    // the placeholder of a span group, added below
	    if (name.starts_with (SPAN_PREFIX)) {
		continue;
	    }

	    auto& launched = add (name, { name }, false, path).launch;
	    auto& build = launched.build;

	    if (const auto it = general.screenScalings.find (name); it != general.screenScalings.end ()) {
		build.scaling = it->second;
	    }

	    if (const auto it = general.screenClamps.find (name); it != general.screenClamps.end ()) {
		build.clamp = it->second;
	    }

	    if (const auto it = general.screenNearest.find (name); it != general.screenNearest.end ()) {
		build.nearest = it->second;
	    }

	    if (const auto it = general.screenPaddings.find (name); it != general.screenPaddings.end ()) {
		launched.padding = it->second;
	    }
	}

	for (const auto& group : general.spanGroups) {
	    if (group.screens.empty ()) {
		continue;
	    }

	    auto& launched = add (SPAN_PREFIX + group.screens.front (), group.screens, true, group.background).launch;
	    launched.build.scaling = group.scaling;
	    launched.build.clamp = group.clamp;
	    launched.build.nearest = group.nearest;
	    launched.padding = group.padding;
	}
    }

    for (auto& screen : this->m_screens | std::views::values) {
	screen.look = screen.launch;
    }
}

const Screens::Screen& Screens::first () const {
    const auto it
	= std::ranges::find_if (this->m_screens, [] (const auto& entry) -> bool { return !entry.second.span; });
    return it != this->m_screens.end () ? it->second : this->m_screens.begin ()->second;
}

bool Screens::add (const std::string& name, const bool byShow) {
    const auto [it, added] = this->m_screens.try_emplace (name);

    if (added) {
	it->second.outputs = { name };
	it->second.added = byShow;
	it->second.launch = it->second.look = this->m_launch;
    }

    return added;
}

bool Screens::plugged (const Screen& screen) const {
    return !this->m_outputs.has_value () || std::ranges::any_of (screen.outputs, [this] (const std::string& output) {
	return this->m_outputs->contains (output);
    });
}

std::expected<std::vector<std::string>, std::string>
Screens::select (const nlohmann::json& args, const bool unknown) const {
    if (!args.contains ("screens")) {
	return this->m_screens | std::views::keys | std::ranges::to<std::vector<std::string>> ();
    }

    auto names = args["screens"].get<std::vector<std::string>> ();

    size_t missing = 0;

    for (const auto& name : names) {
	const auto it = this->m_screens.find (name);

	if (unknown && it == this->m_screens.end () && !name.starts_with (SPAN_PREFIX)) {
	    missing++;
	} else if (it == this->m_screens.end () || it->second.span) {
	    std::string known;

	    for (const auto& [other, screen] : this->m_screens) {
		if (!screen.span) {
		    known += (known.empty () ? "" : ", ") + other;
		}
	    }

	    return std::unexpected ("unknown screen: " + name + " (the engine has " + known + ")");
	}
    }

    if (this->m_screens.size () + missing > MAX_SCREENS) {
	return std::unexpected ("the engine has " + std::to_string (MAX_SCREENS) + " screens at most");
    }

    return names;
}

const Screens::Screen* Screens::onOutput (const std::string& output) const {
    for (const auto& screen : this->m_screens | std::views::values) {
	if (std::ranges::contains (screen.outputs, output)) {
	    return &screen;
	}
    }

    return nullptr;
}

Screens::Screen* Screens::onOutput (const std::string& output) {
    return const_cast<Screen*> (std::as_const (*this).onOutput (output));
}

std::vector<LoadedWallpaper*> Screens::loaded () const {
    std::vector<LoadedWallpaper*> result;

    for (const auto& screen : this->m_screens | std::views::values) {
	if (screen.loaded != nullptr && !std::ranges::contains (result, screen.loaded.get ())) {
	    result.push_back (screen.loaded.get ());
	}
    }

    return result;
}

std::expected<void, std::string>
Screens::change (const Looks& looks, const bool reload, const Loader& load, const Waiting& waiting) {
    const auto next = [&looks] (const std::string& name, const Screen& screen) -> const Look& {
	const auto it = looks.find (name);
	return it != looks.end () ? it->second : screen.look;
    };
    const auto sameWallpaper
	= [] (const Look& a, const Look& b) -> bool { return a.build == b.build && a.run == b.run; };
    // whether every screen sharing this one's wallpaper still agrees on it, so it can change while it runs
    const auto keeps = [&] (const Screen& screen, const Look& look) -> bool {
	return look.build == screen.look.build && std::ranges::all_of (this->m_screens, [&] (const auto& entry) {
		   return entry.second.loaded != screen.loaded
		       || sameWallpaper (next (entry.first, entry.second), look);
	       });
    };

    std::map<std::string, std::shared_ptr<LoadedWallpaper>> wallpapers;
    // one that already shows, or is about to show, exactly this
    const auto shared = [&] (const Screen& screen, const Look& look) -> std::shared_ptr<LoadedWallpaper> {
	for (const auto& [name, other] : this->m_screens) {
	    if (screen.span || other.span || !sameWallpaper (next (name, other), look)) {
		continue;
	    }

	    if (const auto it = wallpapers.find (name); it != wallpapers.end ()) {
		return it->second;
	    }

	    if (!looks.contains (name) && other.loaded != nullptr) {
		return other.loaded;
	    }
	}

	return nullptr;
    };

    try {
	for (const auto& [name, look] : looks) {
	    const auto& screen = this->m_screens.at (name);

	    const bool kept = !reload && screen.loaded != nullptr && keeps (screen, look);

	    if (look.build.path.empty () || this->m_released || (!reload && screen.loaded == nullptr)
		|| (!kept && !this->plugged (screen))) {
		continue;
	    }

	    auto wallpaper = kept ? screen.loaded : shared (screen, look);

	    if (wallpaper == nullptr) {
		static uint32_t s_lastId = 0;
		const Scope scope (this->m_context, look, this->m_recorder);
		wallpaper = load (look, screen);
		wallpaper->id = ++s_lastId;
	    }

	    wallpapers.emplace (name, std::move (wallpaper));
	}

	Looks blank;

	for (const auto& [name, loaded] : wallpapers) {
	    const auto& screen = this->m_screens.at (name);

	    if (loaded->wallpaper != nullptr && !loaded->wallpaper->hasPicture ()
		&& (screen.loaded != nullptr || screen.look.color.has_value ())) {
		blank.emplace (name, looks.at (name));
	    }
	}

	if (waiting && !blank.empty ()) {
	    waiting (blank);
	}
    } catch (const std::exception& e) {
	return std::unexpected (e.what ());
    }

    for (const auto& [name, look] : looks) {
	auto& screen = this->m_screens.at (name);
	const auto it = wallpapers.find (name);
	auto wallpaper = it != wallpapers.end () ? it->second : nullptr;

	if (wallpaper != screen.loaded || look.build.path.empty () || look.fit != screen.look.fit
	    || look.cc != screen.look.cc || look.padding != screen.look.padding) {
	    screen.held.clear ();

	    if (screen.change != nullptr) {
		screen.change->to.clear ();
	    }
	}

	if (wallpaper != nullptr) {
	    screen.title = wallpaper->project->title;
	} else if (look.build.path.empty () || look.build.path != screen.look.build.path) {
	    // one that waits for its output has no title before it is loaded
	    screen.title = look.color.has_value () ? Api::colorToHex (*look.color) : "";
	}

	if (reload || wallpaper != screen.loaded || look.color != screen.look.color) {
	    screen.change.reset ();
	}

	if (wallpaper != screen.loaded) {
	    screen.loaded = std::move (wallpaper);
	    screen.lastFrame = 0;
	}

	screen.look = look;
    }

    this->sync ();
    return {};
}

Screens::Changes Screens::prepare (
    const Looks& looks, const Transition& transition, const Render::Drivers::Output::Output& output,
    const GLuint framebuffer
) {
    Changes result;

    for (const auto& name : looks | std::views::keys) {
	auto& change = *(result[name] = std::make_unique<Change> (transition));

	for (const auto& [outputName, viewport] : output.getViewports ()) {
	    if (!std::ranges::contains (this->m_screens.at (name).outputs, outputName)) {
		continue;
	    }

	    // nothing of it is on the screen yet, see OutputViewport::waitsForPicture
	    if (!viewport->covered ()) {
		continue;
	    }

	    viewport->makeCurrent ();

	    // one that can't be drawn again has nothing to go on from, and the show is a cut
	    if (this->m_stills.has && this->m_stills.has (outputName)) {
		(void)this->still (change.from, *viewport);
		continue;
	    }

	    // once more into a buffer that is not shown before the next frame overwrites it
	    this->draw (*viewport, output.renderVFlip (), framebuffer);
	    change.from.try_emplace (outputName, viewport->viewport, framebuffer);
	}
    }

    return result;
}

const HeldFrame*
Screens::still (std::map<std::string, HeldFrame>& frames, const Render::Drivers::Output::OutputViewport& output) const {
    if (const auto it = frames.find (output.name); it != frames.end ()) {
	return &it->second;
    }

    try {
	const glm::ivec2 size { output.viewport.z, output.viewport.w };
	return &frames.try_emplace (output.name, size, this->m_stills.draw (output)).first->second;
    } catch (const std::exception& e) {
	sLog.error ("No transition on ", output.name, ": ", e.what ());
	return nullptr;
    }
}

void Screens::begin (Changes changes) {
    for (auto& [name, change] : changes) {
	// such as an unplugged screen
	if (change->from.empty ()) {
	    continue;
	}

	auto& screen = this->m_screens.at (name);
	screen.held.clear ();
	screen.change = std::move (change);
    }
}

void Screens::unload () {
    this->m_released = true;

    for (auto& screen : this->m_screens | std::views::values) {
	screen.held.clear ();
	screen.change.reset ();
	screen.loaded.reset ();
    }
}

std::expected<void, std::string> Screens::reload (const Loader& load) {
    this->m_released = false;
    std::expected<void, std::string> result;

    for (const auto& [name, screen] : this->m_screens) {
	if (const auto changed = this->change ({ { name, screen.look } }, true, load); !changed && result) {
	    result = changed;
	}
    }

    return result;
}

void Screens::setPaused (const std::vector<std::string>& names, const bool paused) {
    for (const auto& name : names) {
	auto& screen = this->m_screens.at (name);
	screen.paused = paused;

	if (!paused) {
	    screen.held.clear ();
	}
    }

    this->sync ();
}

bool Screens::allPaused () const { return std::ranges::all_of (this->m_screens | std::views::values, &Screen::paused); }

void Screens::setSuspended (const bool suspended) {
    this->m_suspended = suspended;
    this->sync ();
}

void Screens::setFrozen (const bool frozen) {
    this->m_frozen = frozen;
    this->sync ();
}

void Screens::setOutputs (std::set<std::string> outputs) {
    this->m_outputs = std::move (outputs);

    // one that is unplugged halfway comes back with only the new wallpaper on it
    for (auto& screen : this->m_screens | std::views::values) {
	if (screen.change == nullptr) {
	    continue;
	}

	for (auto* frames : { &screen.change->from, &screen.change->to }) {
	    std::erase_if (*frames, [this] (const auto& frame) { return !this->m_outputs->contains (frame.first); });
	}

	if (screen.change->from.empty ()) {
	    screen.change.reset ();
	}
    }

    this->sync ();
}

void Screens::sync () {
    bool mouse = false;
    bool audioProcessing = false;

    for (const auto& screen : this->m_screens | std::views::values) {
	mouse = mouse || screen.look.run.mouse;
	audioProcessing = audioProcessing || screen.look.run.audioProcessing;
    }

    // outside a Scope only the input and audio drivers read these, on behalf of every screen
    this->m_context.settings.mouse.enabled = mouse;
    this->m_context.settings.audio.audioprocessing = audioProcessing;

    for (const auto* loaded : this->loaded ()) {
	// at launch the projects are read before there is an output to build on
	if (loaded->wallpaper == nullptr) {
	    continue;
	}

	std::vector<const Screen*> sharing;
	std::set<std::string> playing;
	int volume = 0;

	for (const auto& screen : this->m_screens | std::views::values) {
	    if (screen.loaded.get () != loaded) {
		continue;
	    }

	    sharing.push_back (&screen);

	    if (!screen.paused) {
		playing.insert (screen.outputs.begin (), screen.outputs.end ());
		volume = std::max (volume, screen.look.volume);
	    }
	}

	const bool paused = playing.empty ();
	auto& wallpaper = *loaded->wallpaper;

	if (paused) {
	    volume
		= std::ranges::max (sharing | std::views::transform ([] (const Screen* s) { return s->look.volume; }));
	}

	// one plugged-in, playing screen of a shared wallpaper sets its pace; the others present its frames
	std::erase_if (playing, [this] (const std::string& output) {
	    return this->m_outputs.has_value () && !this->m_outputs->contains (output);
	});

	if (sharing.size () < 2 || playing.empty ()) {
	    wallpaper.setMirrorOwner ("");
	} else if (!playing.contains (wallpaper.getMirrorOwner ())) {
	    wallpaper.setMirrorOwner (*playing.begin ());
	    sLog.out (sharing.size (), " screens share one wallpaper, drawn at the pace of ", *playing.begin ());
	}

	const float speed = sharing.front ()->look.run.speed;
	const bool stopped = this->m_suspended || this->m_frozen || paused || speed == 0.0f;

	if (stopped != wallpaper.isPaused ()) {
	    wallpaper.setPause (stopped);
	}

	if (speed > 0.0f && speed != wallpaper.getPlaybackSpeed ()) {
	    wallpaper.setPlaybackSpeed (speed);
	}

	if (volume != wallpaper.getAudioVolume ()) {
	    wallpaper.setAudioVolume (volume);
	}
    }
}

/**
 * Mesa keeps the memory of what was freed, over 100 MB after a video, until something else is freed a while later.
 * With only a paused or simple wallpaper left nothing ever is.
 */
static void sweepFreedMemory () {
    GLuint texture = GL_NONE;
    glGenTextures (1, &texture);
    glBindTexture (GL_TEXTURE_2D, texture);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 1024, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glDeleteTextures (1, &texture);
}

void Screens::tick (const float renderTime) {
    const float seconds = renderTime - this->m_lastTick.value_or (renderTime);
    this->m_lastTick = renderTime;
    bool drawing = false;

    for (const auto* loaded : this->loaded ()) {
	if (loaded->wallpaper != nullptr) {
	    loaded->wallpaper->tick (seconds);
	    drawing = true;
	}
    }

    this->m_sinceSweep += seconds;
    if (drawing && this->m_sinceSweep >= 3.0f) {
	this->m_sinceSweep = 0.0f;
	sweepFreedMemory ();
    }

    // nothing is drawn while suspended, so a transition waits too
    for (const auto& screen : this->m_screens | std::views::values) {
	if (screen.change != nullptr && !this->m_suspended) {
	    screen.change->clock.tick (seconds);
	}
    }
}

bool Screens::draw (const Render::Drivers::Output::OutputViewport& output, const bool vflip, const GLuint framebuffer) {
    auto* screen = this->onOutput (output.name);

    if (screen != nullptr && screen->paused) {
	if (const auto held = screen->held.find (output.name); held != screen->held.end ()) {
	    held->second.draw (output.viewport, framebuffer);
	    return true;
	}
    }

    bool picture = true;

    if (screen != nullptr && screen->loaded != nullptr && screen->loaded->wallpaper != nullptr) {
	auto& wallpaper = *screen->loaded->wallpaper;
	const auto& look = screen->look;
	const Scope scope (this->m_context, look, this->m_recorder);
	wallpaper.setFit ({ .zoom = look.fit.zoom, .panX = look.fit.panX, .panY = look.fit.panY });
	wallpaper.setColorCorrection (look.cc);
	wallpaper.setPadding (look.padding);
	wallpaper.setDestinationFramebuffer (framebuffer);
	wallpaper.render (output.viewport, vflip, output.globalPosition, output.logicalSize, output.name);
	// one that only presents a shared wallpaper can come before the screen that draws it
	picture = wallpaper.getFramesDrawn () > 0 && wallpaper.hasPicture ();

	if (const auto drawn = wallpaper.getFramesDrawn (); drawn != screen->lastFrame) {
	    screen->lastFrame = drawn;
	    screen->frames++;
	}
    } else if (
	const auto* to
	= screen != nullptr && screen->change != nullptr ? this->still (screen->change->to, output) : nullptr;
	to != nullptr
    ) {
	to->draw (output.viewport, framebuffer);
    } else {
	glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
	glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GLfloat previousClearColor[4];
	glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
	const uint32_t pixel = screen != nullptr ? screen->look.emptyPixel () : 0xFF000000;
	const auto channel = [pixel] (const int shift) { return static_cast<float> (pixel >> shift & 0xFF) / 255.0f; };
	glClearColor (channel (16), channel (8), channel (0), 1.0f);
	glEnable (GL_SCISSOR_TEST);
	glScissor (output.viewport.x, output.viewport.y, output.viewport.z, output.viewport.w);
	glClear (GL_COLOR_BUFFER_BIT);
	glDisable (GL_SCISSOR_TEST);
	glClearColor (previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]);
    }

    if (screen != nullptr && screen->change != nullptr) {
	auto& change = *screen->change;
	change.clock.drawn (picture);

	if (change.clock.done ()) {
	    change.from.erase (output.name);
	} else if (const auto from = change.from.find (output.name); from != change.from.end ()) {
	    change.pass.draw (from->second.texture (), output.viewport, vflip, framebuffer, change.clock.progress ());
	}

	if (change.from.empty ()) {
	    screen->change.reset ();
	}

	// what comes after the last frame may not need OpenGL, and then none of it may be left
	return true;
    }

    if (screen != nullptr && screen->paused && picture) {
	screen->held.try_emplace (output.name, output.viewport, framebuffer);
    }

    return picture;
}

bool Screens::needsFrame (const std::string& output) const {
    const auto* screen = this->onOutput (output);
    return screen == nullptr || !screen->paused || !screen->held.contains (output);
}

bool Screens::willRender (const std::string& output) const {
    const auto* screen = this->onOutput (output);

    if (screen == nullptr || screen->loaded == nullptr || !this->needsFrame (output)) {
	return false;
    }

    return screen->loaded->wallpaper != nullptr ? screen->loaded->wallpaper->sceneRenderPending (output)
						: screen->change != nullptr;
}

bool Screens::anyTransition () const {
    return std::ranges::any_of (this->m_screens | std::views::values, [] (const Screen& screen) -> bool {
	return screen.change != nullptr;
    });
}

bool Screens::allHeld (const std::map<std::string, Render::Drivers::Output::OutputViewport*>& outputs) const {
    return !outputs.empty () && std::ranges::none_of (outputs | std::views::keys, [this] (const auto& output) {
	return this->needsFrame (output);
    });
}

nlohmann::json Screens::status () const {
    nlohmann::json result = nlohmann::json::object ();

    for (const auto& [name, screen] : this->m_screens) {
	if (screen.span) {
	    continue;
	}

	const auto& look = screen.look;
	auto& entry = result[name];
	entry = playback (look);
	entry["path"] = look.build.path.string ();
	entry["id"] = look.show.id.empty () ? look.build.path.filename ().string () : look.show.id;
	entry["ui_id"] = look.show.uiId;
	entry["title"] = screen.title;
	entry["paused"] = screen.paused;
	entry["scaling"] = scalingName (look.build.scaling);
	entry["clamp"] = clampName (look.build.clamp);
	entry["filter"] = look.build.nearest ? "nearest" : "linear";
	entry["padding_color"] = Api::colorToHex (look.padding);
	entry["color"] = look.color.has_value () ? Api::colorToHex (*look.color) : "";
	entry["connected"] = this->plugged (screen);
	entry["load"] = screen.loaded != nullptr ? screen.loaded->id : 0;
	entry["frames"] = screen.frames;
	entry["video_decoding"] = nullptr;
	entry["web_helper"] = nullptr;
	if (screen.loaded) {
	    if (const auto* web = dynamic_cast<const Render::Wallpapers::CWeb*> (screen.loaded->wallpaper.get ())) {
		const auto& helper = web->getHelper ();
		entry["web_helper"] = { { "state", helper.stateName () },
					{ "deaths", helper.unexpectedDeaths () },
					{ "last_exit", helper.lastExitDescription () } };
	    }
	}
	if (this->plugged (screen) && screen.loaded) {
	    const auto* video = dynamic_cast<const Render::Wallpapers::CVideo*> (screen.loaded->wallpaper.get ());
	    if (const auto status = video ? video->decoderStatus () : std::nullopt) {
		entry["video_decoding"] = { { "using", status->usingDecoder }, { "why", status->why } };
	    }
	}
	entry["transition"] = screen.change != nullptr && !screen.change->cut;
    }

    return result;
}

nlohmann::json Screens::save () const {
    const auto saved = [] (const Screen& screen) -> nlohmann::json {
	auto entry = playback (screen.look);
	entry["current"] = Api::toJson (screen.look.show);
	entry["paused"] = screen.paused;
	entry["added"] = screen.added;
	return entry;
    };

    // an engine that knows only one wallpaper reads the first screen's here
    auto result = saved (this->first ());
    auto& screens = result["screens"] = this->m_absent;

    for (const auto& [name, screen] : this->m_screens) {
	// one that only came by, on a daemon that takes what is plugged in, is not worth remembering
	const bool passing = this->m_context.settings.general.everyScreen && !screen.added && screen.look.empty ()
	    && !this->plugged (screen);

	if (!screen.span && !passing) {
	    screens[name] = saved (screen);
	}
    }

    return result;
}

std::map<std::string, Screens::Saved> Screens::restore (
    const nlohmann::json& state,
    const std::function<std::optional<std::filesystem::path> (const std::string& id)>& resolve
) {
    const auto screens = state.value ("screens", nlohmann::json::object ());
    std::map<std::string, Saved> result;

    for (const auto& [name, entry] : screens.items ()) {
	if (this->m_screens.contains (name)) {
	    continue;
	}

	if (const bool added = entry.is_object () && entry.value ("added", false);
	    (added || this->m_context.settings.general.everyScreen) && this->m_screens.size () < MAX_SCREENS) {
	    this->add (name, added);
	} else {
	    this->m_absent[name] = entry;
	}
    }

    for (const auto& [name, screen] : this->m_screens) {
	// a file from before `screens` speaks for all of them, else a screen that is new here starts empty
	if (screen.span
	    || (this->m_context.settings.general.everyScreen && state.contains ("screens")
		&& !screens.contains (name))) {
	    continue;
	}

	try {
	    const auto& entry = screens.contains (name) ? screens[name] : state;
	    const auto show = Api::showRecordFromJson (entry.value ("current", nlohmann::json::object ()));
	    const auto path = !show.path.empty () || show.args.contains ("color")
		? std::optional<std::filesystem::path> (show.path)
		: show.id.empty () ? std::nullopt
				   : resolve (show.id);
	    Saved saved { .look = screen.look, .paused = entry.value ("paused", false) };

	    if (path.has_value ()) {
		saved.look = Look::shown (screen.launch, *path, show.args);
		saved.look.show = show;
	    } else if (!show.id.empty ()) {
		sLog.error ("state restore: persisted background no longer resolves: ", show.id);
	    }

	    applyPlayback (saved.look, entry);
	    result.emplace (name, std::move (saved));
	} catch (const std::exception& e) {
	    sLog.error ("state restore: ", name, " is left as launched: ", e.what ());
	}
    }

    return result;
}

Screens::Scope::Scope (
    ApplicationContext& context, const Look& look, Audio::Drivers::Recorders::PlaybackRecorder* recorder
) :
    m_context (context), m_mouse (context.settings.mouse), m_audio (context.settings.audio),
    m_quality (context.settings.render.quality), m_debug (context.settings.render.debug),
    m_disableParticles (context.settings.general.disableParticles), m_recorder (recorder) {
    auto& settings = context.settings;
    settings.mouse.enabled = look.run.mouse;
    settings.mouse.disableparallax = !look.run.parallax;
    settings.audio.volume = look.volume;
    settings.audio.audioprocessing = look.run.audioProcessing;
    settings.render.quality = look.build.quality;
    settings.render.debug.skipObjects = look.run.skipObjects;
    settings.render.debug.skipEffects = look.build.skipEffects;
    settings.general.disableParticles = !look.build.particles;
    Render::MipResidency::setEnabled (Render::LoadQuality::texdetailAuto (look.build.quality.texdetail));

    // scenes read the spectrum through pointers taken when they were built, so a screen that must not
    // hear anything gets silence in place
    if (recorder != nullptr && !look.run.audioProcessing) {
	this->m_heard = *recorder;
	*recorder = Audio::Drivers::Recorders::PlaybackRecorder {};
    }
}

Screens::Scope::~Scope () {
    auto& settings = this->m_context.settings;
    settings.mouse = this->m_mouse;
    settings.audio = this->m_audio;
    settings.render.quality = this->m_quality;
    settings.render.debug = this->m_debug;
    settings.general.disableParticles = this->m_disableParticles;

    if (this->m_heard.has_value ()) {
	*this->m_recorder = *this->m_heard;
    }
}
