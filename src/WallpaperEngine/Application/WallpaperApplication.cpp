#include "WallpaperApplication.h"

#include "WallpaperEngine/Logging/InstrumentRegistry.h"
#include "WallpaperEngine/Logging/StatePaths.h"

#include "Steam/FileSystem/FileSystem.h"
#include "WallpaperEngine/Application/ApplicationState.h"
#include "WallpaperEngine/Application/Config.h"
#include "WallpaperEngine/Application/FullscreenPolicy.h"
#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Audio/Drivers/Detectors/PulseAudioPlayingDetector.h"
#include "WallpaperEngine/Audio/Drivers/NullAudioDriver.h"
#include "WallpaperEngine/Audio/Drivers/SDLAudioDriver.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Profiling.h"
#include "WallpaperEngine/Render/CTexture.h"
#include "WallpaperEngine/Render/Drivers/VideoFactories.h"
#ifdef ENABLE_HEADLESS
#include "WallpaperEngine/Render/Drivers/HeadlessOpenGLDriver.h"
#endif /* ENABLE_HEADLESS */
#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/OverlayLabel.h"
#include "WallpaperEngine/Render/RenderContext.h"
#include "WallpaperEngine/Render/StillPicture.h"

#include "WallpaperEngine/Data/Dumpers/StringPrinter.h"
#include "WallpaperEngine/Data/Parsers/ProjectParser.h"

#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"
#include "WallpaperEngine/WebBrowser/CEF/SchemeName.h"

#include "WallpaperEngine/Debugging/CallStack.h"
#include "WallpaperEngine/FileSystem/Adapters/MediaCover.h"
#include "WallpaperEngine/Media/DBusMediaSource.h"
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <set>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#if DEMOMODE
#include "recording.h"
#endif /* DEMOMODE */

#include <algorithm>
#include <climits>
#include <numeric>
#include <ranges>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>
#include <vector>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <thread>

float g_Time;
float g_TimeLast;
float g_Daytime;

float g_LweClassicDivisor = WallpaperEngine::Application::Config::get ().classicK.value;
float g_LweFalloffExp = WallpaperEngine::Application::Config::get ().classicExp.value;
float g_LweAudioGain = WallpaperEngine::Application::Config::get ().audioGain.value;
// band smoothing time constant in msecs; 0 disables smoothing entirely
float g_LweAudioSmoothMs = WallpaperEngine::Application::Config::get ().audioSmooth.value;

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Application;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::FileSystem;

/** wire spelling of the fullscreen policy; the dispatcher validates the same three words */
const char* fullscreenBehaviorName (const FullscreenBehavior behavior) {
    switch (behavior) {
	case FullscreenBehavior::Pause:
	    return "pause";
	case FullscreenBehavior::Stop:
	    return "stop";
	default:
	    return "off";
    }
}

std::optional<FullscreenBehavior> parseFullscreenBehavior (const std::string& value) {
    if (value == "off") {
	return FullscreenBehavior::Off;
    }

    if (value == "pause") {
	return FullscreenBehavior::Pause;
    }

    if (value == "stop") {
	return FullscreenBehavior::Stop;
    }

    return std::nullopt;
}

void CustomGLDebugCallback (
    GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar* message, const void* userParam
) {
    if (severity != GL_DEBUG_SEVERITY_HIGH) {
	return;
    }

    sLog.error ("OpenGL error: ", message, ", type: ", type, ", id: ", id);

    std::vector<WallpaperEngine::Debugging::CallStack::CallInfo> callInfo;

    WallpaperEngine::Debugging::CallStack::GetCalls (callInfo);

    for (std::vector<WallpaperEngine::Debugging::CallStack::CallInfo>::size_type i = 0; i < callInfo.size (); ++i) {
	fprintf (
	    stderr, "[%3lu] %15lu: %s in %s\n", callInfo.size () - i, callInfo[i].offset, callInfo[i].function.c_str (),
	    callInfo[i].module.c_str ()
	);
    }
}

WallpaperApplication::WallpaperApplication (ApplicationContext& context) :
    m_context (context), m_screens (context),
    m_launchPolicy { .automute = context.settings.audio.automute,
		     .fullscreenBehavior = context.settings.render.fullscreenBehavior } {
    this->m_deadmanSeconds = Config::get ().deadman.value;

    this->initializeSubsystems ();

    // only the projects: the wallpapers are built once there is an output to draw them on
    if (const auto loaded = this->m_screens.reload (this->loader ()); !loaded) {
	throw std::runtime_error (loaded.error ());
    }

    this->m_screens.setStills (
	{
	    .has = [this] (const std::string& output) { return !this->needsGpu (output); },
	    .draw =
		[this] (const Render::Drivers::Output::OutputViewport& output) {
		    std::vector<uint32_t> pixels (static_cast<size_t> (output.viewport.z) * output.viewport.w);
		    this->paintStill (output, pixels, output.viewport.z, output.viewport.w);
		    return pixels;
		},
	}
    );
    this->setupBrowser ();
    this->initializePlaylists ();
}

void WallpaperApplication::initializeSubsystems () {
    // initialize player dbus (update every 2 seconds)
    m_mediaSource = std::make_unique<WallpaperEngine::Media::DBusMediaSource> (std::chrono::milliseconds (2000));
}

AssetLocatorUniquePtr WallpaperApplication::setupAssetLocator (const std::string& bg) const {
    return WallpaperEngine::Assets::setupAssetLocator (
	bg, this->m_context.settings.general.assets, *this->m_mediaSource
    );
}

Screens::Loader WallpaperApplication::loader () {
    return [this] (const Look& look, const Screens::Screen& screen) -> std::shared_ptr<LoadedWallpaper> {
	auto loaded = std::make_shared<LoadedWallpaper> ();
	loaded->project = this->loadBackground (look.build.path.string ());
	this->setupPropertiesForProject (*loaded->project, look.build.properties);

	if (this->m_renderContext != nullptr) {
	    this->ensureBrowserForProject (*loaded->project);
	    this->ensureAudioForProject (*loaded->project);

	    // a still picture needs no wallpaper object, drawStill reads it from the project
	    if (this->needsGpu (loaded->project.get ())) {
		this->buildWallpaper (*loaded, look, screen);
	    }
	}

	return loaded;
    };
}

std::expected<void, std::string> WallpaperApplication::changeScreens (
    const Screens::Looks& looks, const bool reload, const std::optional<Transition>& transition
) {
    if (!this->makeAnyViewportCurrent () && reload) {
	return std::unexpected ("no active viewport to switch on");
    }

    const auto before = this->m_screens.loaded ();
    Screens::Changes changes;

    if (transition.has_value ()) {
	// nothing may come of it: the show can fail, and an unplugged screen has no transition
	this->m_stillsDrawn = true;

	try {
	    this->ensureGL ();
	    changes = this->m_screens.prepare (
		looks, *transition, this->m_videoDriver->getOutput (), this->m_destinationFramebuffer
	    );
	} catch (const std::exception& e) {
	    return std::unexpected (e.what ());
	}
    }

    auto result = this->m_screens.change (looks, reload, this->loader ());

    if (result) {
	this->m_screens.begin (std::move (changes));
    }

    if (!result || before != this->m_screens.loaded ()) {
	const auto evicted = this->m_renderContext->evictUnusedTextures ();

#ifdef __GLIBC__
	// scene churn (especially mpv/FFmpeg teardown) leaves freed-but-unreturned heap
	// pages; hand what is reclaimable back to the OS at the natural quiet point
	malloc_trim (0);
#endif

	sLog.out ("API: wallpapers changed, evicted ", evicted, " cached textures");
    }

    return result;
}

std::expected<void, std::string> WallpaperApplication::editScreens (
    const std::expected<std::vector<std::string>, std::string>& names, const std::function<void (Look&)>& edit
) {
    if (!names) {
	return std::unexpected (names.error ());
    }

    Screens::Looks looks;

    for (const auto& name : *names) {
	edit (looks[name] = this->m_screens.all ().at (name).look);
    }

    return this->changeScreens (looks, false);
}

ProjectUniquePtr WallpaperApplication::loadBackground (const std::string& bg) {
    if (!std::filesystem::is_directory (bg)) {
	return this->loadFile (bg);
    }

    auto container = this->setupAssetLocator (bg);
    auto json = WallpaperEngine::Data::JSON::parseLenient (container->readString ("project.json"));

    if (json.find ("type") == json.end () && json.find ("dependency") != json.end ()) {
	static int s_presetDepth = 0;
	if (s_presetDepth >= 4) {
	    sLog.exception ("Preset wallpaper dependency chain too deep at ", bg);
	}

	const auto& dep = json["dependency"];
	const std::string depId = dep.is_string () ? dep.get<std::string> () : std::to_string (dep.get<uint64_t> ());
	const std::filesystem::path basePath = std::filesystem::path (bg).parent_path () / depId;
	sLog.out ("Preset wallpaper: resolving dependency ", depId, " for ", bg);

	s_presetDepth++;
	auto project = this->loadBackground (basePath.string ());
	s_presetDepth--;

	const auto preset = json.find ("preset");
	if (preset != json.end () && preset->is_object ()) {
	    for (const auto& [key, value] : preset->items ()) {
		if (value.is_null ()) {
		    continue;
		}
		const auto prop = project->properties.find (key);
		if (prop == project->properties.end ()) {
		    sLog.out ("Preset value for unknown property ignored: ", key);
		    continue;
		}
		const std::string str = value.is_string () ? value.get<std::string> () : value.dump ();
		prop->second->update (str, DynamicValue::UpdateSource::User);
	    }
	}

	return project;
    }

    this->scheduleScreenshot ();

    auto project = WallpaperEngine::Data::Parsers::ProjectParser::parse (json, std::move (container));
    project->fromPackage = std::filesystem::exists (std::filesystem::path (bg) / "scene.pkg");
    return project;
}

ProjectUniquePtr WallpaperApplication::loadFile (const std::filesystem::path& path) {
    if (this->m_openedFile == nullptr || this->m_openedFile->path () != path) {
	auto opened = PictureFile::open (path);

	if (!opened.has_value ()) {
	    sLog.exception ("Cannot show ", path.string (), ": ", opened.error ());
	}

	this->m_openedFile = std::move (*opened);
    }

    this->scheduleScreenshot ();

    // a video is played by its real path, so a link to it has to be followed here
    const auto picture = this->m_openedFile;
    const auto file = picture != nullptr ? path : std::filesystem::canonical (path);
    auto project = std::make_unique<Project> (Project {
	.title = path.filename ().string (),
	.type = picture != nullptr ? Project::Type_Picture : Project::Type_Video,
	.workshopId = "",
	.supportsAudioProcessing = false,
	.properties = {},
	.assetLocator = WallpaperEngine::Assets::setupFileAssetLocator (file),
    });
    WallpaperData data { .filename = file.filename ().string (), .project = *project };

    if (picture != nullptr) {
	project->wallpaper = std::make_unique<PictureWallpaper> (std::move (data), picture);
    } else {
	project->wallpaper = std::make_unique<Video> (std::move (data));
    }

    return project;
}

void WallpaperApplication::scheduleScreenshot () {
    // when a background is loaded, reset the screenshot variables
    // this allows taking screenshots after a background changes
    // useful for playlists
    if (this->m_context.settings.screenshot.take) {
	this->m_nextFrameScreenshot = this->m_context.settings.screenshot.delay;

	if (this->m_videoDriver != nullptr) {
	    this->m_nextFrameScreenshot += this->m_videoDriver->getFrameCounter ();
	}

	this->m_screenShotTaken = false;
    }
}

std::vector<std::size_t>
WallpaperApplication::buildPlaylistOrder (const ApplicationContext::PlaylistDefinition& definition) {
    std::vector<std::size_t> order (definition.items.size ());
    std::iota (order.begin (), order.end (), 0);

    if (definition.settings.order == "random") {
	std::shuffle (order.begin (), order.end (), this->m_playlistRng);
    }

    return order;
}

void WallpaperApplication::initializePlaylists () {
    const bool hasDefaultPlaylist = this->m_context.settings.general.defaultPlaylist.has_value ();
    const bool hasScreenPlaylists = !this->m_context.settings.general.screenPlaylists.empty ();

    if (!hasDefaultPlaylist && !hasScreenPlaylists) {
	return;
    }

    const auto now = std::chrono::steady_clock::now ();

    auto registerPlaylist = [this, now] (
				const std::string& key, const ApplicationContext::PlaylistDefinition& playlist,
				std::optional<std::filesystem::path> currentPath
			    ) {
	if (playlist.items.empty () || !this->m_screens.all ().contains (key)) {
	    return;
	}

	ActivePlaylist state;

	state.definition = playlist;
	state.order = this->buildPlaylistOrder (playlist);

	if (state.order.empty ()) {
	    return;
	}

	if (currentPath.has_value ()) {
	    state.orderIndex = 0;

	    for (std::size_t i = 0; i < state.order.size (); i++) {
		if (playlist.items[state.order[i]] == currentPath.value ()) {
		    state.orderIndex = i;
		    break;
		}
	    }
	}

	const uint32_t delayMinutes = std::max<uint32_t> (1, state.definition.settings.delayMinutes);
	state.nextSwitch = now + std::chrono::minutes (delayMinutes);
	state.lastUpdate = now;

	this->m_activePlaylists.insert_or_assign (key, std::move (state));
    };

    if (hasDefaultPlaylist
	&& (this->m_context.settings.render.mode == ApplicationContext::NORMAL_WINDOW
	    || this->m_context.settings.render.mode == ApplicationContext::EXPLICIT_WINDOW)) {
	const auto& playlist = this->m_context.settings.general.defaultPlaylist.value ();
	const auto currentPath = playlist.items.empty ()
	    ? std::optional<std::filesystem::path> { this->m_context.settings.general.defaultBackground }
	    : std::optional<std::filesystem::path> { playlist.items.front () };
	registerPlaylist ("default", playlist, currentPath);
    }

    for (const auto& [screen, playlist] : this->m_context.settings.general.screenPlaylists) {
	const auto current = this->m_context.settings.general.screenBackgrounds.find (screen);
	const auto currentPath = current != this->m_context.settings.general.screenBackgrounds.end ()
	    ? std::optional<std::filesystem::path> { current->second }
	    : std::nullopt;
	registerPlaylist (screen, playlist, currentPath);
    }
}

void WallpaperApplication::ensureBrowserForProject (Project& project) {
    if (!project.wallpaper->is<Web> ()) {
	return;
    }

    const auto file = std::filesystem::absolute (project.assetLocator->physicalPath ("project.json"));
    project.workshopId = this->registerWebWallpaper (file.parent_path ());
    this->ensureWebHelperClient ();
}

void WallpaperApplication::ensureAudioForProject (const Project& project) {
    if (project.supportsAudioProcessing
	&& dynamic_cast<WallpaperEngine::Audio::Drivers::Recorders::PulseAudioPlaybackRecorder*> (
	       this->m_audioRecorder.get ()
	   ) == nullptr) {
	// wallpapers already playing hold pointers into the recorder that heard nothing, so it stays
	this->m_silentRecorder = std::move (this->m_audioRecorder);
	this->m_audioRecorder
	    = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PulseAudioPlaybackRecorder> ();
	this->m_audioDriver->setRecorder (*this->m_audioRecorder);
	this->m_screens.setRecorder (*this->m_audioRecorder);
	sLog.out ("API: upgraded audio recorder for audio-reactive wallpaper");
    }

    if (!this->m_context.settings.audio.enabled) {
	return;
    }

    if (!project.wallpaper->is<Scene> ()) {
	return;
    }

    const bool hasSound = std::ranges::any_of (project.wallpaper->as<Scene> ()->objects, [] (const auto& object) {
	return object->template is<Sound> ();
    });

    if (!hasSound) {
	return;
    }

    // never replaced: tearing down a live SDL device would kill streams already playing
    if (dynamic_cast<WallpaperEngine::Audio::Drivers::SDLAudioDriver*> (this->m_audioDriver.get ()) != nullptr) {
	return;
    }

    this->m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::SDLAudioDriver> (
	this->m_context, *this->m_audioDetector, *this->m_audioRecorder
    );
    this->m_audioContext->setDriver (*this->m_audioDriver);
}

bool WallpaperApplication::makeAnyViewportCurrent () {
    if (!this->m_renderContext) {
	return false;
    }

    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();

    if (viewports.empty ()) {
	return false;
    }

    if (this->m_renderContext->usesGL ()) {
	try {
	    this->startGL ();
	} catch (const Render::Drivers::VideoDriver::ContextLost&) {
	    this->rebuildGL ();
	}
    }

    return true;
}

void WallpaperApplication::rebuildGL () {
    const auto now = std::chrono::steady_clock::now ();

    // a wallpaper that breaks the driver would do it again and again
    if (this->m_contextLost.has_value () && now - *this->m_contextLost < std::chrono::minutes (1)) {
	sLog.exception ("The graphics driver lost its OpenGL context twice within a minute, stopping");
    }

    this->m_contextLost = now;
    sLog.error ("The graphics driver lost its OpenGL context, loading the wallpapers again");
    this->m_screens.unload ();
    this->m_renderContext->releaseGL ();
    this->m_videoDriver->releaseGL ();

    if (const auto rebuilt = this->m_screens.reload (this->loader ()); !rebuilt) {
	sLog.error ("Cannot load every wallpaper again: ", rebuilt.error ());
    }

    for (const auto& output : this->m_videoDriver->getOutput ().getViewports () | std::views::keys) {
	this->m_videoDriver->requestRedraw (output);
    }
}

void WallpaperApplication::startGL () const {
    const auto& viewports = this->m_renderContext->getOutput ().getViewports ();
    const auto drawn
	= std::ranges::find_if (viewports, [this] (const auto& entry) { return this->needsGpu (entry.first); });

    if (viewports.empty ()) {
	sLog.exception ("no active viewport to draw on");
    }

    (drawn != viewports.end () ? drawn : viewports.begin ())->second->makeCurrent ();
    this->m_renderContext->startGL ();
}

void WallpaperApplication::ensureGL () {
    if (this->m_renderContext->usesGL ()) {
	return;
    }

    this->startGL ();
    this->setupOpenGLDebugging ();
    // still pictures leave the render clock behind, which the dead-man would read as a dead client
    this->m_lastRender.store (std::chrono::steady_clock::now ().time_since_epoch ().count ());
}

bool WallpaperApplication::needsGpu (const Project* project) const {
    if (!this->m_videoDriver->canShowPixels () || this->m_context.settings.screenshot.take
	|| Render::OverlayLabel::shown ()) {
	return true;
    }

    if (project == nullptr) {
	return false;
    }

    return !project->wallpaper->is<PictureWallpaper> ()
	|| project->wallpaper->as<PictureWallpaper> ()->file->animated ();
}

bool WallpaperApplication::needsGpu (const std::string& output) const {
    const auto* screen = this->m_screens.onOutput (output);
    return (screen != nullptr && screen->change != nullptr)
	|| this->needsGpu (screen != nullptr && screen->loaded != nullptr ? screen->loaded->project.get () : nullptr);
}

bool WallpaperApplication::needsGpu () const {
    return this->needsGpu (nullptr) || this->m_screens.anyTransition ()
	|| std::ranges::any_of (this->m_screens.loaded (), [this] (const auto* loaded) {
	       return this->needsGpu (loaded->project.get ());
	   });
}

bool WallpaperApplication::preflightWallpaper (const std::string& path) {
    try {
	// avoid mutating state, just ensure project.json parses
	auto container = this->setupAssetLocator (path);
	const auto json = WallpaperEngine::Data::JSON::parseLenient (container->readString ("project.json"));
	if (!json.contains ("type") || !json.contains ("file")) {
	    sLog.error ("Preflight failed for ", path, ": missing required fields");
	    return false;
	}
	return true;
    } catch (const std::exception& e) {
	sLog.error ("Preflight failed for ", path, ": ", e.what ());
	return false;
    }
}

bool WallpaperApplication::selectNextCandidate (ActivePlaylist& playlist, std::size_t& outOrderIndex) {
    if (playlist.order.empty ()) {
	return false;
    }

    std::size_t attempts = 0;
    std::size_t candidateOrderIndex = outOrderIndex;

    while (attempts < playlist.order.size ()) {
	const auto candidateIndex = playlist.order[candidateOrderIndex];

	if (!playlist.failedIndices.contains (candidateIndex)) {
	    outOrderIndex = candidateOrderIndex;
	    return true;
	}

	attempts++;
	candidateOrderIndex = (candidateOrderIndex + 1) % playlist.order.size ();
    }

    return false;
}

void WallpaperApplication::advancePlaylist (
    const std::string& screen, ActivePlaylist& playlist, const std::chrono::steady_clock::time_point& now
) {
    if (playlist.order.empty ()) {
	return;
    }

    playlist.orderIndex = (playlist.orderIndex + 1) % playlist.order.size ();

    if (playlist.orderIndex == 0 && playlist.definition.settings.order == "random") {
	std::shuffle (playlist.order.begin (), playlist.order.end (), this->m_playlistRng);
    }

    std::size_t candidateOrderIndex = playlist.orderIndex;

    if (!this->selectNextCandidate (playlist, candidateOrderIndex)) {
	sLog.error ("All playlist items failed for ", screen, ", keeping current wallpaper");
	const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
	playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
	return;
    }

    const auto candidateIndex = playlist.order[candidateOrderIndex];
    const auto& candidatePath = playlist.definition.items[candidateIndex];

    if (!this->preflightWallpaper (candidatePath.string ())) {
	playlist.failedIndices.insert (candidateIndex);

	if (!this->selectNextCandidate (playlist, candidateOrderIndex)) {
	    sLog.error ("All playlist items failed for ", screen, ", keeping current wallpaper");
	    const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
	    playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
	    return;
	}
    }

    playlist.orderIndex = candidateOrderIndex;
    const auto& nextPath = playlist.definition.items[playlist.order[playlist.orderIndex]];

    Look next = this->m_screens.all ().at (screen).look;
    next.build.path = nextPath;
    // a playlist advance carries no show args: the fit is identity
    next.fit = {};
    next.color.reset ();
    next.show = {};

    if (const auto changed = this->changeScreens ({ { screen, next } }, true); !changed) {
	playlist.failedIndices.insert (playlist.order[playlist.orderIndex]);

	// Keep current position; next timer tick will retry advancement
	sLog.error ("Failed to advance playlist on ", screen, ", will retry on next cycle: ", changed.error ());
    }

    const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
    playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
}

void WallpaperApplication::updatePlaylists () {
    if (this->m_activePlaylists.empty ()) {
	return;
    }

    const auto now = std::chrono::steady_clock::now ();

    for (auto& [screen, playlist] : this->m_activePlaylists) {
	if (this->m_screens.all ().at (screen).paused && !playlist.definition.settings.updateOnPause) {
	    playlist.nextSwitch += now - playlist.lastUpdate;
	}

	playlist.lastUpdate = now;

	if (playlist.definition.settings.mode != "timer") {
	    continue;
	}

	if (playlist.definition.items.size () <= 1) {
	    continue;
	}

	// a refused restore holds automatic changes until a manual show releases it
	if (now < playlist.nextSwitch || this->m_bootGuard.restoreRefused ()) {
	    continue;
	}

	this->advancePlaylist (screen, playlist, now);
    }
}

void WallpaperApplication::setupPropertiesForProject (
    const Project& project, const std::map<std::string, std::string>& overrides
) {
    // show properties if required
    for (const auto& [key, cur] : project.properties) {
	// update the value of the property
	auto override = overrides.find (key);

	if (override != overrides.end ()) {
	    cur->update (override->second, DynamicValue::UpdateSource::User);

	    sLog.out ("Applying override value for ", key, " = \"", override->second, "\" -> ", cur->toString ());
	}

	if (this->m_context.settings.general.onlyListProperties) {
	    sLog.out (cur->dump ());
	}
    }
}

const std::vector<WallpaperApplication::WebLibraryEntry>& WallpaperApplication::getWebLibrary () const {
    return this->m_webLibrary;
}

namespace {
constexpr std::uintmax_t WEB_PROJECT_MAX_BYTES = 4 * 1024 * 1024;

const char* webProjectTypeName (const std::filesystem::file_type type) {
    switch (type) {
	case std::filesystem::file_type::directory:
	    return "a directory";
	case std::filesystem::file_type::fifo:
	    return "a named pipe";
	case std::filesystem::file_type::socket:
	    return "a socket";
	case std::filesystem::file_type::character:
	case std::filesystem::file_type::block:
	    return "a device";
	default:
	    return "of an unknown type";
    }
}
} // namespace

std::vector<WallpaperApplication::WebLibraryEntry> WallpaperApplication::enumerateWebBackgrounds () {
    // same roots and precedence as resolveLibraryBackground: lwe library, then Steam
    std::vector<std::filesystem::path> roots;

    if (const char* dataHome = getenv ("XDG_DATA_HOME"); dataHome != nullptr) {
	roots.emplace_back (std::filesystem::path (dataHome) / "lwe" / "wallpapers");
    }

    if (const char* home = getenv ("HOME"); home != nullptr) {
	roots.emplace_back (std::filesystem::path (home) / ".local" / "share" / "lwe" / "wallpapers");
    }

    for (auto& root : Steam::FileSystem::workshopContentRoots (431960)) {
	roots.push_back (std::move (root));
    }

    std::vector<WebLibraryEntry> result;
    std::set<std::string> seen;

    for (const auto& root : roots) {
	std::error_code listError;

	for (const auto& entry : std::filesystem::directory_iterator (root, listError)) {
	    if (!entry.is_directory (listError)) {
		continue;
	    }

	    const auto projectFile = entry.path () / "project.json";

	    std::error_code statError;
	    const auto status = std::filesystem::status (projectFile, statError);

	    if (statError || !std::filesystem::exists (status)) {
		continue;
	    }

	    if (!std::filesystem::is_regular_file (status)) {
		sLog.error (
		    "Skipping ", entry.path ().string (), ": its project.json is ", webProjectTypeName (status.type ()),
		    ", not a regular file"
		);
		continue;
	    }

	    std::error_code sizeError;
	    const auto size = std::filesystem::file_size (projectFile, sizeError);

	    if (sizeError) {
		sLog.error (
		    "Skipping ", entry.path ().string (), ": cannot size its project.json: ", sizeError.message ()
		);
		continue;
	    }

	    if (size > WEB_PROJECT_MAX_BYTES) {
		sLog.error (
		    "Skipping ", entry.path ().string (), ": its project.json is larger than 4 MiB (", size, " bytes)"
		);
		continue;
	    }

	    std::string contents;

	    try {
		std::ifstream file (projectFile);

		if (!file.is_open ()) {
		    const int reason = errno;
		    sLog.error (
			"Skipping ", entry.path ().string (), ": cannot open its project.json: ", std::strerror (reason)
		    );
		    continue;
		}

		contents.assign (std::istreambuf_iterator<char> (file), std::istreambuf_iterator<char> ());
	    } catch (const std::exception& e) {
		sLog.error ("Skipping ", entry.path ().string (), ": cannot read its project.json: ", e.what ());
		continue;
	    }

	    WallpaperEngine::Data::JSON::JSON json;

	    try {
		json = WallpaperEngine::Data::JSON::parseLenient (contents);
	    } catch (const std::exception& e) {
		sLog.error ("Skipping ", entry.path ().string (), ": its project.json does not parse: ", e.what ());
		continue;
	    }

	    if (json.is_discarded () || !json.is_object ()) {
		continue;
	    }

	    const auto type = json.find ("type");

	    if (type == json.end () || !type->is_string ()) {
		continue;
	    }

	    std::string typeName = type->get<std::string> ();
	    std::ranges::transform (typeName, typeName.begin (), tolower);

	    if (typeName != "web") {
		continue;
	    }

	    const auto workshopId = json.find ("workshopid");
	    std::string id;

	    if (workshopId != json.end () && workshopId->is_number ()) {
		id = std::to_string (workshopId->get<uint64_t> ());
	    } else if (workshopId != json.end () && workshopId->is_string ()) {
		id = workshopId->get<std::string> ();
	    } else {
		id = entry.path ().filename ().string ();
	    }

	    id = WebBrowser::CEF::schemeId (id);

	    if (seen.insert (id).second) {
		result.push_back ({ .workshopId = id, .path = entry.path () });
	    }
	}
    }

    return result;
}

WallpaperEngine::WebHelper::SpawnConfig WallpaperApplication::buildWebHelperSpawnConfig () const {
    WallpaperEngine::WebHelper::SpawnConfig config;
    config.assetsDir = this->m_context.settings.general.assets;
    config.maximumFPS = this->m_context.settings.render.maximumFPS;
    config.protocolVersion = WallpaperEngine::WebHelper::PROTOCOL_VERSION;
    config.socketPath = WallpaperEngine::WebHelper::SpawnConfig::defaultSocketPath (getpid ());

    for (const auto& entry : this->m_webLibrary) {
	config.schemes.push_back ({ .workshopId = entry.workshopId, .path = entry.path });
    }

    // LWE_CEFLOG / LWE_CEFDEBUG are inherited through the environment, not encoded here.
    return config;
}

void WallpaperApplication::setupBrowser () {
    this->m_webLibrary = this->enumerateWebBackgrounds ();

    sLog.out (
	"web helper: ", this->m_webLibrary.size (), " library web wallpaper scheme(s) known, browser not started"
    );

    for (const auto* loaded : this->m_screens.loaded ()) {
	this->ensureBrowserForProject (*loaded->project);
    }
}

std::string WallpaperApplication::registerWebWallpaper (const std::filesystem::path& folder) {
    const auto known = std::ranges::find_if (this->m_webLibrary, [&folder] (const auto& entry) {
	std::error_code error;
	return std::filesystem::equivalent (entry.path, folder, error);
    });

    if (known != this->m_webLibrary.end ()) {
	return known->workshopId;
    }

    // not its workshop id, which a copy shares with the library's wallpaper although it has its own files
    std::string id = WebBrowser::CEF::schemeId (folder.filename ().string ());

    while (std::ranges::contains (this->m_webLibrary, id, &WebLibraryEntry::workshopId)) {
	id += "-copy";
    }

    this->m_webLibrary.push_back ({ .workshopId = id, .path = folder });

    if (this->m_webHelper) {
	this->m_webHelper->addScheme ({ .workshopId = id, .path = folder });
    }

    return id;
}

void WallpaperApplication::ensureWebHelperClient () {
    if (this->m_webHelper) {
	return;
    }

    this->m_webHelper = std::make_unique<WebHelper::HelperClient> (this->buildWebHelperSpawnConfig ());
}

void WallpaperApplication::takeScreenshot (const std::filesystem::path& filename) const {
    const int width = this->m_renderContext->getOutput ().getFullWidth ();
    const int height = this->m_renderContext->getOutput ().getFullHeight ();
    const bool vflip = this->m_renderContext->getOutput ().renderVFlip ();

    struct ViewportCapture {
	uint8_t* buffer;
	int readWidth;
	int readHeight;
	int vpWidth;
	int vpHeight;
	int xoffset;
	float ustart, uend, vstart, vend;
	/** what lies outside the wallpaper, none when its edges go on there */
	std::optional<Api::Color> padding;
    };

    std::vector<ViewportCapture> captures;
    int currentXOffset = 0;

    for (const auto& [screen, viewport] : this->m_renderContext->getOutput ().getViewports ()) {
	// activate opengl context so we can read from the framebuffer
	viewport->makeCurrent ();

	// find the wallpaper for this screen to read from its FBO
	const auto* shown = this->m_screens.onOutput (screen);
	const int vpWidth = viewport->viewport.z - viewport->viewport.x;
	const int vpHeight = viewport->viewport.w - viewport->viewport.y;

	if (shown != nullptr && shown->look.color.has_value ()) {
	    // nothing but padding: a window next to a picture of one pixel
	    captures.push_back (
		{ new uint8_t[3] {}, 1, 1, vpWidth, vpHeight, currentXOffset, 2.0f, 3.0f, 2.0f, 3.0f,
		  shown->look.color }
	    );
	    currentXOffset += viewport->single ? vpWidth : 0;
	    continue;
	}

	if (shown == nullptr || shown->loaded == nullptr) {
	    sLog.error ("Cannot find wallpaper for screen ", screen);
	    continue;
	}

	const auto& wallpaper = shown->loaded->wallpaper;

	// bind the wallpaper's FBO to read from it directly
	// this is more reliable than the default framebuffer on some drivers (NVIDIA/Wayland)
	glBindFramebuffer (GL_FRAMEBUFFER, wallpaper->getWallpaperFramebuffer ());

	// ensure rendering is complete before reading
	glFinish ();

	// the scene target may be clamped below the canvas, and a video resizes it to its own size, so the
	// read is sized by the texture itself
	int readWidth = 0;
	int readHeight = 0;
	glBindTexture (GL_TEXTURE_2D, wallpaper->getWallpaperTexture ());
	glGetTexLevelParameteriv (GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &readWidth);
	glGetTexLevelParameteriv (GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &readHeight);
	const auto bufferSize = readWidth * readHeight * 3;
	auto* buffer = new uint8_t[bufferSize];

	// read the FBO data into the pixel buffer
	glPixelStorei (GL_PACK_ALIGNMENT, 1);
	if (GLEW_VERSION_4_5) {
	    glReadnPixels (0, 0, readWidth, readHeight, GL_RGB, GL_UNSIGNED_BYTE, bufferSize, buffer);
	} else {
	    glReadPixels (0, 0, readWidth, readHeight, GL_RGB, GL_UNSIGNED_BYTE, buffer);
	}

	// restore default framebuffer
	glBindFramebuffer (GL_FRAMEBUFFER, 0);

	if (const GLenum error = glGetError (); error != GL_NO_ERROR) {
	    sLog.error ("Cannot obtain pixel data for screen ", screen, ". OpenGL error: ", error);
	    delete[] buffer;
	    continue;
	}

	// Get the UV coordinates which define the visible portion based on scaling mode
	const auto [ustart, uend, vstart, vend] = wallpaper->getState ().getTextureUVs ();

	const bool border = shown->look.build.clamp == TextureFlags_ClampUVsBorder;

	captures.push_back (
	    { buffer, readWidth, readHeight, vpWidth, vpHeight, currentXOffset, ustart, uend, vstart, vend,
	      border ? std::optional (shown->look.padding) : std::nullopt }
	);

	if (viewport->single) {
	    currentXOffset += vpWidth;
	}
    }

    const auto extension = filename.extension ();
    const std::string extStr = extension.string ();

    const auto save = [captures, width, height, vflip, extStr, filename] () {
	auto* bitmap = new uint8_t[width * height * 3] { 0 };

	for (const auto& capture : captures) {
	    // copy pixels to bitmap, sampling from the UV-defined region
	    for (int y = 0; y < capture.vpHeight; y++) {
		for (int x = 0; x < capture.vpWidth; x++) {
		    // interpolate within the UV range to get source coordinates
		    const float u
			= capture.ustart + (static_cast<float> (x) / capture.vpWidth) * (capture.uend - capture.ustart);
		    const float v = capture.vstart
			+ (static_cast<float> (y) / capture.vpHeight) * (capture.vend - capture.vstart);

		    // convert UV to pixel coordinates in the source buffer
		    const int srcX = std::clamp (static_cast<int> (u * capture.readWidth), 0, capture.readWidth - 1);
		    const int srcY = std::clamp (static_cast<int> (v * capture.readHeight), 0, capture.readHeight - 1);
		    const int srcIdx = (srcY * capture.readWidth + srcX) * 3;

		    const int xfinal = x + capture.xoffset;
		    // FBO content is not flipped like default framebuffer, so invert vflip logic
		    const int yfinal = vflip ? y : (capture.vpHeight - y - 1);

		    if (yfinal >= 0 && yfinal < height && xfinal >= 0 && xfinal < width) {
			const bool outside = u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f;
			auto* pixel = bitmap + static_cast<ptrdiff_t> (yfinal * width + xfinal) * 3;

			for (int i = 0; i < 3; i++) {
			    pixel[i] = outside && capture.padding.has_value ()
				? static_cast<uint8_t> (*capture.padding >> (16 - 8 * i))
				: capture.buffer[srcIdx + i];
			}
		    }
		}
	    }
	    delete[] capture.buffer;
	}

	if (extStr == ".bmp") {
	    stbi_write_bmp (filename.c_str (), width, height, 3, bitmap);
	} else if (extStr == ".png") {
	    stbi_write_png (filename.c_str (), width, height, 3, bitmap, width * 3);
	} else if (extStr == ".jpg" || extStr == ".jpeg") {
	    stbi_write_jpg (filename.c_str (), width, height, 3, bitmap, 100);
	}

	delete[] bitmap;
    };

    // an off-screen run exits right after the screenshot, so the file must be complete by then
    if (this->m_context.settings.render.headless) {
	save ();
    } else {
	// Offload pixel processing and saving to a background thread to avoid hitches
	std::thread (save).detach ();
    }
}

void WallpaperApplication::setupOutput () {
    if (this->m_context.settings.render.headless) {
#ifdef ENABLE_HEADLESS
	this->m_videoDriver = std::make_unique<Render::Drivers::HeadlessOpenGLDriver> (this->m_context, *this);
	this->m_fullScreenDetector = std::make_unique<Render::Drivers::Detectors::FullScreenDetector> (this->m_context);
	return;
#else
	sLog.exception ("--headless needs EGL, which this build was compiled without");
#endif /* ENABLE_HEADLESS */
    }

    const char* XDG_SESSION_TYPE = getenv ("XDG_SESSION_TYPE");

    if (!XDG_SESSION_TYPE) {
	sLog.exception (
	    "Cannot read environment variable XDG_SESSION_TYPE, window server detection failed. Please ensure proper "
	    "values are set"
	);
    }

    sLog.debug ("Checking for window servers: ");

    for (const auto& windowServer : sVideoFactories.getRegisteredDrivers ()) {
	sLog.debug ("\t", windowServer);
    }

    this->m_videoDriver = sVideoFactories.createVideoDriver (
	this->m_context.settings.render.mode, XDG_SESSION_TYPE, this->m_context, *this
    );
    this->m_fullScreenDetector
	= sVideoFactories.createFullscreenDetector (XDG_SESSION_TYPE, this->m_context, *this->m_videoDriver);
}

void WallpaperApplication::setupAudio () {
    // ensure audioprocessing is required by any background, and we have it enabled
    const bool audioProcessingRequired
	= std::ranges::any_of (this->m_screens.loaded (), [] (const auto* loaded) -> bool {
	      return loaded->project->supportsAudioProcessing;
	  });

    if (audioProcessingRequired && this->m_context.settings.audio.audioprocessing) {
	this->m_audioRecorder
	    = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PulseAudioPlaybackRecorder> ();
    } else {
	this->m_audioRecorder = std::make_unique<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> ();
    }

    this->m_screens.setRecorder (*this->m_audioRecorder);

    if (this->m_context.settings.audio.automute) {
	m_audioDetector = std::make_unique<WallpaperEngine::Audio::Drivers::Detectors::PulseAudioPlayingDetector> (
	    this->m_context, *this->m_fullScreenDetector
	);
    } else {
	m_audioDetector = std::make_unique<WallpaperEngine::Audio::Drivers::Detectors::AudioPlayingDetector> (
	    this->m_context, *this->m_fullScreenDetector
	);
    }

    const bool playbackRequired
	= this->m_context.settings.audio.enabled
	&& std::ranges::any_of (this->m_screens.loaded (), [] (const auto* loaded) {
	       const auto& wallpaper = *loaded->project->wallpaper;
	       return wallpaper.template is<Scene> ()
		   && std::ranges::any_of (wallpaper.template as<Scene> ()->objects, [] (const auto& object) {
			  return object->template is<Sound> ();
		      });
	   });

    if (playbackRequired) {
	m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::SDLAudioDriver> (
	    this->m_context, *this->m_audioDetector, *this->m_audioRecorder
	);
    } else {
	m_audioDriver = std::make_unique<WallpaperEngine::Audio::Drivers::NullAudioDriver> (
	    this->m_context, *this->m_audioDetector, *this->m_audioRecorder
	);
    }

    // initialize audio context
    m_audioContext = std::make_unique<WallpaperEngine::Audio::AudioContext> (*m_audioDriver);
}

void WallpaperApplication::prepareOutputs () {
    // initialize render context
    m_renderContext
	= std::make_unique<WallpaperEngine::Render::RenderContext> (*m_videoDriver, *this, *this->m_mediaSource);

    for (const auto& screen : this->m_screens.all () | std::views::values) {
	if (screen.loaded != nullptr && screen.loaded->wallpaper == nullptr
	    && this->needsGpu (screen.loaded->project.get ())) {
	    const Screens::Scope scope (this->m_context, screen.look, this->m_audioRecorder.get ());
	    this->buildWallpaper (*screen.loaded, screen.look, screen);
	}
    }

    this->screensChanged ();
}

void WallpaperApplication::buildWallpaper (LoadedWallpaper& loaded, const Look& look, const Screens::Screen& screen) {
    this->ensureGL ();
    loaded.wallpaper = WallpaperEngine::Render::CWallpaper::fromWallpaper (
	*loaded.project->wallpaper, *this->m_renderContext, *this->m_audioContext, this->m_webHelper.get (),
	look.build.scaling, look.build.textureFlags ()
    );

    if (const auto bounds = this->spanBounds (screen); bounds.has_value ()) {
	loaded.wallpaper->setSpanInfo ({ .totalBounds = *bounds });
    }

    this->m_renderContext->releaseShaderCompilers ();
}

std::optional<glm::ivec4> WallpaperApplication::spanBounds (const Screens::Screen& screen) const {
    if (!screen.span) {
	return std::nullopt;
    }

    // Compute the bounding box of all viewports in this span group
    const auto& viewports = m_renderContext->getOutput ().getViewports ();
    int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;

    for (const auto& screenName : screen.outputs) {
	const auto vpIt = viewports.find (screenName);
	if (vpIt == viewports.end ()) {
	    sLog.error ("Span group screen not found: ", screenName);
	    continue;
	}
	const auto& vp = vpIt->second;
	const int x = vp->globalPosition.x;
	const int y = vp->globalPosition.y;
	const int w = vp->logicalSize.x;
	const int h = vp->logicalSize.y;
	sLog.debug (
	    "SPAN DEBUG spanBounds: screen '", screenName, "' globalPos=(", x, ",", y, ") logicalSize=", w, "x", h
	);
	minX = std::min (minX, x);
	minY = std::min (minY, y);
	maxX = std::max (maxX, x + w);
	maxY = std::max (maxY, y + h);
    }

    if (minX > maxX) {
	sLog.error ("No viewports found for span group");
	return std::nullopt;
    }

    sLog.debug ("SPAN DEBUG spanBounds: bounding box=(", minX, ",", minY, ",", maxX - minX, ",", maxY - minY, ")");
    return glm::ivec4 { minX, minY, maxX - minX, maxY - minY };
}

void WallpaperApplication::paintStill (
    const Render::Drivers::Output::OutputViewport& viewport, const std::span<uint32_t> pixels, const int width,
    const int height
) const {
    const auto* screen = this->m_screens.onOutput (viewport.name);

    if (screen == nullptr || screen->loaded == nullptr) {
	std::ranges::fill (pixels, screen != nullptr ? screen->look.emptyPixel () : 0xFF000000);
	return;
    }

    const auto& look = screen->look;
    const auto bounds = this->spanBounds (*screen);
    auto& picture = *screen->loaded->project->wallpaper->as<PictureWallpaper> ()->file;
    Render::WallpaperState state (look.build.scaling, look.build.clamp);
    state.setFit ({ .zoom = look.fit.zoom, .panX = look.fit.panX, .panY = look.fit.panY });
    state.updateState (bounds.value_or (glm::ivec4 (0, 0, width, height)), true, picture.width (), picture.height ());
    const auto uvs = bounds.has_value () ? state.getSpanUVs (*bounds, viewport.globalPosition, viewport.logicalSize)
					 : state.getTextureUVs ();
    Render::drawStillPicture (picture, uvs, look.build.textureFlags (), look.padding, look.cc, pixels, width, height);
}

void WallpaperApplication::drawStill (Render::Drivers::Output::OutputViewport* viewport) {
    auto* screen = this->m_screens.onOutput (viewport->name);
    const bool picture = screen != nullptr && (screen->loaded != nullptr || screen->look.color.has_value ());

    try {
	viewport->showPixels ([&] (const std::span<uint32_t> pixels, const int width, const int height) {
	    this->paintStill (*viewport, pixels, width, height);

	    if (picture) {
		screen->frames++;
	    }
	});
    } catch (const std::exception& e) {
	sLog.error (
	    "Cannot draw ", screen != nullptr ? screen->title : "nothing", " on ", viewport->name, ": ", e.what ()
	);
    }

    this->m_stillsDrawn = true;
}

WallpaperApplication::Drawn WallpaperApplication::toDraw (const std::string& output) const {
    const auto* screen = this->m_screens.onOutput (output);
    return screen != nullptr ? Drawn { .load = screen->loaded != nullptr ? screen->loaded->id : 0,
				       .fit = screen->look.fit,
				       .cc = screen->look.cc,
				       .padding = screen->look.padding,
				       .color = screen->look.color,
				       .transition = screen->change != nullptr }
			     : Drawn {};
}

void WallpaperApplication::redrawChanged () {
    for (const auto& output : this->m_videoDriver->getOutput ().getViewports () | std::views::keys) {
	const auto now = this->toDraw (output);

	if (const auto [last, first] = this->m_drawn.try_emplace (output, now); first || last->second != now) {
	    last->second = now;
	    this->m_videoDriver->requestRedraw (output);
	}
    }
}

void WallpaperApplication::settleStills () {
    this->m_stillsDrawn = false;

    for (const auto* loaded : this->m_screens.loaded ()) {
	if (loaded->project->wallpaper->is<PictureWallpaper> ()) {
	    loaded->project->wallpaper->as<PictureWallpaper> ()->file->dropPixels ();
	}
    }

    if (this->needsGpu ()) {
	return;
    }

    // a transition ended in this pass: the CPU draws where it ran first, and OpenGL goes after that
    this->m_stillsDrawn = std::ranges::any_of (
	this->m_videoDriver->getOutput ().getViewports () | std::views::keys, [this] (const std::string& output) {
	    const auto last = this->m_drawn.find (output);
	    return last != this->m_drawn.end () && last->second.transition && !this->toDraw (output).transition;
	}
    );

    if (!this->m_stillsDrawn) {
	this->m_renderContext->releaseGL ();
	this->m_videoDriver->releaseGL ();
	this->evictResidentPages ();
    }
}

void WallpaperApplication::setupOpenGLDebugging () {
#if !NDEBUG
    glDebugMessageCallback (CustomGLDebugCallback, nullptr);
    glEnable (GL_DEBUG_OUTPUT_SYNCHRONOUS);
#endif
}

void WallpaperApplication::setup () {
    this->setupOutput ();
    this->setupAudio ();
    this->prepareOutputs ();
    this->setupApi ();

    if (this->m_context.settings.general.dumpStructure) {
	auto prettyPrinter = Data::Dumpers::StringPrinter ();

	for (const auto* loaded : this->m_screens.loaded ()) {
	    prettyPrinter.printWallpaper (*loaded->project->wallpaper);
	}

	std::cout << prettyPrinter.str () << std::endl;
    }

#if DEMOMODE
    // ensure only one background is running so everything can be properly caught
    if (this->m_screens.loaded ().size () > 1) {
	sLog.exception ("Demo mode only supports one background");
    }

    int width = this->m_screens.loaded ().front ()->wallpaper->getWidth ();
    int height = this->m_screens.loaded ().front ()->wallpaper->getHeight ();
    std::vector<uint8_t> pixels (width * height * 3);
    bool initialized = false;
    int frame = 0;
#endif /* DEMOMODE */
}

bool WallpaperApplication::pauseWanted () const {
    // a still picture has nothing to pause, and resting would make it miss a new screen
    return this->m_context.state.general.keepRunning && this->needsGpu ()
	&& (this->m_screens.allHeld ()
	    || (this->fullscreenBehaviorInEffect () == FullscreenBehavior::Pause
		&& this->m_fullScreenDetector->anythingFullscreen ()));
}

void WallpaperApplication::driverServiced () {
    if (this->m_videoDriver->closeRequested ()) {
	sLog.out ("Stop requested by driver");
	this->m_context.state.general.keepRunning = false;
    }

    if (this->m_stillsDrawn) {
	this->settleStills ();
    }
}

void WallpaperApplication::render () {
    static time_t seconds;
    static struct tm* timeinfo;

    this->m_openedFile.reset ();
    this->redrawChanged ();

    if (this->m_isPaused) {
	// asked before the wait, so a resume takes effect in the pass that received it
	const bool stay = this->pauseWanted ();

	if (stay) {
	    m_videoDriver->waitPaused ();
	    this->driverServiced ();
	}

	// a paused wallpaper's clock stands still for as long as this lasts
	this->m_screens.tick (m_videoDriver->getRenderTime ());

	if (stay) {
	    return;
	}
	this->m_screens.setSuspended (false);

	// account for paused duration in playlist timers
	const auto pausedNow = std::chrono::steady_clock::now ();
	const auto pausedDuration = pausedNow - this->m_pauseStart;

	for (auto& [_, playlist] : this->m_activePlaylists) {
	    if (!playlist.definition.settings.updateOnPause) {
		playlist.nextSwitch += pausedDuration;
		playlist.lastUpdate += pausedDuration;
	    }
	}

	this->m_isPaused = false;
    } else {
	// update g_Daytime
	time (&seconds);
	timeinfo = localtime (&seconds);
	g_Daytime = static_cast<float> ((timeinfo->tm_hour * 60) + timeinfo->tm_min) / (24.0f * 60.0f);

	{
	    const float scale = this->m_screens.first ().look.run.speed;
	    const float rt = m_videoDriver->getRenderTime ();
	    this->m_screens.tick (rt);

	    static const bool s_timeStats = getenv ("LWE_TIMESTATS") != nullptr;
	    if (s_timeStats) {
		using clk = std::chrono::steady_clock;
		static const clk::time_point s_wall0 = clk::now ();
		static float s_g0 = g_Time;
		static float s_rt0 = rt;
		static uint64_t s_frames = 0;
		static double s_lastLog = 0.0;
		s_frames++;
		const double wall = std::chrono::duration<double> (clk::now () - s_wall0).count ();
		if (wall - s_lastLog >= 5.0) {
		    const double gAdv = g_Time - s_g0;
		    const double rtAdv = rt - s_rt0;
		    sLog.out (
			"LWE-TIMESTATS wall=", static_cast<float> (wall), " g_Time_adv=", static_cast<float> (gAdv),
			" renderTime_adv=", static_cast<float> (rtAdv), " scale=", scale,
			" ratio_g_wall=", static_cast<float> (gAdv / wall),
			" ratio_rt_wall=", static_cast<float> (rtAdv / wall), " frames=", s_frames
		    );
		    s_lastLog = wall;
		}
	    }
	}
	{
	    ZoneScopedN ("inputs");
	    // update audio recorder
	    m_audioDriver->update ();
	    // update the media source
	    m_mediaSource->update ();
	    // update input information
	    m_videoDriver->getInputContext ().update ();
	}
	// process driver events
	m_videoDriver->dispatchEventQueue ();
	this->driverServiced ();

#if DEMOMODE
	// wait for a full render cycle before actually starting
	// this gives some extra time for video and web decoders to set themselves up
	// because of size changes
	if (m_videoDriver->getFrameCounter () > (uint32_t)this->m_context.settings.render.maximumFPS) {
	    if (!initialized) {
		width = this->m_screens.loaded ().front ()->wallpaper->getWidth ();
		height = this->m_screens.loaded ().front ()->wallpaper->getHeight ();
		pixels.reserve (width * height * 3);
		init_encoder ("output.webm", width, height);
		initialized = true;
	    }

	    glBindFramebuffer (
		GL_FRAMEBUFFER, this->m_screens.loaded ().front ()->wallpaper->getWallpaperFramebuffer ()
	    );

	    glPixelStorei (GL_PACK_ALIGNMENT, 1);
	    glReadPixels (0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data ());
	    write_video_frame (pixels.data ());
	    frame++;

	    // stop after the given framecount
	    if (frame >= FRAME_COUNT) {
		this->m_context.state.general.keepRunning = false;
	    }
	}
#endif /* DEMOMODE */
	if (this->pauseWanted ()) {
	    this->m_isPaused = true;
	    this->m_pauseStart = std::chrono::steady_clock::now ();

	    this->m_screens.setSuspended (true);
	    return;
	}
    }

    this->updatePlaylists ();

    if (!this->m_context.settings.screenshot.take || this->m_screenShotTaken == true) {
	return;
    }

    if (this->m_videoDriver->getFrameCounter () < this->m_nextFrameScreenshot) {
	return;
    }

    this->takeScreenshot (this->m_context.settings.screenshot.path);
    this->m_screenShotTaken = true;

    if (this->m_context.settings.render.headless && this->m_context.settings.render.frameStream.empty ()) {
	sLog.out ("Screenshot saved, stopping");
	this->m_context.state.general.keepRunning = false;
    }
}

void WallpaperApplication::cleanup () {
    sLog.out ("Stopping");

#if DEMOMODE
    close_encoder ();
#endif /* DEMOMODE */

    SDL_Quit ();
}

void WallpaperApplication::setupApi () {
    if (!this->m_context.settings.general.apiSocket) {
	return;
    }

    this->m_commandServer = std::make_unique<Api::CommandServer> (Api::CommandServer::defaultSocketPath ());

    // Loud failure is the point: if another engine already owns the socket, refusing to
    // start beats silently receiving commands meant for it (single-instance guard).
    if (!this->m_commandServer->listen ()) {
	sLog.exception ("Cannot start the API command socket: ", this->m_commandServer->error ());
    }

    sLog.out ("API listening on ", Api::CommandServer::defaultSocketPath ().string ());
}

std::vector<int> WallpaperApplication::getApiWakeFds () const {
    if (this->m_commandServer == nullptr || !this->m_commandServer->isListening ()) {
	return {};
    }

    return this->m_commandServer->fds ();
}

void WallpaperApplication::processApiRequests () {
    if (this->m_commandServer == nullptr) {
	return;
    }

    for (const auto& request : this->m_commandServer->drain ()) {
	const auto outcome = Api::CommandDispatcher::parse (request.line);

	if (!outcome.command.has_value ()) {
	    this->m_commandServer->respond (request.client, outcome.errorResponse);
	    continue;
	}

	try {
	    this->handleApiCommand (request.client, *outcome.command);
	} catch (const nlohmann::json::exception& e) {
	    // a field of the wrong type earns a refusal, never a dead daemon
	    sLog.error ("API: ", outcome.command->cmd, " refused: ", e.what ());
	    this->m_commandServer->respond (
		request.client,
		Api::CommandDispatcher::failure (outcome.command->id, std::string ("malformed args: ") + e.what ())
	    );
	}

	// every verb that changes durable state re-persists it; readers/diagnostics do not
	static const std::set<std::string> MUTATING_VERBS = { "show",
							      "clear",
							      "pause",
							      "resume",
							      "set-fps",
							      "set-speed",
							      "set-volume",
							      "set-mouse",
							      "set-audio",
							      "set-parallax",
							      "set-particles",
							      "set-fullscreen",
							      "set-fullscreen-ignore",
							      "set-tuning",
							      "set-app-conditions",
							      "set-fit" };

	if (MUTATING_VERBS.find (outcome.command->cmd) != MUTATING_VERBS.end ()) {
	    this->persistRuntimeState ();
	}
    }
}

void WallpaperApplication::handleApiCommand (int client, const Api::Command& command) {
    if (command.cmd == "status") {
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, this->apiStatus ()));
	return;
    }

    if (command.cmd == "quit") {
	// respond first: once keepRunning drops the loop unwinds and never drains again
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id));
	sLog.out ("API: quit requested by client");
	this->markBootSurvived (true);
	this->m_context.state.general.keepRunning = false;
	return;
    }

    if (command.cmd == "show") {
	this->apiShow (client, command.id, command.args.value ("id", ""), command.args);
	return;
    }

    if (command.cmd == "clear") {
	const auto edited = this->editScreens (this->m_screens.select (command.args), [] (Look& look) {
	    look.build.path.clear ();
	    look.color.reset ();
	    look.show = {};
	});

	this->m_commandServer->respond (
	    client,
	    edited ? Api::CommandDispatcher::done (command.id)
		   : Api::CommandDispatcher::failure (command.id, edited.error ())
	);
	return;
    }

    if (command.cmd == "set-skip") {
	// Diagnostic scalpel: the scene render loop consults debug.skipObjects per
	// frame, so this takes effect on the next frame with no rebuild. Scene-scoped
	// by design - apiShow clears it, since object ids collide across scenes.
	const auto skips = command.args["ids"].get<std::vector<int>> ();

	if (const auto edited = this->editScreens (
		this->m_screens.select (command.args), [&skips] (Look& look) { look.run.skipObjects = skips; }
	    );
	    !edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	sLog.out ("API: render skip set to ", skips.size (), " object id(s)");
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::done (command.id, { { "skipped", skips.size () } })
	);
	return;
    }

    if (command.cmd == "set-fit") {
	this->apiSetFit (client, command.id, command.args);
	return;
    }

    if (command.cmd == "ping") {
	this->m_lastPing = std::chrono::steady_clock::now ();
	this->m_pingSeen = true;

	if (this->m_releaseReason == ReleaseReason::Deadman) {
	    if (const auto acquired = this->apiAcquireOutputs (); !acquired) {
		sLog.error ("API: ping-triggered re-acquire failed: ", acquired.error ());
	    }
	}

	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "pong", true } }));
	return;
    }

    if (command.cmd == "pause" || command.cmd == "resume") {
	const bool paused = command.cmd == "pause";
	const auto names = this->m_screens.select (command.args);

	if (!names) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, names.error ()));
	    return;
	}

	this->makeAnyViewportCurrent ();
	this->m_screens.setPaused (*names, paused);
	sLog.out ("API: manual pause ", paused ? "SET" : "CLEARED", " by verb");
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "paused", paused } }));
	return;
    }

    if (command.cmd == "set-fps") {
	// the frame cap. Live for the GL path (the driver recomputes its budget every
	// pass); a CEF wallpaper's windowless_frame_rate is fixed at browser creation,
	// so web scenes adopt the new cap on their next show, not mid-scene.
	const auto fps = command.args["fps"].get<int> ();
	this->m_context.settings.render.maximumFPS = fps;
	sLog.out ("API: fps cap set to ", fps);
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "fps", fps } }));
	return;
    }

    if (command.cmd == "set-speed") {
	const auto speed = command.args["speed"].get<float> ();

	if (const auto edited = this->editScreens (
		this->m_screens.select (command.args), [speed] (Look& look) { look.setSpeed (speed); }
	    );
	    !edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	sLog.out ("API: speed set to ", speed);
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "speed", speed } }));
	return;
    }

    if (command.cmd == "set-tuning") {
	if (command.args.contains ("classic_k")) {
	    g_LweClassicDivisor = std::clamp (command.args["classic_k"].get<float> (), 0.01f, 1000.0f);
	}
	if (command.args.contains ("classic_exp")) {
	    g_LweFalloffExp = std::clamp (command.args["classic_exp"].get<float> (), 0.5f, 6.0f);
	}
	if (command.args.contains ("audio_gain")) {
	    g_LweAudioGain = std::clamp (command.args["audio_gain"].get<float> (), 0.1f, 20.0f);
	}
	if (command.args.contains ("audio_smooth")) {
	    g_LweAudioSmoothMs = std::clamp (command.args["audio_smooth"].get<float> (), 0.0f, 500.0f);
	}
	sLog.out (
	    "API: tuning classic_k=", g_LweClassicDivisor, " classic_exp=", g_LweFalloffExp,
	    " audio_gain=", g_LweAudioGain, " audio_smooth=", g_LweAudioSmoothMs
	);
	this->m_commandServer->respond (
	    client,
	    Api::CommandDispatcher::done (
		command.id,
		{ { "classic_k", g_LweClassicDivisor },
		  { "classic_exp", g_LweFalloffExp },
		  { "audio_gain", g_LweAudioGain },
		  { "audio_smooth", g_LweAudioSmoothMs } }
	    )
	);
	return;
    }

    if (command.cmd == "set-volume") {
	const auto volume = command.args["volume"].get<int> ();

	if (const auto edited = this->editScreens (
		this->m_screens.select (command.args), [volume] (Look& look) { look.volume = volume; }
	    );
	    !edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	sLog.out ("API: volume set to ", volume);
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "volume", volume } }));
	return;
    }

    if (command.cmd == "set-mouse") {
	const auto enabled = command.args["enabled"].get<bool> ();

	if (const auto edited = this->editScreens (
		this->m_screens.select (command.args), [enabled] (Look& look) { look.run.mouse = enabled; }
	    );
	    !edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	sLog.out ("API: mouse input ", enabled ? "ENABLED" : "DISABLED");
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "mouse", enabled } }));
	return;
    }

    if (command.cmd == "set-audio") {
	const auto enabled = command.args["enabled"].get<bool> ();

	if (const auto edited = this->editScreens (
		this->m_screens.select (command.args), [enabled] (Look& look) { look.run.audioProcessing = enabled; }
	    );
	    !edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	sLog.out ("API: audio processing ", enabled ? "ENABLED" : "DISABLED");
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "audio", enabled } }));
	return;
    }

    if (command.cmd == "set-instrument") {
	// Only PURE LOG GATES are in the registry. A switch that decides what gets BUILT keeps
	// reading the environment, because flipping it mid-process would disagree with objects
	// already constructed - the reply says so rather than silently accepting a no-op.
	const auto name = command.args["name"].get<std::string> ();
	const auto enabled = command.args["enabled"].get<bool> ();
	if (!Logging::instrumentKnown (name)) {
	    this->m_commandServer->respond (
		client,
		Api::CommandDispatcher::failure (
		    command.id,
		    name
			+ " is not a runtime-settable instrument (it is read "
			  "at launch, or it gates something built at scene load)"
		)
	    );
	    return;
	}
	Logging::instrumentSet (name, enabled);
	sLog.out ("API: instrument ", name, enabled ? " ENABLED" : " DISABLED");
	this->m_commandServer->respond (
	    client,
	    Api::CommandDispatcher::done (
		command.id,
		{ { "instrument", name }, { "enabled", enabled }, { "instruments", Logging::instrumentsEnabled () } }
	    )
	);
	return;
    }

    if (command.cmd == "set-parallax") {
	// genuinely live: the three readers (CImage::updateScreenSpacePosition,
	// CParticle::applyParallaxToModelMatrix, CScene::renderFrame) all consult it
	// per frame, so nothing needs rebuilding
	const auto enabled = command.args["enabled"].get<bool> ();

	if (const auto edited = this->editScreens (
		this->m_screens.select (command.args), [enabled] (Look& look) { look.run.parallax = enabled; }
	    );
	    !edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	sLog.out ("API: parallax ", enabled ? "ENABLED" : "DISABLED");
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, { { "parallax", enabled } }));
	return;
    }

    if (command.cmd == "set-overlay") {
	std::optional<std::string> text;
	std::optional<Render::OverlayLabel::Corner> corner;
	std::optional<bool> visible;

	if (command.args.contains ("text")) {
	    text = command.args["text"].get<std::string> ();
	}
	if (command.args.contains ("corner")) {
	    corner = Render::OverlayLabel::cornerFromName (command.args["corner"].get<std::string> ());
	}
	if (command.args.contains ("visible")) {
	    visible = command.args["visible"].get<bool> ();
	}

	const bool wasShown = Render::OverlayLabel::shown ();
	Render::OverlayLabel::set (text, corner, visible);

	// still pictures are drawn without OpenGL, which the label needs
	if (wasShown != Render::OverlayLabel::shown () && this->m_releaseReason == ReleaseReason::Live) {
	    Screens::Looks stills;

	    for (const auto& [name, screen] : this->m_screens.all ()) {
		if (screen.loaded == nullptr || screen.loaded->project->wallpaper->is<PictureWallpaper> ()) {
		    stills.emplace (name, screen.look);
		}
	    }

	    if (const auto changed = this->changeScreens (stills, true); !changed) {
		sLog.error ("API: the overlay label can't be drawn: ", changed.error ());
	    }
	}

	const auto state = Render::OverlayLabel::current ();
	this->m_commandServer->respond (
	    client,
	    Api::CommandDispatcher::done (
		command.id,
		{ { "visible", state.visible },
		  { "corner", Render::OverlayLabel::cornerName (state.corner) },
		  { "text", state.text } }
	    )
	);
	return;
    }

    if (command.cmd == "set-particles") {
	// NOT live in the same sense: the flag is read while the scene is BUILT
	// (CScene skips creating particle systems entirely), so the current wallpaper
	// has to be rebuilt for the change to show. Honest about it in the reply.
	const auto enabled = command.args["enabled"].get<bool> ();
	const auto before = this->m_screens.loaded ();
	const auto edited = this->editScreens (this->m_screens.select (command.args), [enabled] (Look& look) {
	    look.build.particles = enabled;
	});

	if (!edited) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, edited.error ()));
	    return;
	}

	const bool rebuilt = before != this->m_screens.loaded ();
	sLog.out ("API: particles ", enabled ? "ENABLED" : "DISABLED", rebuilt ? " (scene rebuilt)" : "");
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::done (command.id, { { "particles", enabled }, { "rebuilt", rebuilt } })
	);
	return;
    }

    if (command.cmd == "set-fullscreen-ignore") {
	std::vector<std::string> ignores;

	for (const auto& entry : command.args["app_ids"]) {
	    ignores.push_back (entry.get<std::string> ());
	}

	this->m_context.settings.render.fullscreenPauseIgnoreAppIds = ignores;

	if (this->m_fullScreenDetector) {
	    this->m_fullScreenDetector->recomputeRelevance ();
	}

	sLog.out ("API: fullscreen ignore-list replaced - ", ignores.size (), " app id(s)");
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::done (command.id, { { "count", ignores.size () } })
	);
	return;
    }

    if (command.cmd == "set-fullscreen") {
	const auto parsed = parseFullscreenBehavior (command.args["behavior"].get<std::string> ());

	if (!parsed.has_value ()) {
	    this->m_commandServer->respond (
		client, Api::CommandDispatcher::failure (command.id, "behavior must be off, pause or stop")
	    );
	    return;
	}

	this->m_context.settings.render.fullscreenBehavior = *parsed;
	// keep the launch default in step so a later show that OMITS the arg does not
	// resurrect the old policy
	this->m_launchPolicy.fullscreenBehavior = *parsed;
	sLog.out ("API: fullscreen behavior set to ", fullscreenBehaviorName (*parsed));
	this->m_commandServer->respond (
	    client,
	    Api::CommandDispatcher::done (command.id, { { "fullscreen_behavior", fullscreenBehaviorName (*parsed) } })
	);
	return;
    }

    if (command.cmd == "set-app-conditions") {
	auto& cond = this->m_appCondition;
	cond.names.clear ();

	if (command.args.contains ("names")) {
	    for (const auto& entry : command.args["names"]) {
		cond.names.push_back (entry.get<std::string> ());
	    }
	}

	cond.behavior = command.args["behavior"].get<std::string> ();
	// zero the poll clock so the new conditions are evaluated on the next pass,
	// not up to a full poll interval later
	cond.lastPoll = {};
	sLog.out ("API: app conditions set - ", cond.names.size (), " name(s), behavior ", cond.behavior);
	this->m_commandServer->respond (
	    client,
	    Api::CommandDispatcher::done (
		command.id, { { "count", cond.names.size () }, { "behavior", cond.behavior } }
	    )
	);
	return;
    }

    if (command.cmd == "release-outputs" || command.cmd == "acquire-outputs") {
	// audit trail: these two verbs blank or restore the user's desktop, so the log
	// must be able to answer "who asked for that" after the fact
	sLog.out ("API: ", command.cmd, " requested by ", Api::CommandServer::peerDescription (client));

	const auto outcome = command.cmd == "release-outputs" ? this->apiReleaseOutputs (ReleaseReason::Verb)
							      : this->apiAcquireOutputs ();

	if (outcome) {
	    this->m_commandServer->respond (
		client,
		Api::CommandDispatcher::done (
		    command.id, { { "outputs", this->m_releaseReason == ReleaseReason::Live ? "live" : "released" } }
		)
	    );
	} else {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (command.id, outcome.error ()));
	}

	return;
    }

    if (command.cmd == "list-objects") {
	nlohmann::json result = nlohmann::json::object ();
	nlohmann::json objects = nlohmann::json::array ();

	for (const auto* loaded : this->m_screens.loaded ()) {
	    const auto& project = loaded->project;

	    if (!project->wallpaper->is<Scene> ()) {
		continue;
	    }

	    for (const auto& object : project->wallpaper->as<Scene> ()->objects) {
		if (object == nullptr) {
		    continue;
		}

		nlohmann::json entry = { { "id", object->id }, { "name", object->name } };

		// image and text objects carry their effect chain; ids here drive show's skip_effects
		if (const auto* image = effectImage (*object)) {
		    nlohmann::json effects = nlohmann::json::array ();

		    for (const auto& effect : image->effects) {
			if (effect != nullptr) {
			    effects.push_back ({ { "id", effect->id }, { "name", effect->name } });
			}
		    }

		    if (!effects.empty ()) {
			entry["effects"] = effects;
		    }
		}

		objects.push_back (entry);
	    }

	    break; // the first screen with a scene speaks for the rest
	}

	result["objects"] = objects;
	result["skipped"] = this->m_screens.first ().look.run.skipObjects;
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (command.id, result));
	return;
    }

    // unreachable while the dispatcher's verb whitelist matches this chain; loud if they drift
    this->m_commandServer->respond (
	client, Api::CommandDispatcher::failure (command.id, "verb accepted but not implemented: " + command.cmd)
    );
}

nlohmann::json WallpaperApplication::apiStatus () const {
    const auto uptime
	= std::chrono::duration_cast<std::chrono::seconds> (std::chrono::steady_clock::now () - this->m_startTime);

    // the fields older than `screens` describe the first screen; a command without `screens` makes all of them equal
    const auto& first = this->m_screens.first ();
    const auto& look = first.look;
    const auto screens = this->m_screens.status ();

    nlohmann::json result = nlohmann::json::object ();
    result["api"] = 1;
    result["version"] = LWE_VERSION;
    result["pid"] = getpid ();
    result["uptime_s"] = uptime.count ();
    result["restore_refused"] = this->m_bootGuard.restoreRefused ();
    result["screens"] = screens;
    result["manual_pause"] = this->m_screens.allPaused ();
    result["classic_k"] = g_LweClassicDivisor;
    result["classic_exp"] = g_LweFalloffExp;
    result["audio_gain"] = g_LweAudioGain;
    result["audio_smooth"] = g_LweAudioSmoothMs;
    result["clients"] = this->m_commandServer->clientCount ();
    result["cc"] = { look.cc.x, look.cc.y, look.cc.z, look.cc.w };
    // a running-apps pause is reported as speed 0
    result["speed"] = this->m_screens.frozen () ? 0.0f : look.run.speed;

    result["current"] = { { "id", look.show.id.empty () ? look.build.path.filename ().string () : look.show.id },
			  { "ui_id", look.show.uiId },
			  { "title", first.title } };
    result["outputs"] = { { "state", this->m_releaseReason == ReleaseReason::Live ? "live" : "released" },
			  { "reason",
			    this->m_releaseReason == ReleaseReason::Deadman            ? "deadman"
				: this->m_releaseReason == ReleaseReason::Verb         ? "verb"
				: this->m_releaseReason == ReleaseReason::Fullscreen   ? "fullscreen"
				: this->m_releaseReason == ReleaseReason::AppCondition ? "app"
										       : "" },
			  { "deadman_s", this->m_deadmanSeconds },
			  { "ping_seen", this->m_pingSeen } };

    result["app_condition"] = { { "behavior", this->m_appCondition.behavior },
				{ "count", this->m_appCondition.names.size () },
				{ "engaged", this->m_appCondition.pauseEngaged || this->appConditionStopEngaged () } };
    result["volume"] = look.volume;
    result["audio_processing"] = look.run.audioProcessing;
    result["mouse"] = look.run.mouse;
    result["automute"] = this->m_context.settings.audio.automute;
    result["fps"] = this->m_context.settings.render.maximumFPS;
    result["frames"] = this->m_videoDriver != nullptr ? this->m_videoDriver->getFrameCounter () : 0;
    result["graphics"] = this->m_renderContext->graphics ();
    result["parallax"] = look.run.parallax;
    result["particles"] = look.build.particles;
    {
	const auto overlay = Render::OverlayLabel::current ();
	result["overlay"] = { { "visible", overlay.visible && !overlay.text.empty () },
			      { "corner", Render::OverlayLabel::cornerName (overlay.corner) } };
    }
    result["fullscreen_ignore"] = this->m_context.settings.render.fullscreenPauseIgnoreAppIds;
    result["fullscreen_behavior"] = fullscreenBehaviorName (this->m_context.settings.render.fullscreenBehavior);
    // which log instruments are live right now (set-instrument). Launch-time switches are
    // NOT listed - they are not in the registry, precisely because they cannot be changed.
    result["instruments"] = Logging::instrumentsEnabled ();
    result["fullscreen_pause"] = this->m_context.settings.render.fullscreenBehavior != FullscreenBehavior::Off;
    // the quality switches this show set; empty = the launch value (the flag, else the environment)
    result["quality"] = { { "ssfactor", look.build.quality.ssfactor },
			  { "clampcomposites", look.build.quality.clampComposites },
			  { "texcomp", look.build.quality.texcomp },
			  { "texdetail", look.build.quality.texdetail } };
    const auto& config = Config::get ();
    result["config"] = {
	{ "LWE_SOCKET", { { "value", config.socket.value.string () }, { "source", config.socket.source } } },
	{ "LWE_SSFACTOR", { { "value", config.ssfactor.value }, { "source", config.ssfactor.source } } },
	{ "LWE_CLAMPCOMPOSITES",
	  { { "value", config.clampComposites.value }, { "source", config.clampComposites.source } } },
	{ "LWE_TEXCOMP", { { "value", config.texcomp.value }, { "source", config.texcomp.source } } },
	{ "LWE_TEXDETAIL",
	  { { "value", config.texdetailAuto.value ? "auto" : "full" }, { "source", config.texdetailAuto.source } } },
	{ "LWE_HWDEC", { { "value", config.hwdec.value }, { "source", config.hwdec.source } } },
	{ "LWE_CC",
	  { { "value", { first.launch.cc.x, first.launch.cc.y, first.launch.cc.z, first.launch.cc.w } },
	    { "source", config.cc.source } } },
	{ "LWE_TIMESCALE", { { "value", first.launch.run.speed }, { "source", config.timescale.source } } },
	{ "LWE_DEADMAN", { { "value", config.deadman.value }, { "source", config.deadman.source } } },
	{ "LWE_CLASSICK", { { "value", config.classicK.value }, { "source", config.classicK.source } } },
	{ "LWE_CLASSICEXP", { { "value", config.classicExp.value }, { "source", config.classicExp.source } } },
	{ "LWE_AUDIOGAIN", { { "value", config.audioGain.value }, { "source", config.audioGain.source } } },
	{ "LWE_AUDIOSMOOTH", { { "value", config.audioSmooth.value }, { "source", config.audioSmooth.source } } },
    };

    if (!screens.empty ()) {
	const auto& shown = screens.begin ().value ();
	result["scaling"] = shown["scaling"];
	result["clamp"] = shown["clamp"];
    }

    result["fit"] = Api::toJson (look.fit);

    return result;
}

std::optional<std::filesystem::path> WallpaperApplication::resolveLibraryBackground (const std::string& backgroundId) {
    // the lwe library first, then the Steam workshop; nothing else, and never a raw path
    std::vector<std::filesystem::path> roots;

    if (const char* dataHome = getenv ("XDG_DATA_HOME"); dataHome != nullptr) {
	roots.emplace_back (std::filesystem::path (dataHome) / "lwe" / "wallpapers");
    }

    if (const char* home = getenv ("HOME"); home != nullptr) {
	roots.emplace_back (std::filesystem::path (home) / ".local" / "share" / "lwe" / "wallpapers");
    }

    for (const auto& root : roots) {
	const auto candidate = root / backgroundId;

	if (std::filesystem::is_directory (candidate) && std::filesystem::exists (candidate / "project.json")) {
	    return candidate;
	}
    }

    try {
	// 431960 = Wallpaper Engine's app id, same value translateBackground uses
	return Steam::FileSystem::workshopDirectory (431960, backgroundId);
    } catch (const std::exception&) {
	return std::nullopt;
    }
}

void WallpaperApplication::apiShow (
    int client, int64_t requestId, const std::string& backgroundId, const nlohmann::json& args
) {
    const bool file = args.contains ("path");

    if (this->m_bootGuard.holdsShow (args)) {
	this->m_commandServer->respond (client, Api::CommandDispatcher::done (requestId, { { "held", true } }));
	return;
    }

    const auto names = this->m_screens.select (args);

    if (!names) {
	this->m_commandServer->respond (client, Api::CommandDispatcher::failure (requestId, names.error ()));
	return;
    }

    const bool plainColor = args.contains ("color");
    const auto path = file ? std::optional<std::filesystem::path> (args["path"].get<std::string> ())
	: plainColor       ? std::optional<std::filesystem::path> ("")
			   : resolveLibraryBackground (backgroundId);

    if (!path.has_value ()) {
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::failure (requestId, "background not found in library: " + backgroundId)
	);
	return;
    }

    if (file) {
	auto opened = PictureFile::open (*path);

	if (!opened.has_value ()) {
	    this->m_commandServer->respond (
		client,
		Api::CommandDispatcher::failure (requestId, "cannot show " + path->string () + ": " + opened.error ())
	    );
	    return;
	}

	this->m_openedFile = std::move (*opened);
    } else if (!plainColor && !this->preflightWallpaper (path->string ())) {
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::failure (requestId, "background failed preflight: " + backgroundId)
	);
	return;
    }

    if (this->m_releaseReason != ReleaseReason::Live) {
	if (const auto acquired = this->apiAcquireOutputs (); !acquired) {
	    this->m_commandServer->respond (client, Api::CommandDispatcher::failure (requestId, acquired.error ()));
	    return;
	}
    }

    if (!this->makeAnyViewportCurrent ()) {
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::failure (requestId, "no active viewport to switch on")
	);
	return;
    }

    this->m_commandServer->respond (client, Api::CommandDispatcher::accepted (requestId));

    Screens::Looks looks;

    for (const auto& name : *names) {
	// a span group keeps the wallpaper it was launched with
	if (const auto& screen = this->m_screens.all ().at (name); !screen.span) {
	    looks.emplace (name, screen.look.shown (screen.launch, *path, args));
	}
    }

    const auto transition
	= args.contains ("transition") ? Transition::fromJson (args["transition"]) : std::optional<Transition> {};

    if (const auto shown = this->changeScreens (looks, true, transition); !shown) {
	sLog.error (
	    "API: show failed for ", plainColor ? args["color"].get<std::string> () : path->string (), ": ",
	    shown.error (), "; nothing changed"
	);
	this->m_commandServer->respond (
	    client, Api::CommandDispatcher::failure (requestId, "show failed: " + shown.error ())
	);
	return;
    }

    if (!args.contains ("screens")) {
	this->applyShowPolicy (args);
    }

    if (this->m_bootGuard.release (args, true)) {
	// the held playlist timers run a full delay from the release, not from the boot
	const auto now = std::chrono::steady_clock::now ();

	for (auto& [_, playlist] : this->m_activePlaylists) {
	    const uint32_t delayMinutes = std::max<uint32_t> (1, playlist.definition.settings.delayMinutes);
	    playlist.nextSwitch = now + std::chrono::minutes (delayMinutes);
	}
    }

    this->m_commandServer->respond (
	client,
	Api::CommandDispatcher::done (
	    requestId,
	    plainColor ? nlohmann::json { { "color", args["color"] } } : nlohmann::json { { "path", path->string () } }
	)
    );
}

void WallpaperApplication::applyShowPolicy (const nlohmann::json& args) {
    this->m_context.settings.audio.automute = args.value ("automute", this->m_launchPolicy.automute);
    auto& behavior = this->m_context.settings.render.fullscreenBehavior;
    behavior = this->m_launchPolicy.fullscreenBehavior;

    if (args.contains ("fullscreen_pause")) {
	behavior = args["fullscreen_pause"].get<bool> () ? FullscreenBehavior::Pause : FullscreenBehavior::Off;
    }

    if (args.contains ("fullscreen_behavior")) {
	behavior = parseFullscreenBehavior (args["fullscreen_behavior"].get<std::string> ()).value_or (behavior);
    }
}

void WallpaperApplication::apiSetFit (int client, int64_t requestId, const nlohmann::json& args) {
    auto names = this->m_screens.select (args);

    if (!names) {
	this->m_commandServer->respond (client, Api::CommandDispatcher::failure (requestId, names.error ()));
	return;
    }

    // a push that names its wallpaper must not land the window on a scene swapped in since
    if (args.contains ("id")) {
	const auto id = args["id"].get<std::string> ();
	std::erase_if (*names, [&] (const std::string& name) {
	    const auto& show = this->m_screens.all ().at (name).look.show;
	    return id != show.id && id != show.uiId;
	});

	if (names->empty ()) {
	    this->m_commandServer->respond (
		client, Api::CommandDispatcher::failure (requestId, "wallpaper '" + id + "' is not on screen")
	    );
	    return;
	}
    }

    nlohmann::json applied;
    const auto edited = this->editScreens (names, [&] (Look& look) {
	auto& fit = look.fit;
	fit.zoom = std::clamp (args.value ("zoom", fit.zoom), 1.0f, 2.0f);
	fit.panX = std::clamp (args.value ("pan_x", fit.panX), -1.0f, 1.0f);
	fit.panY = std::clamp (args.value ("pan_y", fit.panY), -1.0f, 1.0f);
	applied = Api::toJson (fit);
    });

    if (!edited) {
	this->m_commandServer->respond (client, Api::CommandDispatcher::failure (requestId, edited.error ()));
	return;
    }

    sLog.out ("API: fit ", applied.dump ());
    this->m_commandServer->respond (client, Api::CommandDispatcher::done (requestId, { { "fit", applied } }));
}

void WallpaperApplication::screensChanged () {
    if (this->m_videoDriver != nullptr) {
	this->m_screens.setOutputs (
	    this->m_videoDriver->getOutput ().getViewports () | std::views::keys
	    | std::ranges::to<std::set<std::string>> ()
	);
	// one that went may have been the last to need OpenGL
	this->m_stillsDrawn = true;
    }
}

namespace {
constexpr int RUNTIME_STATE_VERSION = 2;
constexpr int BOOT_SURVIVED_SECONDS = 60;
constexpr int BOOT_HISTORY_DEPTH = 3;

// temp + rename on the same filesystem: a reader (or a crash mid-write) sees the old
// file or the new one, never a half-written one
bool atomicWriteJson (const std::filesystem::path& path, const nlohmann::json& contents) {
    std::error_code ec;
    std::filesystem::create_directories (path.parent_path (), ec);
    const std::string tmp = path.string () + ".tmp";
    std::ofstream out (tmp, std::ios::trunc);

    if (!out.is_open ()) {
	return false;
    }

    out << contents.dump (2) << '\n';
    out.flush ();

    if (!out.good ()) {
	out.close ();
	std::remove (tmp.c_str ());
	return false;
    }

    out.close ();

    return std::rename (tmp.c_str (), path.string ().c_str ()) == 0;
}

std::optional<nlohmann::json> readJsonFile (const std::filesystem::path& path) {
    std::ifstream in (path);

    if (!in.is_open ()) {
	return std::nullopt;
    }

    try {
	nlohmann::json parsed;
	in >> parsed;
	return parsed;
    } catch (const std::exception&) {
	return std::nullopt;
    }
}
} // namespace

std::filesystem::path WallpaperApplication::runtimeStateDir () {
    // state, not config: the panel owns ~/.config/lwe and the engine must never write it
    return WallpaperEngine::State::engineDir ();
}

void WallpaperApplication::persistRuntimeState () const {
    if (!this->m_context.settings.general.daemonMode) {
	return;
    }

    auto state = this->m_screens.save ();
    state["version"] = RUNTIME_STATE_VERSION;
    state["fps"] = this->m_context.settings.render.maximumFPS;
    state["automute"] = this->m_context.settings.audio.automute;
    state["fullscreen_behavior"] = fullscreenBehaviorName (this->m_context.settings.render.fullscreenBehavior);
    state["fullscreen_ignore"] = this->m_context.settings.render.fullscreenPauseIgnoreAppIds;
    state["tuning"] = { { "classic_k", g_LweClassicDivisor },
			{ "classic_exp", g_LweFalloffExp },
			{ "audio_gain", g_LweAudioGain } };
    state["app_condition"] = { { "names", this->m_appCondition.names }, { "behavior", this->m_appCondition.behavior } };

    static bool warned = false;

    // warn once: every mutating verb retries this write, and a persistent failure
    // (read-only filesystem, quota) would otherwise flood the journal
    if (!atomicWriteJson (runtimeStateDir () / "engine-state.json", state) && !warned) {
	warned = true;
	sLog.error ("state persist failed: cannot write ", (runtimeStateDir () / "engine-state.json").string ());
    }
}

void WallpaperApplication::restoreRuntimeState () {
    if (!this->m_context.settings.general.daemonMode) {
	return;
    }

    // CLI-specified backgrounds are an explicit instruction; restore must never fight them
    for (const auto& [screen, path] : this->m_context.settings.general.screenBackgrounds) {
	if (!path.empty ()) {
	    return;
	}
    }

    const auto historyPath = runtimeStateDir () / "boot-history.json";
    auto history = readJsonFile (historyPath).value_or (nlohmann::json::array ());

    if (!history.is_array ()) {
	history = nlohmann::json::array ();
    }

    const bool crashLooping = this->m_bootGuard.evaluate (history);

    history.push_back ({ { "t", static_cast<int64_t> (std::time (nullptr)) }, { "survived", false } });

    while (history.size () > BOOT_HISTORY_DEPTH) {
	history.erase (history.begin ());
    }

    atomicWriteJson (historyPath, history);
    this->m_bootHistoryArmed = true;

    if (crashLooping) {
	sLog.error (
	    "state restore REFUSED: the last two boots died within ", BOOT_SURVIVED_SECONDS, "s of starting; ",
	    "booting idle (delete ", historyPath.string (), " to re-arm)"
	);
	return;
    }

    const auto stateFile = readJsonFile (runtimeStateDir () / "engine-state.json");

    if (!stateFile.has_value () || !stateFile->is_object ()) {
	return;
    }

    const int stateVersion = stateFile->value ("version", 0);

    if (stateVersion != 1 && stateVersion != RUNTIME_STATE_VERSION) {
	return;
    }

    const auto& state = *stateFile;

    try {
	if (state.contains ("tuning") && state["tuning"].is_object ()) {
	    const auto& tuning = state["tuning"];

	    if (tuning.contains ("classic_k")) {
		g_LweClassicDivisor = std::clamp (tuning["classic_k"].get<float> (), 0.01f, 1000.0f);
	    }

	    if (tuning.contains ("classic_exp")) {
		g_LweFalloffExp = std::clamp (tuning["classic_exp"].get<float> (), 0.5f, 6.0f);
	    }

	    if (tuning.contains ("audio_gain")) {
		g_LweAudioGain = std::clamp (tuning["audio_gain"].get<float> (), 0.1f, 20.0f);
	    }
	}

	if (state.contains ("fps")) {
	    this->m_context.settings.render.maximumFPS = state["fps"].get<int> ();
	}

	if (state.contains ("automute")) {
	    this->m_context.settings.audio.automute = state["automute"].get<bool> ();
	}

	if (state.contains ("fullscreen_behavior")) {
	    // --daemon sets Stop at parse time; the persisted policy wins on restore,
	    // and the launch default follows (same pairing as the set-fullscreen verb)
	    if (const auto parsed = parseFullscreenBehavior (state["fullscreen_behavior"].get<std::string> ());
		parsed.has_value ()) {
		this->m_context.settings.render.fullscreenBehavior = *parsed;
		this->m_launchPolicy.fullscreenBehavior = *parsed;
	    }
	}

	if (state.contains ("fullscreen_ignore") && state["fullscreen_ignore"].is_array ()) {
	    std::vector<std::string> ignores;

	    for (const auto& entry : state["fullscreen_ignore"]) {
		ignores.push_back (entry.get<std::string> ());
	    }

	    this->m_context.settings.render.fullscreenPauseIgnoreAppIds = ignores;

	    if (this->m_fullScreenDetector) {
		this->m_fullScreenDetector->recomputeRelevance ();
	    }
	}

	if (state.contains ("app_condition") && state["app_condition"].is_object ()) {
	    const auto& cond = state["app_condition"];
	    this->m_appCondition.names.clear ();

	    for (const auto& entry : cond.value ("names", nlohmann::json::array ())) {
		if (entry.is_string ()) {
		    this->m_appCondition.names.push_back (entry.get<std::string> ());
		}
	    }

	    this->m_appCondition.behavior = cond.value ("behavior", "off");
	}

	// a file from before `screens` carries one show at the top; the rotation, lanes, playlists,
	// groups and schedule older engines wrote beside it are ignored
	const auto saved = this->m_screens.restore (state, [this] (const std::string& id) {
	    auto path = resolveLibraryBackground (id);
	    return path.has_value () && this->preflightWallpaper (path->string ()) ? path : std::nullopt;
	});

	for (const auto& [name, screen] : saved) {
	    if (const auto shown = this->changeScreens ({ { name, screen.look } }, true); !shown) {
		sLog.error ("state restore: show failed on ", name, ": ", shown.error ());
	    } else if (!screen.look.build.path.empty ()) {
		sLog.out ("state restore: showing ", screen.look.build.path.string (), " on ", name);
	    }

	    this->m_screens.setPaused ({ name }, screen.paused);
	}
    } catch (const std::exception& e) {
	sLog.error ("state restore failed: ", e.what ());
    }
}

void WallpaperApplication::markBootSurvived (bool cleanStop) {
    if (this->m_bootSurvivedMarked || !this->m_bootHistoryArmed) {
	return;
    }

    const auto uptime
	= std::chrono::duration_cast<std::chrono::seconds> (std::chrono::steady_clock::now () - this->m_startTime);

    // a stop the operator asked for is not a death, however young the boot
    if (!cleanStop && uptime.count () < BOOT_SURVIVED_SECONDS) {
	return;
    }

    this->m_bootSurvivedMarked = true;
    const auto historyPath = runtimeStateDir () / "boot-history.json";
    auto history = readJsonFile (historyPath).value_or (nlohmann::json::array ());

    if (history.is_array () && !history.empty () && history.back ().is_object ()) {
	history.back ()["survived"] = true;
	atomicWriteJson (historyPath, history);
    }
}

std::expected<void, std::string> WallpaperApplication::apiReleaseOutputs (const ReleaseReason reason) {
    if (this->m_releaseReason != ReleaseReason::Live) {
	// idempotent, but a verb-hold must not be downgraded to a deadman-hold (the
	// ping-restores-deadman rule would then steal the bench's outputs back)
	if (reason == ReleaseReason::Verb) {
	    this->m_releaseReason = ReleaseReason::Verb;
	}

	return {};
    }

    if (!this->m_videoDriver) {
	return std::unexpected ("no video driver");
    }

    if (!this->m_videoDriver->canReleaseOutputSurfaces ()) {
	return std::unexpected ("driver does not support releasing outputs");
    }

    // GL teardown FIRST, while a surface still exists to hold the context current:
    // scenes, decoders and sole-owner cached textures all die here (VRAM freed)
    if (!this->makeAnyViewportCurrent ()) {
	return std::unexpected ("no active viewport");
    }

    this->m_screens.unload ();
    const auto evicted = this->m_renderContext->evictUnusedTextures ();
    this->m_renderContext->releaseShaderCompilers ();

    if (!this->m_videoDriver->releaseOutputSurfaces ()) {
	sLog.error ("API: release-outputs unsupported or no surfaces; rebuilding");

	if (const auto rebuilt = this->m_screens.reload (this->loader ()); !rebuilt) {
	    sLog.error ("API: rebuild after failed release also failed: ", rebuilt.error ());
	}

	return std::unexpected ("driver does not support releasing outputs");
    }

    this->screensChanged ();
    this->m_releaseReason = reason;
    sLog.out (
	"API: outputs RELEASED (",
	reason == ReleaseReason::Deadman            ? "dead-man"
	    : reason == ReleaseReason::Fullscreen   ? "fullscreen-stop"
	    : reason == ReleaseReason::AppCondition ? "app-condition"
						    : "verb",
	"), evicted ", evicted, " cached textures"
    );
    this->evictResidentPages ();
    return {};
}

void WallpaperApplication::evictResidentPages () const {
#ifdef __GLIBC__
    // scene teardown leaves freed-but-unreturned heap; give it back first so the
    // anonymous half of RSS is honest too
    malloc_trim (0);
#endif
    // Clean file-backed pages (our own .so, GL driver and codec libraries) are
    // reclaimable on demand and cost nothing under pressure - but they keep RSS at
    // hundreds of MB after a release, which reads as "the wallpaper engine is
    // holding memory". Product contract: a released engine must not LOOK loaded
    // either. MADV_DONTNEED drops our page tables for them NOW; the pages stay in
    // the kernel page cache (most are shared with every other GL process), so
    // re-acquire refaults them as minor faults, not disk reads.
    //
    // A mapping is only dropped when EVERY page in it is clean (Private_Dirty and
    // Shared_Dirty both zero in smaps): clean means memory is bit-identical to the
    // file, so the refault is lossless. Read-only is NOT a sufficient test - RELRO
    // segments are r--p yet hold relocated GOT/vtable data, and dropping one
    // reverts it to raw file bytes (measured: instant SIGSEGV on release).
    // (MADV_PAGEOUT does nothing here either: the kernel skips every page mapped
    // by more than one process, which is exactly what libraries are.)
    const auto rssKb = [] () -> long {
	std::ifstream status ("/proc/self/status");
	std::string line;
	while (std::getline (status, line)) {
	    long kb = 0;
	    if (sscanf (line.c_str (), "VmRSS: %ld", &kb) == 1) {
		return kb;
	    }
	}
	return 0;
    };

    const long before = rssKb ();
    std::vector<std::pair<uintptr_t, uintptr_t>> targets;

    {
	std::ifstream smaps ("/proc/self/smaps");
	std::string line;
	uintptr_t start = 0, end = 0;
	bool candidate = false;
	long dirty = 0;

	const auto flush = [&] () {
	    if (candidate && dirty == 0 && end > start) {
		targets.emplace_back (start, end);
	    }
	};

	while (std::getline (smaps, line)) {
	    uintptr_t s0 = 0, e0 = 0;
	    char perms[5] = {};

	    if (sscanf (line.c_str (), "%lx-%lx %4s", &s0, &e0, perms) == 3 && line.find (':') > line.find (' ')) {
		// new VMA header: settle the previous one first
		flush ();
		start = s0;
		end = e0;
		dirty = 0;
		// private, non-writable, file-backed, never a device mapping
		candidate = perms[1] == '-' && perms[3] == 'p' && line.find (" /") != std::string::npos
		    && line.find (" /dev/") == std::string::npos;
	    } else {
		long kb = 0;
		if (sscanf (line.c_str (), "Private_Dirty: %ld", &kb) == 1
		    || sscanf (line.c_str (), "Shared_Dirty: %ld", &kb) == 1) {
		    dirty += kb;
		}
	    }
	}

	flush ();
    }

    for (const auto& [s0, e0] : targets) {
	madvise (reinterpret_cast<void*> (s0), e0 - s0, MADV_DONTNEED);
    }

    sLog.out ("API: release eviction dropped RSS ", before / 1024, " -> ", rssKb () / 1024, " MB");
}

std::expected<void, std::string> WallpaperApplication::apiAcquireOutputs () {
    if (this->m_releaseReason == ReleaseReason::Live) {
	return {}; // idempotent
    }

    if (!this->m_videoDriver || !this->m_videoDriver->acquireOutputSurfaces ()) {
	return std::unexpected ("driver could not re-acquire outputs");
    }

    this->m_releaseReason = ReleaseReason::Live;
    // no frame has landed since the hold began, so seed the render clock here or the
    // dead-man reads it as a dead client and releases the outputs it just restored
    this->m_lastRender.store (std::chrono::steady_clock::now ().time_since_epoch ().count ());

    this->screensChanged ();

    if (const auto rebuilt = this->m_screens.reload (this->loader ()); !rebuilt) {
	sLog.error ("API: rebuild after acquire failed: ", rebuilt.error ());
	return std::unexpected ("outputs acquired but rebuild failed: " + rebuilt.error ());
    }

    sLog.out ("API: outputs ACQUIRED, wallpapers rebuilt");
    return {};
}

void WallpaperApplication::tickDeadman () {
    // a still picture draws no frames and costs nothing to keep
    if (this->m_deadmanSeconds <= 0 || !this->m_pingSeen || this->m_releaseReason != ReleaseReason::Live
	|| !this->needsGpu ()) {
	return;
    }

    const auto now = std::chrono::steady_clock::now ();
    const auto sincePing = std::chrono::duration_cast<std::chrono::seconds> (now - this->m_lastPing).count ();

    if (sincePing < this->m_deadmanSeconds || this->secondsSinceLastRender () < this->m_deadmanSeconds) {
	this->m_deadmanCannotReleaseLogged = false;
	return;
    }

    if (!this->m_videoDriver->canReleaseOutputSurfaces ()) {
	if (!this->m_deadmanCannotReleaseLogged) {
	    sLog.error (
		"API: DEAD-MAN - no frames and no client heartbeat for ", this->m_deadmanSeconds,
		"s, but this driver cannot free the screens; the watchdog does nothing"
	    );
	    this->m_deadmanCannotReleaseLogged = true;
	}

	return;
    }

    sLog.error (
	"API: DEAD-MAN - no frames and no client heartbeat for ", this->m_deadmanSeconds, "s; releasing outputs"
    );

    if (const auto released = this->apiReleaseOutputs (ReleaseReason::Deadman); !released) {
	sLog.error ("API: dead-man release failed: ", released.error ());
	// re-arm: pretend a ping so the next window starts fresh instead of spinning
	this->m_lastPing = now;
    }
}

bool WallpaperApplication::fullscreenStopEngaged () const { return this->m_releaseReason == ReleaseReason::Fullscreen; }

FullscreenBehavior WallpaperApplication::fullscreenBehaviorInEffect () const {
    return FullscreenPolicy::inEffect (
	this->m_context.settings.render.fullscreenBehavior, this->m_videoDriver->canReleaseOutputSurfaces ()
    );
}

bool WallpaperApplication::appConditionStopEngaged () const {
    return this->m_releaseReason == ReleaseReason::AppCondition;
}

namespace {
bool anyListedProcessRunning (const std::vector<std::string>& names) {
    std::error_code ec;

    for (const auto& entry : std::filesystem::directory_iterator ("/proc", ec)) {
	const auto pid = entry.path ().filename ().string ();

	if (pid.empty () || pid[0] < '0' || pid[0] > '9') {
	    continue;
	}

	std::ifstream comm (entry.path () / "comm");
	std::string line;

	if (comm.is_open () && std::getline (comm, line)
	    && std::find (names.begin (), names.end (), line) != names.end ()) {
	    return true;
	}
    }

    return false;
}
} // namespace

void WallpaperApplication::tickAppCondition () {
    auto& cond = this->m_appCondition;
    const auto now = std::chrono::steady_clock::now ();

    if (now - cond.lastPoll < std::chrono::seconds (3)) {
	return;
    }

    cond.lastPoll = now;

    const auto behavior = FullscreenPolicy::inEffect (
	parseFullscreenBehavior (cond.behavior).value_or (FullscreenBehavior::Off),
	this->m_videoDriver->canReleaseOutputSurfaces ()
    );
    const bool wantActive
	= behavior != FullscreenBehavior::Off && !cond.names.empty () && anyListedProcessRunning (cond.names);

    // revert side first: a standing hold whose trigger vanished, or whose behavior was
    // reconfigured out from under it, must let go before any new engagement
    if (cond.pauseEngaged && (!wantActive || behavior != FullscreenBehavior::Pause)) {
	this->m_screens.setFrozen (false);
	cond.pauseEngaged = false;
	sLog.out ("API: app-condition pause RELEASED (no listed process running)");
    }

    if (this->appConditionStopEngaged () && (!wantActive || behavior != FullscreenBehavior::Stop)) {
	if (const auto acquired = this->apiAcquireOutputs (); !acquired) {
	    sLog.error ("API: app-condition re-acquire failed: ", acquired.error ());
	}
    }

    if (!wantActive) {
	return;
    }

    if (behavior == FullscreenBehavior::Pause && !cond.pauseEngaged) {
	this->m_screens.setFrozen (true);
	cond.pauseEngaged = true;
	sLog.out ("API: app-condition pause ENGAGED (listed process running)");
    } else if (behavior == FullscreenBehavior::Stop && this->m_releaseReason == ReleaseReason::Live) {
	// only take LIVE outputs: a bench (Verb), dead-man, or fullscreen hold owns
	// them already; retry lands on a later tick once that hold clears
	if (const auto released = this->apiReleaseOutputs (ReleaseReason::AppCondition); !released) {
	    sLog.error ("API: app-condition release failed: ", released.error ());
	}
    }
}

void WallpaperApplication::tickFullscreenGate () {
    const bool wantRelease = this->fullscreenBehaviorInEffect () == FullscreenBehavior::Stop
	&& this->m_fullScreenDetector != nullptr && this->m_fullScreenDetector->anythingFullscreen ();

    if (wantRelease == this->fullscreenStopEngaged ()) {
	return;
    }

    if (wantRelease) {
	// only ever take outputs that are actually live: a bench (Verb) or dead-man
	// hold owns them already, and apiReleaseOutputs would refuse to downgrade
	if (this->m_releaseReason != ReleaseReason::Live) {
	    return;
	}

	if (const auto released = this->apiReleaseOutputs (ReleaseReason::Fullscreen); !released) {
	    sLog.error ("API: fullscreen-stop release failed: ", released.error ());
	}

	return;
    }

    if (const auto acquired = this->apiAcquireOutputs (); !acquired) {
	sLog.error ("API: fullscreen-stop re-acquire failed: ", acquired.error ());
    }
}

void WallpaperApplication::show () {
    // seed the runtime instrument registry from the environment BEFORE any gate is read, so
    // an LWE_X=1 launch behaves exactly as it did when every gate called getenv directly
    Logging::instrumentSeedFromEnv ();
    setup ();
    this->restoreRuntimeState ();
    while (this->m_context.state.general.keepRunning) {
	this->dispatchSignals ();
	this->checkPropertyReload ();
	this->processApiRequests ();
	this->markBootSurvived ();
	this->tickFullscreenGate ();
	this->tickAppCondition ();
	this->tickDeadman ();

	if (this->m_webHelper) {
	    this->m_webHelper->pumpEvents ();
	}

	render ();
    }
    this->m_screens.unload ();
    this->m_renderContext.reset ();
    cleanup ();
}

void WallpaperApplication::update (Render::Drivers::Output::OutputViewport* viewport) {
    if (this->needsGpu (viewport->name)) {
	try {
	    this->m_renderContext->render (viewport);
	} catch (const Render::Drivers::VideoDriver::ContextLost&) {
	    this->rebuildGL ();
	}
    } else {
	this->drawStill (viewport);
    }

    this->m_lastRender.store (std::chrono::steady_clock::now ().time_since_epoch ().count ());
}

bool WallpaperApplication::willRenderScene (const Render::Drivers::Output::OutputViewport* viewport) const {
    return !this->needsGpu (viewport->name) || this->m_screens.willRender (viewport->name);
}

double WallpaperApplication::secondsSinceLastRender () const {
    const auto last = this->m_lastRender.load ();

    if (last == 0) {
	return 0.0; // nothing rendered yet: startup's own kick covers this window
    }

    const auto now = std::chrono::steady_clock::now ().time_since_epoch ().count ();

    return std::chrono::duration<double> (std::chrono::steady_clock::duration (now - last)).count ();
}

void WallpaperApplication::signal (int signal) {
    if (signal == SIGUSR1) {
	sLog.out ("Property reload requested by signal");
	this->m_reloadPropertiesRequested = true;
	return;
    }

    if (signal == SIGUSR2) {
	const bool paused = !this->m_screens.allPaused ();
	this->makeAnyViewportCurrent ();
	this->m_screens.setPaused (
	    this->m_screens.all () | std::views::keys | std::ranges::to<std::vector<std::string>> (), paused
	);
	sLog.out ("Manual pause ", paused ? "REQUESTED" : "RELEASED", " by signal");
	return;
    }

    sLog.out ("Stop requested by signal ", signal);
    this->markBootSurvived (true);
    this->m_context.state.general.keepRunning = false;
}

bool WallpaperApplication::stopRequested () const {
    constexpr uint32_t stopSignals = (1u << SIGINT) | (1u << SIGTERM) | (1u << SIGQUIT) | (1u << SIGHUP);
    return !this->m_context.state.general.keepRunning
	|| (this->m_pendingSignals.load (std::memory_order_relaxed) & stopSignals) != 0;
}

void WallpaperApplication::requestSignal (int signal) {
    if (signal < 0 || signal >= 32) {
	return;
    }

    this->m_pendingSignals.fetch_or (1u << signal, std::memory_order_relaxed);
}

void WallpaperApplication::dispatchSignals () {
    uint32_t pending = this->m_pendingSignals.exchange (0, std::memory_order_relaxed);

    for (int signal = 0; pending != 0; signal++, pending >>= 1) {
	if (pending & 1u) {
	    this->signal (signal);
	}
    }
}

void WallpaperApplication::checkPropertyReload () {
    if (!this->m_reloadPropertiesRequested.exchange (false)) {
	return;
    }

    if (this->m_context.settings.general.propertiesFile.empty ()) {
	sLog.error ("Property reload signaled but no --properties-file was set, ignoring");
	return;
    }

    std::ifstream file (this->m_context.settings.general.propertiesFile);

    if (!file.is_open ()) {
	sLog.error ("Could not open properties file for reload: ", this->m_context.settings.general.propertiesFile);
	return;
    }

    WallpaperEngine::Data::JSON::JSON overrides;

    try {
	file >> overrides;
    } catch (const std::exception& e) {
	sLog.error ("Failed to parse properties file: ", e.what ());
	return;
    }

    for (const auto& [screen, shown] : this->m_screens.all ()) {
	if (!overrides.contains (screen) || shown.loaded == nullptr) {
	    continue;
	}

	const auto& [id, project, wallpaper] = *shown.loaded;
	const Screens::Scope scope (this->m_context, shown.look, this->m_audioRecorder.get ());

	const auto& screenOverrides = overrides[screen];
	std::map<std::string, PropertySharedPtr> changed;

	for (const auto& [key, property] : project->properties) {
	    if (!screenOverrides.contains (key)) {
		continue;
	    }

	    const std::string newValue = screenOverrides[key].is_string () ? screenOverrides[key].get<std::string> ()
									   : screenOverrides[key].dump ();

	    if (newValue == property->toString ()) {
		continue;
	    }

	    property->update (newValue, DynamicValue::UpdateSource::User);
	    changed.emplace (key, property);
	}

	if (changed.empty ()) {
	    continue;
	}

	if (auto* scene = dynamic_cast<WallpaperEngine::Render::Wallpapers::CScene*> (wallpaper.get ())) {
	    scene->getScriptEngine ().notifyUserPropertiesChanged (changed);
	    continue;
	}

	if (auto* web = dynamic_cast<WallpaperEngine::Render::Wallpapers::CWeb*> (wallpaper.get ())) {
	    for (const auto& [key, property] : changed) {
		web->notifyPropertyChanged (key);
	    }
	}
    }
}

ApplicationContext& WallpaperApplication::getContext () const { return this->m_context; }

const WallpaperEngine::Render::Drivers::Output::Output& WallpaperApplication::getOutput () const {
    return this->m_renderContext->getOutput ();
}

void WallpaperApplication::setDestinationFramebuffer (GLuint framebuffer) {
    this->m_destinationFramebuffer = framebuffer;
}

GLuint WallpaperApplication::getDestinationFramebuffer () const { return this->m_destinationFramebuffer; }
