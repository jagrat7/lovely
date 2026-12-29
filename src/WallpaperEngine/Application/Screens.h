#pragma once

#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include <GL/glew.h>

#include "WallpaperEngine/Api/ShowRecord.h"
#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/Transition.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Render/Drivers/Output/Output.h"
#include "WallpaperEngine/Render/Drivers/Output/OutputViewport.h"
#include "WallpaperEngine/Render/TransitionPass.h"

namespace WallpaperEngine::Render {
class CWallpaper;
}

namespace WallpaperEngine::Application {

/** What one screen shows and how it plays: everything a show or a set-* command can say about it. */
struct Look {
    /** The settings a wallpaper is built with; changing one means building it again */
    struct Build {
	/** The wallpaper's folder, or a picture or video file; empty shows `color` */
	std::filesystem::path path;
	Render::WallpaperState::TextureUVsScaling scaling = Render::WallpaperState::TextureUVsScaling::DefaultUVs;
	TextureFlags clamp = TextureFlags_ClampUVs;
	/** Keeps the pixels of the wallpaper sharp on a larger screen instead of blending them */
	bool nearest = false;
	std::map<std::string, std::string> properties;
	decltype (ApplicationContext::settings.render.quality) quality;
	std::vector<int> skipEffects;
	bool particles = true;

	bool operator== (const Build& other) const;
	/** The clamp and the filter in one value */
	[[nodiscard]] uint32_t textureFlags () const;
    } build;

    /** The settings a wallpaper reads while it runs, so screens can only share one that agree on them */
    struct Run {
	float speed = 1.0f;
	bool mouse = true;
	bool parallax = true;
	bool audioProcessing = true;
	std::vector<int> skipObjects;

	bool operator== (const Run&) const = default;
    } run;

    /** The settings each screen has to itself, even when it shares its wallpaper */
    int volume = 15;
    glm::vec4 cc = { 1.0f, 1.0f, 1.0f, 0.0f };
    Api::Fit fit;
    /** Fills what the wallpaper leaves empty where the clamp is a border */
    Api::Color padding = 0;
    /** A plain color in place of a wallpaper; without one the screen is black */
    std::optional<Api::Color> color;

    /** The show as the client sent it; no id when the wallpaper came from the command line */
    Api::ShowRecord show;

    void setSpeed (float speed);
    void setColorCorrection (const glm::vec4& cc);
    /** Whether there is nothing to show, not even a color */
    [[nodiscard]] bool empty () const { return this->build.path.empty () && !this->color.has_value (); }
    /** What fills a screen without a wallpaper, as 0xFFRRGGBB */
    [[nodiscard]] uint32_t emptyPixel () const;
    /**
     * The settings of this show; what the args leave out is as launched.
     * `path` is empty for a plain color, which the args name.
     */
    [[nodiscard]] static Look
    shown (const Look& launch, const std::filesystem::path& path, const nlohmann::json& args);
};

/** A wallpaper in memory. Screens showing the same thing share one. */
struct LoadedWallpaper {
    LoadedWallpaper ();
    ~LoadedWallpaper ();

    /** Never reused, so a client can tell that a screen kept its wallpaper */
    uint32_t id = 0;
    Data::Model::ProjectUniquePtr project;
    /** Null for a still picture that is drawn without OpenGL, see WallpaperApplication::needsGpu */
    std::unique_ptr<Render::CWallpaper> wallpaper;
};

/** A copy of what an output shows: what a paused screen keeps showing, and what a transition starts from. */
class HeldFrame {
public:
    HeldFrame (const glm::ivec4& viewport, GLuint framebuffer);
    /** From pixels drawn on the CPU, as OutputViewport::showPixels takes them */
    HeldFrame (const glm::ivec2& size, std::span<const uint32_t> pixels);
    ~HeldFrame ();
    HeldFrame (const HeldFrame&) = delete;
    HeldFrame& operator= (const HeldFrame&) = delete;

    void draw (const glm::ivec4& viewport, GLuint framebuffer) const;

    [[nodiscard]] GLuint texture () const { return this->m_texture; }

private:
    explicit HeldFrame (const glm::ivec2& size);

    glm::ivec2 m_size;
    GLuint m_framebuffer = GL_NONE;
    GLuint m_texture = GL_NONE;
};

/**
 * The one owner of what every screen shows, how it plays and the wallpapers in memory.
 */
class Screens {
public:
    /**
     * A screen on its way from one picture to a wallpaper. The old wallpaper itself is already gone: what it last
     * showed is all that is left of it.
     */
    struct Change {
	explicit Change (const Transition& transition) :
	    cut (transition.duration == 0.0f), clock (transition.duration), pass (transition) { }

	/** Not a transition the client asked for, only the old picture until the new wallpaper has one */
	const bool cut;

	TransitionClock clock;
	Render::TransitionPass pass;
	/** By output; an output without one just shows the wallpaper */
	std::map<std::string, HeldFrame> from;
	/** By output, the still picture it goes to; empty when a wallpaper draws itself */
	std::map<std::string, HeldFrame> to;
    };

    /** How the outputs are drawn that need no OpenGL; a transition needs their pictures as textures */
    struct Stills {
	/** Whether the CPU draws what is on this output */
	std::function<bool (const std::string& output)> has;
	/** The pixels of the still picture on it, or of nothing; throws when its file can't be read any more */
	std::function<std::vector<uint32_t> (const Render::Drivers::Output::OutputViewport& output)> draw;
    };

    using Changes = std::map<std::string, std::unique_ptr<Change>>;

    /** One screen; a member because Xlib has a global Screen */
    struct Screen {
	/** The outputs it covers: its own name, or every member of a span group */
	std::vector<std::string> outputs;
	bool span = false;
	/** Whether a show named it, and not the command line or the compositor; the state file brings it back */
	bool added = false;
	/** As the command line set it up; what a show falls back to */
	Look launch;
	Look look;
	bool paused = false;
	/** The title of the wallpaper last loaded, kept while the outputs are released */
	std::string title;
	std::shared_ptr<LoadedWallpaper> loaded;
	/** While paused, by output */
	std::map<std::string, HeldFrame> held;
	/** While a transition runs */
	std::unique_ptr<Change> change;
	/** New pictures it showed, over every wallpaper; a frame presented again does not count */
	uint32_t frames = 0;
	/** CWallpaper::getFramesDrawn at the last of them */
	uint32_t lastFrame = 0;
    };

    using All = std::map<std::string, Screen>;
    using Looks = std::map<std::string, Look>;
    using Loader = std::function<std::shared_ptr<LoadedWallpaper> (const Look&, const Screen&)>;
    /** Gets the screens that show something and whose new wallpaper has no picture yet, before the old one goes */
    using Waiting = std::function<void (const Looks&)>;

    explicit Screens (ApplicationContext& context);

    [[nodiscard]] const All& all () const { return this->m_screens; }
    /** The screen the status fields that predate `screens` describe */
    [[nodiscard]] const Screen& first () const;
    /** How many screens there can be, plugged in or not */
    static constexpr size_t MAX_SCREENS = 64;

    /** The screens the args name: all of them without `screens`, an error when one is unknown, unless that is fine */
    [[nodiscard]] std::expected<std::vector<std::string>, std::string>
    select (const nlohmann::json& args, bool unknown = false) const;
    /** Makes a screen of an output, with nothing on it but what the command line set for all; false when it is known */
    bool add (const std::string& name, bool byShow);
    void remove (const std::string& name) { this->m_screens.erase (name); }
    /** Whether one of its outputs is plugged in; all of them count as such until setOutputs */
    [[nodiscard]] bool plugged (const Screen& screen) const;
    [[nodiscard]] Screen* onOutput (const std::string& output);
    [[nodiscard]] const Screen* onOutput (const std::string& output) const;
    /** Every wallpaper in memory, once */
    [[nodiscard]] std::vector<LoadedWallpaper*> loaded () const;

    /**
     * Gives the named screens a new look, all of them or, when one fails to load, none. A screen keeps its
     * wallpaper when the change can be made while it runs, unless `reload` asks for a new one. Other screens are
     * never touched; a wallpaper one of them already shows is shared. A screen that isn't plugged in only gets the
     * look, and has nothing loaded until a change with it once it is.
     */
    std::expected<void, std::string>
    change (const Looks& looks, bool reload, const Loader& load, const Waiting& waiting = nullptr);
    /** Copies what the screens of these looks show now, before the wallpapers on them go */
    [[nodiscard]] Changes prepare (
	const Looks& looks, const Transition& transition, const Render::Drivers::Output::Output& output,
	GLuint framebuffer
    );
    /** Goes from the copied pictures to what the screens show since */
    void begin (Changes changes);
    /** Drops every wallpaper and remembers what to show; until reload, changes load nothing */
    void unload ();
    /** Loads what every screen should show again, each on its own; returns what failed */
    std::expected<void, std::string> reload (const Loader& load);

    void setPaused (const std::vector<std::string>& names, bool paused);
    [[nodiscard]] bool allPaused () const;
    /** Stops every wallpaper on top of what each screen asks for: a fullscreen window, or a running-apps rule */
    void setSuspended (bool suspended);
    void setFrozen (bool frozen);
    [[nodiscard]] bool frozen () const { return this->m_frozen; }
    void setStills (Stills stills) { this->m_stills = std::move (stills); }
    [[nodiscard]] bool anyTransition () const;
    /** Which outputs are plugged in; a wallpaper for another one is loaded once it is, see change */
    void setOutputs (std::set<std::string> outputs);

    /** Moves every wallpaper's clock on */
    void tick (float renderTime);
    /** Draws an output, black when it has nothing to show; false if its wallpaper has no picture yet */
    bool draw (const Render::Drivers::Output::OutputViewport& output, bool vflip, GLuint framebuffer);
    /** False once a paused screen's last frame is on it, which a transition finishes first */
    [[nodiscard]] bool needsFrame (const std::string& output) const;
    /** Whether drawing the output would run its scene, not only present it */
    [[nodiscard]] bool willRender (const std::string& output) const;
    /** Whether none of these outputs needs a frame; never without any */
    [[nodiscard]] bool allHeld (const std::map<std::string, Render::Drivers::Output::OutputViewport*>& outputs) const;

    [[nodiscard]] nlohmann::json status () const;
    /** The state file's `screens`, including those this run was not started with, and the first one's fields */
    [[nodiscard]] nlohmann::json save () const;
    /** The looks and pauses saved for the screens of this run; a file without `screens` counts for all of them */
    struct Saved {
	Look look;
	bool paused = false;
    };
    std::map<std::string, Saved> restore (
	const nlohmann::json& state,
	const std::function<std::optional<std::filesystem::path> (const std::string& id)>& resolve
    );

    /** While it lives, the settings the renderer reads are the given look's */
    class Scope {
    public:
	Scope (ApplicationContext& context, const Look& look, Audio::Drivers::Recorders::PlaybackRecorder* recorder);
	~Scope ();
	Scope (const Scope&) = delete;
	Scope& operator= (const Scope&) = delete;

    private:
	ApplicationContext& m_context;
	decltype (ApplicationContext::settings.mouse) m_mouse;
	decltype (ApplicationContext::settings.audio) m_audio;
	decltype (ApplicationContext::settings.render.quality) m_quality;
	decltype (ApplicationContext::settings.render.debug) m_debug;
	bool m_disableParticles;
	Audio::Drivers::Recorders::PlaybackRecorder* m_recorder;
	std::optional<Audio::Drivers::Recorders::PlaybackRecorder> m_heard;
    };

    void setRecorder (Audio::Drivers::Recorders::PlaybackRecorder& recorder) { this->m_recorder = &recorder; }

private:
    /** Tells every wallpaper what its screens now ask for */
    void sync ();

    /** The still picture on an output as a texture, made the first time; null when it can't be drawn */
    const HeldFrame*
    still (std::map<std::string, HeldFrame>& frames, const Render::Drivers::Output::OutputViewport& output) const;

    ApplicationContext& m_context;
    Stills m_stills;
    All m_screens;
    /** What a screen starts from that the command line doesn't name */
    Look m_launch;
    /** Saved screens this run was not started with, written back as they were */
    nlohmann::json m_absent = nlohmann::json::object ();
    std::optional<std::set<std::string>> m_outputs;
    Audio::Drivers::Recorders::PlaybackRecorder* m_recorder = nullptr;
    std::optional<float> m_lastTick;
    float m_sinceSweep = 0.0f;
    bool m_released = false;
    bool m_suspended = false;
    bool m_frozen = false;
};
} // namespace WallpaperEngine::Application
