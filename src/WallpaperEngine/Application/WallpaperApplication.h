#pragma once
#include <atomic>

#include <chrono>
#include <expected>

#include <random>
#include <set>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/BootGuard.h"
#include "WallpaperEngine/Application/Screens.h"
#include "WallpaperEngine/Assets/AssetLocator.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Render/Drivers/Detectors/FullScreenDetector.h"
#include "WallpaperEngine/Render/Drivers/GLFWOpenGLDriver.h"
#include "WallpaperEngine/Render/Drivers/Output/GLFWWindowOutput.h"
#include "WallpaperEngine/Render/RenderContext.h"

#include "WallpaperEngine/Audio/Drivers/AudioDriver.h"

#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/WebHelper/HelperClient.h"

#include "WallpaperEngine/Api/CommandDispatcher.h"
#include "WallpaperEngine/Api/CommandServer.h"
#include "WallpaperEngine/Data/Assets/PictureFile.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Media/MediaSource.h"

namespace WallpaperEngine::Application {

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::Data::Model;
/**
 * Small wrapper class over the actual wallpaper's main application skeleton
 */
class WallpaperApplication {
public:
    explicit WallpaperApplication (ApplicationContext& context);

    /**
     * Prepares the application for rendering.
     */
    void setup ();

    /**
     * Fds the video driver must include in its event poll so a pending API command
     * wakes the loop even when no frame callbacks are arriving. Empty when the API
     * was not requested.
     */
    [[nodiscard]] std::vector<int> getApiWakeFds () const;
    /**
     * Renders a frame of the application.
     */
    void render ();
    /**
     * Cleans up all the resources used by the application.
     */
    static void cleanup ();
    /**
     * Shows the application until it's closed
     */
    void show ();
    /**
     * Handles a OS signal sent to this PID
     *
     * @param signal
     */
    void signal (int signal);
    /** Records a signal from handler context; only lock-free atomics are touched here. */
    void requestSignal (int signal);
    /** Runs the handlers for every signal recorded since the last pass, on the main thread. */
    void dispatchSignals ();
    /** Whether a stop signal is waiting for dispatchSignals or was already handled */
    [[nodiscard]] bool stopRequested () const;
    void checkPropertyReload ();
    /**
     * @return What every screen shows and how it plays
     */
    [[nodiscard]] Screens& getScreens () { return this->m_screens; }
    [[nodiscard]] const Screens& getScreens () const { return this->m_screens; }
    /**
     * @return The current application context
     */
    [[nodiscard]] ApplicationContext& getContext () const;
    /**
     * Renders a frame
     */
    void update (Render::Drivers::Output::OutputViewport* viewport);
    [[nodiscard]] bool willRenderScene (const Render::Drivers::Output::OutputViewport* viewport) const;
    [[nodiscard]] double secondsSinceLastRender () const;
    /** Whether everything rests: every screen has its frame, or an app is fullscreen */
    [[nodiscard]] bool isPaused () const { return this->m_isPaused; }
    /**
     * The one rule for what draws a wallpaper. Without anything that moves, or a feature only OpenGL
     * has, the CPU draws it once, the driver shows the pixels and no GPU memory is held. A transition
     * needs OpenGL for as long as it runs, whatever it goes from and to.
     *
     * @param project The wallpaper, null for an empty screen
     */
    [[nodiscard]] bool needsGpu (const Project* project) const;
    /** needsGpu for what is on this output */
    [[nodiscard]] bool needsGpu (const std::string& output) const;
    /** needsGpu for any wallpaper loaded */
    [[nodiscard]] bool needsGpu () const;

    /**
     * Gets the output
     */
    [[nodiscard]] const WallpaperEngine::Render::Drivers::Output::Output& getOutput () const;
    /** A screen was plugged in or left */
    void screensChanged ();
    /**
     * Sets the destination framebuffer for rendering. If not called, the default framebuffer will be used.
     */
    void setDestinationFramebuffer (GLuint framebuffer);

    /**
     * Gets the currently set destination framebuffer for rendering. If not set, returns 0 (the default framebuffer).
     */
    [[nodiscard]] GLuint getDestinationFramebuffer () const;

public:
    struct WebLibraryEntry {
	std::string workshopId;
	std::filesystem::path path;
    };

    /**
     * Every web wallpaper in the library roots (lwe wallpapers + Steam workshop),
     * cached by setupBrowser, and those shown from elsewhere. CEF scheme registration is immutable after the helper's
     * CefInitialize, so the whole universe must travel in the spawn config for
     * hot-swapped web wallpapers to resolve. The enumeration itself touches no CEF.
     */
    [[nodiscard]] const std::vector<WebLibraryEntry>& getWebLibrary () const;

    /**
     * Sets up an asset locator for the given background
     *
     * @param bg
     */
    AssetLocatorUniquePtr setupAssetLocator (const std::string& bg) const;
    [[nodiscard]] static std::vector<WebLibraryEntry> enumerateWebBackgrounds ();

private:
    /**
     * Initializes subsystems required for application operation
     */
    void initializeSubsystems ();

    /** Reads a wallpaper from disk and, once there is an output, builds it */
    [[nodiscard]] Screens::Loader loader ();
    /** Builds the wallpaper of a project already read; the caller holds the Screens::Scope of its look */
    void buildWallpaper (LoadedWallpaper& loaded, const Look& look, const Screens::Screen& screen);
    /** Screens::change with a GL context, and the memory the old wallpapers used given back */
    std::expected<void, std::string> changeScreens (
	const Screens::Looks& looks, bool reload, const std::optional<Transition>& transition = std::nullopt
    );
    /** Changes the named screens, wallpapers kept where they can be; the refusal when select gave one */
    std::expected<void, std::string> editScreens (
	const std::expected<std::vector<std::string>, std::string>& names, const std::function<void (Look&)>& edit
    );
    /**
     * Loads the given project
     *
     * @param bg
     * @return
     */
    [[nodiscard]] ProjectUniquePtr loadBackground (const std::string& bg);
    /** a picture or video file as a wallpaper of its own; throws why it can't be shown */
    [[nodiscard]] ProjectUniquePtr loadFile (const std::filesystem::path& path);
    void scheduleScreenshot ();
    /** x, y, width and height around the plugged in outputs of a span, none for any other screen */
    [[nodiscard]] std::optional<glm::ivec4> spanBounds (const Screens::Screen& screen) const;
    /** fills the pixels with the still picture on this output, or with black */
    void paintStill (
	const Render::Drivers::Output::OutputViewport& viewport, std::span<uint32_t> pixels, int width, int height
    ) const;
    /** draws the still picture on this output, or black, without OpenGL */
    void drawStill (Render::Drivers::Output::OutputViewport* viewport);
    /** asks the driver to draw the outputs that show something else than when they were last drawn */
    void redrawChanged ();
    /** frees what drawing the stills took, OpenGL too when nothing on screen needs it */
    void settleStills ();
    /** Gives the project's properties the values this look overrides */
    void setupPropertiesForProject (const Project& project, const std::map<std::string, std::string>& overrides);
    void setupBrowser ();
    /**
     * Construct the helper CLIENT if it does not exist yet. Costs a socket path and a
     * scheme list; it starts no process. The browser is spawned by the first CWeb's
     * create() and exits when the last one is destroyed.
     */
    void ensureWebHelperClient ();
    [[nodiscard]] WallpaperEngine::WebHelper::SpawnConfig buildWebHelperSpawnConfig () const;
    /**
     * Prepares desktop environment-related things (like render, window, fullscreen detector, etc)
     */
    void setupOutput ();
    /**
     * Prepares all audio-related things (like detector, output, etc)
     */
    void setupAudio ();
    /**
     * Prepares the render-context of all the backgrounds so they can be displayed on the screen
     */
    void prepareOutputs ();
    /**
     * Prepares output debugging for all opengl errors
     */
    void setupOpenGLDebugging ();
    /** bind the command socket when --api-socket was given; loud failure by design */
    void setupApi ();
    void processApiRequests ();
    /** execute one validated command; may respond more than once (accepted, then done) */
    void handleApiCommand (int client, const Api::Command& command);
    [[nodiscard]] nlohmann::json apiStatus () const;
    /**
     * The `show` verb. Resolves the id against the library roots, preflights it, acks, then loads it for the
     * screens the args name. On failure every screen keeps what it had.
     */
    void apiShow (int client, int64_t requestId, const std::string& backgroundId, const nlohmann::json& args);
    /** The args of a show that are for the whole engine: automute and the fullscreen policy */
    void applyShowPolicy (const nlohmann::json& args);
    /** the set-fit verb: moves the fit window of the wallpapers on screen, live */
    void apiSetFit (int client, int64_t requestId, const nlohmann::json& args);
    /**
     * Runtime state persistence: in daemon mode the engine writes its own durable state (current show,
     * playback/audio/policy toggles) after every mutating verb and restores it on an idle daemon boot, so a service
     * restart is invisible without any client.
     */
    void persistRuntimeState () const;
    void restoreRuntimeState ();
    /** Record this boot as survived once it has run BOOT_SURVIVED_SECONDS, or at once on a requested stop. */
    void markBootSurvived (bool cleanStop = false);
    [[nodiscard]] static std::filesystem::path runtimeStateDir ();
    bool m_bootSurvivedMarked = false;
    /** true only when THIS boot appended a history entry; the survived flip must never
     *  touch a previous boot's record */
    bool m_bootHistoryArmed = false;
    BootGuard m_bootGuard;
    enum class ReleaseReason { Live, Verb, Deadman, Fullscreen, AppCondition };
    std::expected<void, std::string> apiReleaseOutputs (ReleaseReason reason);
    std::expected<void, std::string> apiAcquireOutputs ();
    /** released engines must not LOOK like they hold memory: trim the heap and ask the
     * kernel to evict our clean file-backed pages now instead of lazily on pressure */
    void evictResidentPages () const;
    /** orphan reflex: no frames AND no client heartbeat for the window => shed the outputs if the driver can */
    void tickDeadman ();
    /**
     * FullscreenBehavior::Stop edge, once per main-loop pass: shed the outputs, where the driver
     * can release them, while something is fullscreen and take them back the moment it clears. Derives its
     * decision from m_releaseReason (not a shadow flag) so an interleaved acquire -
     * an explicit show re-arms released outputs - self-corrects on the next pass.
     */
    void tickFullscreenGate ();
    [[nodiscard]] bool fullscreenStopEngaged () const;
    [[nodiscard]] FullscreenBehavior fullscreenBehaviorInEffect () const;
    /**
     * "While one of these apps runs: pause / stop" - a PROCESS poll, not a compositor
     * event: a CLI process (llama.cpp) has no window, so /proc/PID/comm is the only
     * honest source. Same ownership law as the fullscreen gate: each mechanism only
     * ever undoes what IT engaged.
     */
    void tickAppCondition ();
    [[nodiscard]] bool appConditionStopEngaged () const;
    /** id -> wallpaper directory, searching the lwe library then the Steam workshop; nullopt if absent */
    [[nodiscard]] static std::optional<std::filesystem::path>
    resolveLibraryBackground (const std::string& backgroundId);
    /**
     * Takes an screenshot of the background and saves it to the specified path
     *
     * @param filename
     */
    void takeScreenshot (const std::filesystem::path& filename) const;

    /** A --playlist rotation from Wallpaper Engine's config.json, one per screen (or the window) */
    struct ActivePlaylist {
	ApplicationContext::PlaylistDefinition definition;
	std::vector<std::size_t> order;
	std::size_t orderIndex = 0;
	std::chrono::steady_clock::time_point nextSwitch;
	std::chrono::steady_clock::time_point lastUpdate;
	std::set<std::size_t> failedIndices;
    };

    void initializePlaylists ();
    void updatePlaylists ();
    void advancePlaylist (
	const std::string& screen, ActivePlaylist& playlist, const std::chrono::steady_clock::time_point& now
    );
    bool selectNextCandidate (ActivePlaylist& playlist, std::size_t& outOrderIndex);
    bool preflightWallpaper (const std::string& path);
    std::vector<std::size_t> buildPlaylistOrder (const ApplicationContext::PlaylistDefinition& definition);
    /** Gives a web wallpaper the helper that draws it and the id it is served under */
    void ensureBrowserForProject (Project& project);
    /** @return the id the web wallpaper in this folder is served under */
    std::string registerWebWallpaper (const std::filesystem::path& folder);
    void ensureAudioForProject (const Project& project);
    /** Whether the loop should rest: something is fullscreen, or every screen is paused and shows its last frame */
    [[nodiscard]] bool pauseWanted () const;
    /** What every wait for the driver leaves to do: stop when it closed, and drop what drawing stills left */
    void driverServiced ();
    /** Makes OpenGL current if it is in use; false without any output */
    bool makeAnyViewportCurrent ();
    /** Loads the wallpapers again into a new context, after a driver reset or a suspend took the old one */
    void rebuildGL ();
    /** Starts OpenGL on one of the outputs, or makes it current when it is running */
    void startGL () const;
    /** Starts OpenGL if it is not running, for something that is about to need it */
    void ensureGL ();

    /** The application context that contains the current app settings */
    ApplicationContext& m_context;
    /** The --playlist rotations running, keyed by screen ("default" for the window) */
    std::map<std::string, ActivePlaylist> m_activePlaylists {};

    std::unique_ptr<WallpaperEngine::Audio::Drivers::Detectors::AudioPlayingDetector> m_audioDetector = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::AudioContext> m_audioContext = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::Drivers::AudioDriver> m_audioDriver = nullptr;
    std::unique_ptr<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> m_audioRecorder = nullptr;
    /** The recorder in use before a wallpaper first asked to hear what is playing */
    std::unique_ptr<WallpaperEngine::Audio::Drivers::Recorders::PlaybackRecorder> m_silentRecorder = nullptr;
    std::unique_ptr<WallpaperEngine::Render::RenderContext> m_renderContext = nullptr;
    Screens m_screens;
    /** The file being shown while its projects load, so it isn't decoded twice; null for a video */
    std::shared_ptr<Data::Assets::PictureFile> m_openedFile = nullptr;
    /** What an output was last asked to draw: the wallpaper by its id, and what it reads when it is drawn */
    struct Drawn {
	uint32_t load = 0;
	Api::Fit fit;
	glm::vec4 cc = { 1.0f, 1.0f, 1.0f, 0.0f };
	Api::Color padding = 0;
	std::optional<Api::Color> color;
	bool transition = false;

	bool operator== (const Drawn&) const = default;
    };
    [[nodiscard]] Drawn toDraw (const std::string& output) const;
    std::map<std::string, Drawn> m_drawn {};
    /** something happened since the last settleStills that may have left it something to free */
    bool m_stillsDrawn = false;
    std::unique_ptr<WallpaperEngine::Api::CommandServer> m_commandServer = nullptr;
    const std::chrono::steady_clock::time_point m_startTime = std::chrono::steady_clock::now ();
    /** steady_clock tick count of the last serviced render, 0 until the first frame */
    std::atomic<int64_t> m_lastRender { 0 };
    /** What a show that leaves these args out goes back to */
    struct {
	bool automute;
	FullscreenBehavior fullscreenBehavior;
    } m_launchPolicy;
    std::chrono::steady_clock::time_point m_lastPing {};
    bool m_pingSeen = false;
    struct {
	std::vector<std::string> names;
	std::string behavior = "off"; /**< off | pause | stop */
	bool pauseEngaged = false;
	std::chrono::steady_clock::time_point lastPoll {};
    } m_appCondition {};
    std::optional<std::chrono::steady_clock::time_point> m_contextLost;
    ReleaseReason m_releaseReason = ReleaseReason::Live;
    int m_deadmanSeconds = 300;
    bool m_deadmanCannotReleaseLogged = false;
    std::unique_ptr<WallpaperEngine::Render::Drivers::VideoDriver> m_videoDriver = nullptr;
    std::unique_ptr<WallpaperEngine::Render::Drivers::Detectors::FullScreenDetector> m_fullScreenDetector = nullptr;
    std::unique_ptr<WallpaperEngine::WebHelper::HelperClient> m_webHelper = nullptr;
    /** filled by setupBrowser; the scheme universe CEF gets registered with */
    std::vector<WebLibraryEntry> m_webLibrary {};
    std::unique_ptr<WallpaperEngine::Media::MediaSource> m_mediaSource = nullptr;
    std::mt19937 m_playlistRng { std::random_device {}() };
    bool m_isPaused = false;
    bool m_screenShotTaken = false;
    std::atomic<bool> m_reloadPropertiesRequested { false };
    std::atomic<uint32_t> m_pendingSignals { 0 };
    uint32_t m_nextFrameScreenshot = 0;
    std::chrono::steady_clock::time_point m_pauseStart {};
    GLuint m_destinationFramebuffer = 0;
};
} // namespace WallpaperEngine::Application
