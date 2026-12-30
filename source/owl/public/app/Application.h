/**
 * @file Application.h
 * @author Silmaen
 * @date 04/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "app/EngineContext.h"
#include "app/HotReload.h"
#include "app/layer/LayerStack.h"
#include "app/plugin/PluginManager.h"
#include "core/FramePacer.h"
#include "core/Macros.h"
#include "core/Timestep.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "data/assets/AssetRegistry.h"
#include "data/assets/pack/ExtensionRegistry.h"
#include "data/assets/pack/ModManager.h"
#include "data/assets/pack/PackReader.h"
#include "data/fonts/FontLibrary.h"
#include "event/AppEvent.h"
#include "renderer/RendererSet.h"
#include "renderer/gpu/RenderAPI.h"
#include "sound/SoundAPI.h"
#include "window/Window.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <list>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::app::detail {
// Forward declaration of the body of the program entry point (definition in EntryPoint.h).
inline auto runMain(int iArgc, char* iArgv[]) -> int;
}// namespace owl::app::detail

namespace owl::gui {
class UiLayer;
}// namespace owl::gui

namespace owl::app {
/// Default Windows width.
constexpr uint32_t g_DefaultWindowsWidth{1600};
/// Default Windows height.
constexpr uint32_t g_DefaultWindowsHeight{960};
/**
 * @brief
 *  Parameters to give to the application.
 */
// NOLINTBEGIN(readability-redundant-member-init)
struct OWL_API AppParams {
	/// List of command line argument.
	char** args{nullptr};
	/// The frequency for the frame debugging
	uint64_t frameLogFrequency{0};
	/// Application's title.
	std::string name{"Owl Engine"};
	/// Application's assets pattern.
	std::string assetsPattern{};
	/// Application's icon.
	std::string icon{};
	/// Windows width.
	uint32_t width{g_DefaultWindowsWidth};
	/// Windows height.
	uint32_t height{g_DefaultWindowsHeight};
	/// Number of command line arguments.
	int argCount{0};
	/// Renderer's type.
	renderer::gpu::RenderAPI::Type renderer{renderer::gpu::RenderAPI::Type::Vulkan};
	/// sound system's type.
	sound::SoundAPI::Type sound{sound::SoundAPI::Type::OpenAl};
	/// If the application should use ImGui overlay.
	bool hasGui{true};
	/// Renderer families initialised with the renderer (`renderers` in `runner.yml` for a game).
	renderer::RendererSet renderers{};
	/// If extra debugging symbols should be loaded.
	bool useDebugging{false};
	/// Run application in Dummy mode.
	bool isDummy{false};
	/// Optional path to an asset pack file (opened before renderer init).
	std::string packFile{};
	/// Game name for save directories (set by project system).
	std::string gameName{};
	/// Requested windowing platform (`windowPlatform` in config.yml; the `OWL_WINDOW_PLATFORM` variable overrides it).
	window::Platform windowPlatform{window::Platform::Auto};
	/// Desktop application identifier (Wayland `app_id`, X11 `WM_CLASS`); derived from #name when empty.
	std::string appId{};
	/// Under Wayland, write a hidden user desktop entry named after #appId so the compositor shows the icon.
	bool installDesktopEntry{true};
	/// Read and rewrite `config.yml` from the working directory (off: the parameters above are used as given).
	bool useConfigFile{true};
	/// Synchronise presentation with the display (set before the swap chain is created).
	bool vSync{true};
	/// Under vsync, present in Vulkan MAILBOX for a lower latency, without display pacing (`lowLatencyPresent`).
	bool lowLatencyPresent{false};
	/// Most main-loop iterations per second, 0 for no limit beyond the display pacing (`frameRateLimit` in config.yml).
	uint32_t frameRateLimit{0};
	/// Reload the assets that change on disk (editor, development runner); never active with an asset pack open.
	bool hotReload{false};

	/**
	 * @brief
	 *  Access to the given command line argument.
	 * @param[in] iIndex Index of the argument.
	 * @return The argument.
	 */
	auto operator[](const int iIndex) const -> const char* {
		OWL_CORE_ASSERT(iIndex < argCount, "Bad command line index.")

		OWL_DIAG_PUSH
		OWL_DIAG_DISABLE_CLANG16("-Wunsafe-buffer-usage")
		return args[iIndex];
		OWL_DIAG_POP
	}

	/**
	 * @brief
	 *  Load from a yaml config file.
	 * @param[in] iFile The file to load.
	 */
	void loadFromFile(const std::filesystem::path& iFile);

	/**
	 * @brief
	 *  Save To a yaml file.
	 * @param[in] iFile The file to save.
	 */
	void saveToFile(const std::filesystem::path& iFile) const;
};
// NOLINTEND(readability-redundant-member-init)

/**
 * @brief
 *  CPU time of the phases of one main-loop iteration, in milliseconds.
 */
struct OWL_API FrameTimings {
	/// `RenderDevice::beginFrame` (Vulkan: fence wait and swap chain image acquisition).
	double beginFrameMs{0.0};
	/// `onUpdate` of every layer.
	double layersMs{0.0};
	/// ImGui overlay (`onImGuiRender` of every layer and the overlay draw).
	double guiMs{0.0};
	/// `RenderDevice::endFrame` (last batch submission).
	double endFrameMs{0.0};
	/// Sound frame.
	double soundMs{0.0};
	/// Window update: event polling and buffer swap or present.
	double presentMs{0.0};
	/// Task scheduler frame (termination callbacks).
	double schedulerMs{0.0};
	/// Whole iteration, frame rate limiter excluded.
	double totalMs{0.0};
	/// CPU time blocked by the display pacing inside `beginFrame` (Vulkan: frame fence and image acquisition).
	double paceWaitMs{0.0};
	/// CPU time spent on the frame: #totalMs without #paceWaitMs and #presentMs, the waits for the display.
	double workMs{0.0};
};

/**
 * @brief
 *  Root class defining the application to run.
 */
class OWL_API Application {
public:
	Application() = delete;

	Application(const Application&) = delete;

	Application(Application&&) = delete;

	auto operator=(const Application&) -> Application& = delete;

	auto operator=(Application&&) -> Application& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iAppParams Application parameters.
	 */
	explicit Application(AppParams iAppParams);

	/**
	 * @brief
	 *  Access to Application instance.
	 * @return Single instance of application.
	 */
	static auto get() -> Application& { return *s_instance; }

	/**
	 * @brief
	 *  Only check for app existence.
	 * @return True if application is instanced.
	 */
	static auto instanced() -> bool { return s_instance != nullptr; }

	virtual ~Application();

	/**
	 * @brief
	 *  Event Callback function.
	 * @param[in,out] ioEvent Event received.
	 */
	void onEvent(event::Event& ioEvent);

	/**
	 * @brief
	 *  Adding a layer on top of the layers.
	 * @param[in] iLayer The new layer to add.
	 */
	void pushLayer(shared<app::layer::Layer>&& iLayer);

	/**
	 * @brief
	 *  Adding an overlay on top of everything.
	* @param[in] iOverlay The new overlay.
	*/
	void pushOverlay(shared<app::layer::Layer>&& iOverlay);

	/**
	 * @brief
	 *  Access to the window.
	 * @return The Window.
	 */
	[[nodiscard]] auto getWindow() const -> const window::Window& { return *mp_appWindow.get(); }

	/**
	 * @brief
	 *  Mutable access to the window (for runtime property changes).
	 * @return The Window.
	 */
	[[nodiscard]] auto getWindow() -> window::Window& { return *mp_appWindow.get(); }

	/**
	 * @brief
	 *  Access to the Gui layer.
	 * @return The gui layer.
	 */
	[[nodiscard]] auto getImGuiLayer() const -> const shared<gui::UiLayer>& { return mp_imGuiLayer; }

	/**
	 * @brief
	 *  Set the window title.
	 * @param[in] iTitle The new title.
	 */
	void setWindowTitle(const std::string& iTitle);

	/**
	 * @brief
	 *  Request the application to terminate.
	 */
	void close();

	/**
	 * @brief
	 *  Start or stop timing the phases of the main loop (off by default).
	 * @param[in] iEnabled True to time the next iterations.
	 */
	void setFrameTimingsEnabled(const bool iEnabled) { m_frameTimingsEnabled = iEnabled; }

	/**
	 * @brief
	 *  Get the phase timings of the last completed main-loop iteration.
	 * @return The timings, zero while timing is off.
	 */
	[[nodiscard]] auto getLastFrameTimings() const -> const FrameTimings& { return m_lastFrameTimings; }

	/**
	 * @brief
	 *  Cap the number of main-loop iterations per second; the loop sleeps out the rest of each period.
	 * @param[in] iFramesPerSecond The cap, 0 for no limit beyond the display pacing.
	 */
	void setFrameRateLimit(uint32_t iFramesPerSecond);

	/**
	 * @brief
	 *  Get the cap on main-loop iterations per second.
	 * @return The cap, 0 when there is none.
	 */
	[[nodiscard]] auto getFrameRateLimit() const -> uint32_t { return m_frameRateLimit; }

	/**
	 * @brief
	 *  Cap the main loop while the window is out of focus or minimized (a minimized window draws nothing, the sound
	 *  goes on); see core::pacedFrameRate.
	 * @param[in] iFramesPerSecond The cap, 0 for the frame rate limit alone.
	 */
	void setBackgroundFrameRateLimit(const uint32_t iFramesPerSecond) { m_backgroundFrameRateLimit = iFramesPerSecond; }

	/**
	 * @brief
	 *  Get the cap of the main loop out of focus.
	 * @return The cap, 0 when there is none.
	 */
	[[nodiscard]] auto getBackgroundFrameRateLimit() const -> uint32_t { return m_backgroundFrameRateLimit; }

	/**
	 * @brief
	 *  Let the next iteration wait for an event, at most @p iTimeout, once no event came for a few iterations.
	 *
	 * The request lasts one iteration: a layer that stays idle requests it again each frame.
	 * @param[in] iTimeout Longest wait.
	 */
	void requestIdleWait(std::chrono::milliseconds iTimeout) { m_idleWait = iTimeout; }

	/// Iterations without any event before an idle wait may sleep (input states and hovers settle meanwhile).
	static constexpr uint32_t idleSettleFrames = 3;

	/**
	 * @brief
	 *  Request the application to terminate.
	 */
	static void invalidate();

	/**
	 * @brief
	 *  Get the working directory.
	 * @return The current working directory.
	 */
	[[nodiscard]] auto getWorkingDirectory() const -> const std::filesystem::path& { return m_workingDirectory; }

	/**
	 * @brief
	 *  Structure holding asset directory information.
	 */
	struct AssetDirectory {
		/// Asset directory name.
		std::string title{"assets"};
		/// Asset path.
		std::filesystem::path assetsPath;
	};

	/**
	 * @brief
	 *  Where an asset directory comes from.
	 */
	enum struct AssetOrigin : uint8_t {
		Project,///< Added by `addAssetDirectory`: a game project, a scenario folder.
		Application,///< The assets of the application itself (`AppParams::assetsPattern`): its icons, its sounds.
		WorkingDirectory,///< The `assets` folder of the working directory: the baked engine shaders.
		Engine,///< The assets the engine ships (`engine_assets`).
	};

	/**
	 * @brief
	 *  Where an asset directory comes from.
	 * @param[in] iPath The path of the asset directory.
	 * @return Its origin; `Project` for a directory the application did not find by itself.
	 */
	[[nodiscard]] auto getAssetOrigin(const std::filesystem::path& iPath) const -> AssetOrigin;

	/**
	 * @brief
	 *  Get the working directory.
	 * @return The current working directory.
	 */
	[[nodiscard]] auto getAssetDirectories() const -> const std::list<AssetDirectory>& { return m_assetDirectories; }

	/**
	 * @brief
	 *  Add an asset directory (inserted at front, highest priority) and register the GUIDs of its assets.
	 * @param[in] iDir The asset directory to add.
	 * @param[in] iEditable True for a project edited in Owl Nest: its assets without `.owlmeta` sidecar get one.
	 */
	void addAssetDirectory(const AssetDirectory& iDir, bool iEditable = false);

	/**
	 * @brief
	 *  Remove an asset directory by path, and unload what was loaded from it (see `unloadAssetsFrom`).
	 * @param[in] iPath The path of the asset directory to remove.
	 */
	void removeAssetDirectory(const std::filesystem::path& iPath);

	/**
	 * @brief
	 *  Forget the assets loaded from a directory, so another one serving the same names is read afresh.
	 * The textures, sounds and fonts whose file lies in the directory leave their libraries; the loaded HUDs and the
	 * voxel meshes, keyed by relative paths and entity ids, are dropped whole. Holders keep their own references;
	 * GPU resources go when the last one does, through the backend's deferred release.
	 * @param[in] iDirectory The asset directory.
	 * @return The number of textures, sounds and fonts forgotten.
	 */
	auto unloadAssetsFrom(const std::filesystem::path& iDirectory) -> size_t;

	/**
	 * @brief
	 *  Enable the docking environment.
		 */
	void enableDocking() const;

	/**
	 * @brief
	 *  Disable the docking environment.
	 */
	void disableDocking() const;

	/**
	 * @brief
	 *  Access to init parameters.
	 * @return Init parameters.
	 */
	[[nodiscard]] auto getInitParams() -> AppParams& { return m_initParams; }

	/**
	 * @brief
	 *  Access to init parameters.
	 * @return Init parameters.
	 */
	[[nodiscard]] auto getInitParams() const -> const AppParams& { return m_initParams; }

	/**
	 * @brief
	 *  Get the renderer that could not start and was replaced by its fallback (Vulkan by OpenGL).
	 * @return The failed renderer, nothing when the configured one runs.
	 */
	[[nodiscard]] auto getRendererFallback() const -> std::optional<renderer::gpu::RenderAPI::Type> {
		return m_rendererFallback;
	}

	/**
	 * @brief
	 *  Get why the replaced renderer could not start, worded for a player.
	 * @return The reason, empty when no fallback happened or the backend gave none.
	 */
	[[nodiscard]] auto getRendererFallbackReason() const -> const std::string& { return m_rendererFallbackReason; }

	/**
	 * @brief
	 *  State of the application.
	 */
	enum struct State : uint8_t {
		Created,///< Application just created.
		Running,///< Application is running.
		Stopped,///< Application Stopped.
		Error///< Application in error.
	};

	/**
	 * @brief
	 *  Get the application's state.
	 * @return The current application's state.
	 */
	[[nodiscard]] auto getState() const -> const State& { return m_state; }

	/**
	 * @brief
	 *  Set the process exit code returned by `main` once the application stops.
	 * @param[in] iCode The exit code (0 means success).
	 */
	void setExitCode(const int iCode) { m_exitCode = iCode; }

	/**
	 * @brief
	 *  Get the process exit code.
	 * @return The exit code, 1 when the application ended in the Error state and no code was set.
	 */
	[[nodiscard]] auto getExitCode() const -> int {
		return m_exitCode == 0 && m_state == State::Error ? 1 : m_exitCode;
	}

	/**
	 * @brief
	 *  Get the application's time stepper.
	 * @return The application's time stepper.
	 */
	[[nodiscard]] auto getTimeStep() const -> const core::Timestep& { return m_stepper; }

	/**
	 * @brief
	 *  Access to the font library.
	 * @return The Font Library.
	 */
	[[nodiscard]] auto getFontLibrary() -> data::fonts::FontLibrary& { return m_fontLibrary; }

	/**
	 * @brief
	 *  Access to the font library.
	 * @return The Font Library.
	 */
	[[nodiscard]] auto getFontLibrary() const -> const data::fonts::FontLibrary& { return m_fontLibrary; }

	/**
	 * @brief
	 *  Access to the task scheduler.
	 * @return The task scheduler.
	 */
	[[nodiscard]] auto getTaskScheduler() -> core::task::Scheduler& { return m_scheduler; }

	/**
	 * @brief
	 *  Engine state shared by the scenes of this application (screen transition, settings, voxel meshes).
	 * @return The engine context.
	 */
	[[nodiscard]] auto getEngineContext() -> EngineContext& { return *mp_engineContext; }

	/**
	 * @brief
	 *  The renderer of the application's engine context.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getRenderer() -> renderer::Renderer&;

	/**
	 * @brief
	 *  Access to the task scheduler.
	 * @return The task scheduler.
	 */
	[[nodiscard]] auto getTaskScheduler() const -> const core::task::Scheduler& { return m_scheduler; }

	/**
	 * @brief
	 *  Access to the hot reload of the assets.
	 * @return The hot reload.
	 */
	[[nodiscard]] auto getHotReload() -> HotReload& { return m_hotReload; }

	/**
	 * @brief
	 *  Access to the GUIDs of the assets of the asset directories (or of the open pack).
	 * @return The asset registry.
	 */
	[[nodiscard]] auto getAssetRegistry() -> data::assets::AssetRegistry& { return m_assetRegistry; }

	/**
	 * @brief
	 *  Access to the GUIDs of the assets of the asset directories (or of the open pack).
	 * @return The asset registry.
	 */
	[[nodiscard]] auto getAssetRegistry() const -> const data::assets::AssetRegistry& { return m_assetRegistry; }

	/**
	 * @brief
	 *  Turn the hot reload on or off; it stays off while an asset pack is open.
	 * @param[in] iEnabled True to watch the asset directories.
	 */
	void setHotReloadEnabled(bool iEnabled);

	/**
	 * @brief
	 *  Open an asset pack file for runtime loading.
	 * @param[in] iPackFile Path to the pack file.
	 * @return True if the pack was opened successfully.
	 */
	auto openPack(const std::filesystem::path& iPackFile) -> bool;

	/**
	 * @brief
	 *  Close the current asset pack.
	 */
	void closePack();

	/**
	 * @brief
	 *  Check if an asset pack is currently open.
	 * @return True if a pack is open.
	 */
	[[nodiscard]] auto hasOpenPack() const -> bool;

	/**
	 * @brief
	 *  Check whether assets are read from packs: an asset pack is open or extension packs are mounted.
	 * @return True when `loadFromPack` may find an asset.
	 */
	[[nodiscard]] auto hasPackedAssets() const -> bool { return hasOpenPack() || !m_extensions.isEmpty(); }

	/**
	 * @brief
	 *  Read an asset from the mounted extension packs (the last mounted first), else from the open pack.
	 * @param[in] iPath The asset path inside the pack.
	 * @return The raw asset data, or nullopt if not found.
	 */
	[[nodiscard]] auto loadFromPack(const std::string& iPath) const -> std::optional<std::vector<uint8_t>>;

	/**
	 * @brief
	 *  Check if a mounted extension pack or the open pack contains an asset.
	 * @param[in] iPath The asset path inside the pack.
	 * @return True if the asset exists in a pack.
	 */
	[[nodiscard]] auto packContains(const std::string& iPath) const -> bool;

	/**
	 * @brief
	 *  Access the extension packs mounted over the assets (mods of a game, plugins of a project).
	 * @return The extension registry.
	 */
	[[nodiscard]] auto getExtensions() -> data::assets::pack::ExtensionRegistry& { return m_extensions; }

	/**
	 * @brief
	 *  Access the extension packs mounted over the assets (mods of a game, plugins of a project).
	 * @return The extension registry.
	 */
	[[nodiscard]] auto getExtensions() const -> const data::assets::pack::ExtensionRegistry& { return m_extensions; }

	/**
	 * @brief
	 *  Replace the mounted extension packs by these ones, then reload the loaded assets that a pack overrides or no
	 *  longer overrides (`HotReload::reloadAssets`).
	 * @param[in] iSources `.owlmod` files or pack folders; empty unmounts every pack.
	 * @param[in] iLoadOrder Rank of some packs by id, replacing the `loadOrder` of their manifest.
	 * @return The number of packs mounted.
	 */
	auto setExtensionSources(const std::vector<std::filesystem::path>& iSources,
							 const std::unordered_map<std::string, int32_t>& iLoadOrder = {}) -> size_t;

	/**
	 * @brief
	 *  Access the choices of the player over the mods of the game (configured by the game runner).
	 * @return The mod manager.
	 */
	[[nodiscard]] auto getModManager() -> data::assets::pack::ModManager& { return m_modManager; }

	/**
	 * @brief
	 *  Access the choices of the player over the mods of the game, read only.
	 * @return The mod manager.
	 */
	[[nodiscard]] auto getModManager() const -> const data::assets::pack::ModManager& { return m_modManager; }

	/**
	 * @brief
	 *  Mount the mods the player enabled, in the order chosen, and save the choices; nothing when the mod manager is
	 *  not configured.
	 * @return The number of packs mounted.
	 */
	auto applyMods() -> size_t;

	/**
	 * @brief
	 *  Access the native plugins of the mounted packs (`setExtensionSources` and `syncPlugins` load them).
	 * @return The plugin manager.
	 */
	[[nodiscard]] auto getPlugins() -> plugin::PluginManager& { return m_plugins; }

	/**
	 * @brief
	 *  Access the native plugins of the mounted packs, read only.
	 * @return The plugin manager.
	 */
	[[nodiscard]] auto getPlugins() const -> const plugin::PluginManager& { return m_plugins; }

	/**
	 * @brief
	 *  Load the native plugins of the mounted packs the game allows, unload the others (after a mount made on the
	 *  registry directly, or a change of `ExtensionRegistry::setNativePluginsAllowed`), and register the components of
	 *  their entry scripts.
	 * @return The number of plugins loaded.
	 */
	auto syncPlugins() -> size_t;

	/**
	 * @brief
	 *  Access the pack reader.
	 * @return The pack reader (may not be open).
	 */
	[[nodiscard]] auto getPackReader() const -> const data::assets::pack::PackReader& { return m_packReader; }

private:
	/**
	 * @brief
	 *  Helper function used to search for assets location.
	 * @param[in] iPattern The pattern to search for.
	 * @return Optional path for the asse if found.
	 */
	[[nodiscard]] auto searchAssets(const std::string& iPattern) const -> std::optional<std::filesystem::path>;

	/**
	 * @brief
	 *  Add an asset directory the application found by itself, with its origin.
	 * @param[in] iDir The asset directory.
	 * @param[in] iOrigin Where it comes from.
	 */
	void addFoundAssetDirectory(const AssetDirectory& iDir, AssetOrigin iOrigin);

	/**
	 * @brief
	 *  Create the main window for the current renderer and initialise the input for it.
	 */
	void createMainWindow();

	/**
	 * @brief
	 *  Whether the main window exists: a GLFW window that failed to open (no display) is not usable.
	 * @return True when the window can be drawn in.
	 */
	[[nodiscard]] auto hasUsableWindow() const -> bool;

	/**
	 * @brief
	 *  Replace a renderer that could not start by its fallback: the window is created again for it.
	 * @return True when the fallback renderer is ready.
	 */
	auto fallBackRenderer() -> bool;

	/**
	 * @brief
	 *  Runs the application.
	 */
	void run();

	/**
	 * @brief
	 *  Runs one frame of the main loop, as the browser calls it on the Web.
	 * @return False once the application stops running.
	 */
	auto runFrame() -> bool;

#if defined(OWL_PLATFORM_WEB)
	/**
	 * @brief
	 *  Hands the main loop to the browser: one frame per animation frame, then the shutdown and the exit of the page
	 *  with the application's exit code.
	 * @param[in] iApp The application, kept until its last frame.
	 */
	static void runInBrowser(shared<Application> iApp);

	/**
	 * @brief
	 *  Writes the files the page fetched before main (the game: `files.json`) into the file system of the program.
	 */
	static void installPageFiles();
#endif

	/**
	 * @brief
	 *  Action on window close.
	 * @param[in] iEvent The close event.
	 * @return True if succeeded.
	 */
	auto onWindowClosed(const event::WindowCloseEvent& iEvent) -> bool;

	/**
	 * @brief
	 *  Action on window resize.
	* @param[in,out] iEvent the resize event.
	* @return True if succeeded.
	*/
	auto onWindowResized(const event::WindowResizeEvent& iEvent) -> bool;

	/**
	 * @brief
	 *  Give the frame pacer the rate of the limits and of the focus and size of the window.
	 */
	void updatePacing();

	/// Pointer to the window.
	uniq<window::Window> mp_appWindow;
	/// Pointer to the GUI Layer.
	shared<gui::UiLayer> mp_imGuiLayer = nullptr;
	/// Running state.
	State m_state = State::Created;
	/// Process exit code returned by `main`.
	int m_exitCode = 0;
	/// If Window minimized.
	bool m_minimized = false;
	/// True while the main-loop phases are timed.
	bool m_frameTimingsEnabled = false;
	/// Phase timings of the last completed main-loop iteration.
	FrameTimings m_lastFrameTimings;
	/// Cap on main-loop iterations per second, 0 for none.
	uint32_t m_frameRateLimit = 0;
	/// Cap on main-loop iterations per second out of focus or minimized, 0 for none.
	uint32_t m_backgroundFrameRateLimit = 0;
	/// Rate the frame pacer runs at, from the limits and the state of the window.
	uint32_t m_pacedRate = 0;
	/// Sleeps out the rest of each period of the frame rate limit.
	core::FramePacer m_framePacer;
	/// Idle wait requested for the next iteration, zero for none.
	std::chrono::milliseconds m_idleWait{0};
	/// Iterations since the last event.
	uint32_t m_quietFrames = 0;
	/// Frames run since the start (runFrame).
	uint64_t m_frameCount = 0;
	/// The stack of layers.
	app::layer::LayerStack m_layerStack;
	/// Base Path to the working Directory.
	std::filesystem::path m_workingDirectory;
	/// Base Path to the asset Directory.
	std::list<AssetDirectory> m_assetDirectories;
	/// Origin of the asset directories the application found by itself.
	std::vector<std::pair<std::filesystem::path, AssetOrigin>> m_assetOrigins;
	/// GUIDs of the assets of the asset directories.
	data::assets::AssetRegistry m_assetRegistry;
	/// Time steps management.
	core::Timestep m_stepper;
	/// Initialization parameters.
	AppParams m_initParams;
	/// The renderer that could not start and was replaced by its fallback.
	std::optional<renderer::gpu::RenderAPI::Type> m_rendererFallback;
	/// Why that renderer could not start, worded for a player (empty when it gave no reason).
	std::string m_rendererFallbackReason;
	/// The font library.
	data::fonts::FontLibrary m_fontLibrary;
	/// The application Instance.
	static Application* s_instance;
	/// The task Scheduler.
	core::task::Scheduler m_scheduler;
	/// Watches the asset directories and reloads what changed.
	HotReload m_hotReload;
	/// Engine state shared by the scenes, released before the renderer shuts down.
	uniq<EngineContext> mp_engineContext = mkUniq<EngineContext>();
	/// The asset pack reader.
	data::assets::pack::PackReader m_packReader;
	/// Extension packs mounted over the assets, asked before the pack.
	data::assets::pack::ExtensionRegistry m_extensions;
	/// Choices of the player over the mods of the game.
	data::assets::pack::ModManager m_modManager;
	/// Native plugins of the mounted packs.
	plugin::PluginManager m_plugins;
	/// Mark the body of the entry point (main, android_main) as friend.
	friend auto detail::runMain(int iArgc, char** iArgv) -> int;
};

/**
 * @brief
 *  Create an application (Must be defined in the client).
 * @param[in] iArgc Number of arguments.
 * @param[in] iArgv List of argument.
 * @return The application.
 */
extern auto createApplication(int iArgc, char** iArgv) -> shared<Application>;

}// namespace owl::app
