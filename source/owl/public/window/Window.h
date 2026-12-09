/**
 * @file Window.h
 * @author Silmaen
 * @date 04/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "event/Event.h"
#include "math/vectors.h"
#include "renderer/gpu/GraphContext.h"
#include "renderer/gpu/RenderAPI.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

/**
 * @brief
 *  Base namespace for window management.
 */
namespace owl::renderer::gpu {
class RenderDevice;
}// namespace owl::renderer::gpu

namespace owl::window {
/**
 * @brief
 *  Types of input Manager.
 */
enum struct Type : uint8_t {
	Null,///< Windows null
	Glfw,///< Windows managed by Glfw library.
	Android///< Window of the Android native activity.
};

/// Window type of the platform: the native activity on Android, GLFW elsewhere.
#ifdef OWL_PLATFORM_ANDROID
constexpr Type g_NativeType = Type::Android;///< The native activity.
#else
constexpr Type g_NativeType = Type::Glfw;///< A GLFW window.
#endif

/**
 * @brief
 *  Cursor visibility / capture mode.
 */
enum struct CursorMode : uint8_t {
	Normal,///< Standard visible, free cursor.
	Disabled,///< Cursor hidden and locked to the window for mouse-look (motion reported as raw/virtual deltas).
	Hidden///< Cursor hidden over the window but free: the game draws its own (a held object, an action icon).
};

/**
 * @brief
 *  Next cursor mode of a scene that may capture or hide the cursor: a captured cursor is given back as soon as the
 *  scene no longer wants capture (scene change, system stopped) or the user asks for it; a free one is captured only on
 *  request. A cursor that is not captured is hidden while the scene draws its own.
 * @param[in] iCurrent Current cursor mode.
 * @param[in] iWantsCapture Whether the active scene wants the cursor captured.
 * @param[in] iCaptureRequested Whether the user asked to capture (a click on the game).
 * @param[in] iReleaseRequested Whether the user asked to release (Escape).
 * @param[in] iWantsHidden Whether the active scene draws its own cursor (`Scene::wantsCursorHidden`).
 * @return The cursor mode to apply.
 */
[[nodiscard]] constexpr auto nextCursorMode(const CursorMode iCurrent, const bool iWantsCapture,
											const bool iCaptureRequested, const bool iReleaseRequested,
											const bool iWantsHidden = false) -> CursorMode {
	const bool captured = iCurrent == CursorMode::Disabled ? !iReleaseRequested : iCaptureRequested;
	if (iWantsCapture && captured)
		return CursorMode::Disabled;
	return iWantsHidden ? CursorMode::Hidden : CursorMode::Normal;
}

/**
 * @brief
 *  Cursor capture of a running scene that remembers why the cursor was given back: a cursor the scene gave back by
 *  itself (a dialogue pausing the walker) is captured again as soon as the scene wants it, one the user freed with
 *  Escape waits for a click.
 */
struct CursorCapture {
	/// Whether the scene gave the cursor back by itself and takes it again without a click.
	bool resume = false;

	/**
	 * @brief
	 *  Next cursor mode, see `nextCursorMode`; a pending resume counts as a capture request.
	 * @param[in] iCurrent Current cursor mode.
	 * @param[in] iWantsCapture Whether the active scene wants the cursor captured.
	 * @param[in] iCaptureRequested Whether the user asked to capture (a click on the game).
	 * @param[in] iReleaseRequested Whether the user asked to release (Escape).
	 * @param[in] iWantsHidden Whether the active scene draws its own cursor (`Scene::wantsCursorHidden`).
	 * @return The cursor mode to apply.
	 */
	[[nodiscard]] constexpr auto next(const CursorMode iCurrent, const bool iWantsCapture, const bool iCaptureRequested,
									  const bool iReleaseRequested, const bool iWantsHidden = false) -> CursorMode {
		const auto mode =
				nextCursorMode(iCurrent, iWantsCapture, iCaptureRequested || resume, iReleaseRequested, iWantsHidden);
		if (iReleaseRequested || mode == CursorMode::Disabled)
			resume = false;
		else if (iCurrent == CursorMode::Disabled)
			resume = true;
		return mode;
	}

	/**
	 * @brief
	 *  Forget a pending resume (play stopped).
	 */
	constexpr void reset() { resume = false; }
};

/**
 * @brief
 *  Native windowing platform (display server) used by the window manager.
 */
enum struct Platform : uint8_t {
	Auto,///< Let the window manager pick (Wayland when available on Linux, X11 otherwise).
	Wayland,///< Native Wayland.
	X11,///< X11 (native X server or XWayland).
	Win32,///< Windows desktop.
	Android,///< Android native activity.
	Browser,///< The canvas of a Web page.
	None///< No native platform (null window, headless, unsupported).
};

/// Name of the environment variable that overrides the requested platform (`auto`, `wayland` or `x11`).
constexpr std::string_view g_PlatformEnvVar = "OWL_WINDOW_PLATFORM";

/**
 * @brief
 *  Parse a platform name (case-insensitive: `auto`, `wayland`, `x11`, `win32`, `none`).
 * @param[in] iName The name to parse.
 * @return The platform, or `std::nullopt` when the name is not recognised.
 */
OWL_API auto parsePlatform(std::string_view iName) -> std::optional<Platform>;

/**
 * @brief
 *  Lower-case name of a platform, as accepted by parsePlatform().
 * @param[in] iPlatform The platform.
 * @return The platform name.
 */
OWL_API auto platformName(Platform iPlatform) -> std::string_view;

/**
 * @brief
 *  Resolve the platform to request, the environment variable taking precedence over the configured value.
 * @param[in] iConfigured The platform from the application parameters.
 * @param[in] iEnvValue Value of #g_PlatformEnvVar, or `std::nullopt` when unset; an unknown value is ignored.
 * @return The platform to request.
 */
OWL_API auto resolvePlatform(Platform iConfigured, const std::optional<std::string_view>& iEnvValue) -> Platform;

/**
 * @brief
 *  Turn an application name into a desktop application identifier (Wayland `app_id`, X11 `WM_CLASS`).
 *
 * Lower-cases ASCII letters, keeps digits, `.`, `-` and `_`, maps spaces to `-` and drops anything else.
 * @param[in] iName The application name.
 * @return The identifier, `owl-engine` when nothing usable remains.
 */
OWL_API auto makeAppId(std::string_view iName) -> std::string;

/**
 * @brief
 *  Structure holding base windows properties.
 */
struct Properties {
	/// Type of Window manager.
	Type winType = g_NativeType;
	/// Window title.
	std::string title = "Owl Engine";
	/// Path to the icons in the assets.
	std::string iconPath;
	/// Width.
	uint32_t width = 1600;
	/// Height.
	uint32_t height = 900;
	/// Requested native platform (already resolved against the environment).
	Platform platform = Platform::Auto;
	/// Desktop application identifier (Wayland `app_id`, X11 `WM_CLASS`); derived from the title when empty.
	std::string appId;
	/// Under Wayland, write a user desktop entry so the compositor can show the icon.
	bool installDesktopEntry = true;
	/// The graphics device presenting to the window (its graphics API picks the surface).
	renderer::gpu::RenderDevice* device = nullptr;
};

/**
 * @brief
 *  Abstract Window class.
 */
class OWL_API Window {
public:
	/// Call back function's type.
	using EventCallback = std::function<void(event::Event&)>;

	Window() = default;

	Window(const Window&) = delete;

	Window(Window&&) = delete;

	auto operator=(const Window&) -> Window& = delete;

	auto operator=(Window&&) -> Window& = delete;

	virtual ~Window();

	/**
	 * @brief
	 *  Function called at Update Time.
	 */
	virtual void onUpdate() = 0;

	/**
	 * @brief
	 *  Get Size attribute of width.
	 * @return The window's width.
	 */
	[[nodiscard]] virtual auto getWidth() const -> uint32_t = 0;

	/**
	 * @brief
	 *  Get Size attribute of height.
	 * @return The window's height.
	 */
	[[nodiscard]] virtual auto getHeight() const -> uint32_t = 0;

	/**
	 * @brief
	 *  Access to texture's size.
	 * @return Texture's size.
	 */
	[[nodiscard]] virtual auto getSize() const -> const math::vec2ui& = 0;

	/**
	 * @brief
	 *  Get the type of window manager.
	 * @return The window manager's type.
	 */
	[[nodiscard]] virtual auto getType() const -> Type = 0;

	/**
	 * @brief
	 *  Get the native platform actually in use.
	 * @return The platform (Platform::None for a null window).
	 */
	[[nodiscard]] virtual auto getPlatform() const -> Platform = 0;

	/**
	 * @brief
	 *  Get the content scale (DPI factor) reported for the window.
	 * @return The horizontal and vertical scale, 1.0 for a standard-density display.
	 */
	[[nodiscard]] virtual auto getContentScale() const -> math::vec2 = 0;

	/**
	 * @brief
	 *  Number of frames handed to the presentation engine since the window was created.
	 * @return The frame count.
	 */
	[[nodiscard]] virtual auto getPresentedFrames() const -> uint64_t = 0;

	/**
	 * @brief
	 *  Define the Event Callback function.
	 * @param[in] iCallback The new callback function.
	 */
	virtual void setEventCallback(const EventCallback& iCallback) = 0;

	/**
	 * @brief
	 *  St the VSync.
	 * @param[in] iEnabled Should VSync enabled.
	 */
	virtual void setVSync(bool iEnabled) = 0;

	/**
	 * @brief
	 *  Check for VSync.
	 * @return True if VSync enabled.
	 */
	[[nodiscard]] virtual auto isVSync() const -> bool = 0;

	/**
	 * @brief
	 *  Trade the display pacing of vertical sync for a lower input latency: Vulkan presents in MAILBOX mode and the
	 *  window no longer sleeps to the refresh period, so the GPU renders as many frames as it can.
	 * @param[in] iEnabled True for the low-latency present.
	 */
	virtual void setLowLatencyPresent(bool iEnabled) = 0;

	/**
	 * @brief
	 *  Access to the Native Window.
	 * @return Native window's raw pointer.
	 */
	[[nodiscard]] virtual auto getNativeWindow() const -> void* = 0;

	/**
	 * @brief
	 *  Helper for Window creation.
	 * @param[in] iProps The window properties.
	 * @return Pointer to the window.
	 */
	static auto create(const Properties& iProps = Properties()) -> uniq<Window>;

	/**
	 * @brief
	 *  Access to the graph context.
	 * @return Graph context.
	 */
	[[nodiscard]] auto getGraphContext() const -> renderer::gpu::GraphContext* { return m_context.get(); }

	/**
	 * @brief
	 *  Set the window title.
	 * @param[in] iTitle The new title.
	 */
	virtual void setTitle(const std::string& iTitle) = 0;

	/**
	 * @brief
	 *  Set fullscreen mode.
	 * @param[in] iFullscreen True for fullscreen, false for windowed.
	 */
	virtual void setFullscreen(bool iFullscreen) = 0;

	/**
	 * @brief
	 *  Check if the window is in fullscreen mode.
	 * @return True if fullscreen.
	 */
	[[nodiscard]] virtual auto isFullscreen() const -> bool = 0;

	/**
	 * @brief
	 *  Check if the window has the input focus.
	 * @return True if the window is focused.
	 */
	[[nodiscard]] virtual auto isFocused() const -> bool = 0;

	/**
	 * @brief
	 *  Sleep until an input or window event arrives, or the timeout elapses, and dispatch the events.
	 * @param[in] iTimeout Longest wait.
	 */
	virtual void waitEvents(std::chrono::milliseconds iTimeout) = 0;

	/**
	 * @brief
	 *  End a waitEvents() early. Callable from any thread.
	 */
	virtual void wakeUp() = 0;

	/**
	 * @brief
	 *  Set whether the window is resizable.
	 * @param[in] iResizable True to allow resizing.
	 */
	virtual void setResizable(bool iResizable) = 0;

	/**
	 * @brief
	 *  Set the window size.
	 * @param[in] iWidth New width in pixels.
	 * @param[in] iHeight New height in pixels.
	 */
	virtual void setSize(uint32_t iWidth, uint32_t iHeight) = 0;

	/**
	 * @brief
	 *  Set the window icon from an image file.
	 * @param[in] iIconPath Path to the icon image (PNG recommended).
	 */
	virtual void setIcon(const std::filesystem::path& iIconPath) = 0;

	/**
	 * @brief
	 *  Set the cursor mode (visible/free or hidden/locked for mouse-look).
	 * @param[in] iMode The cursor mode.
	 */
	virtual void setCursorMode(CursorMode iMode) = 0;

	/**
	 * @brief
	 *  Get the current cursor mode.
	 * @return The cursor mode.
	 */
	[[nodiscard]] virtual auto getCursorMode() const -> CursorMode = 0;

	/**
	 * @brief
	 *  Terminate the window.
	 */
	virtual void shutdown() = 0;

protected:
	/// Pointer to the Graphic Context.
	uniq<renderer::gpu::GraphContext> m_context;
	/// The graphics device presenting to the window.
	renderer::gpu::RenderDevice* mp_device = nullptr;

	/**
	 * @brief
	 *  The graphics API of the device presenting to the window.
	 * @return The API, Null without a device.
	 */
	[[nodiscard]] auto getRenderApi() const -> renderer::gpu::RenderAPI::Type;
};

}// namespace owl::window
