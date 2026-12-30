/**
 * @file SettingsManager.h
 * @author Silmaen
 * @date 14/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/FormatVersion.h"
#include "renderer/QualitySettings.h"
#include "sound/Mixer.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace owl::scene {
/**
 * @brief
 *  Persistent game settings with defaults + user overrides.
 *
 * Two-layer key-value store: game defaults (from game_settings.yml in assets)
 * overlaid with user overrides (settings.yml in user directory). Settings
 * persist across scene transitions and game launches.
 *
 * Built-in keys (resolution, fullscreen, vsync, frame rate limit, volumes, language) can be auto-applied to
 * engine subsystems via applyBuiltins().
 */
class OWL_API SettingsManager final {
public:
	/**
	 * @brief
	 *  Default constructor: empty state.
	 */
	SettingsManager() = default;

	/// Value type (same as GameState::Value).
	using Value = std::variant<int64_t, float, std::string, bool>;

	/**
	 * @brief
	 *  Set the game name (for user directory path).
	 * @param[in] iGameName The game name.
	 */
	void setGameName(const std::string& iGameName);

	/**
	 * @brief
	 *  Get the game's user directory (parent of saves/).
	 * @return The user directory path.
	 */
	[[nodiscard]] auto getUserDirectory() const -> std::filesystem::path;

	/**
	 * @brief
	 *  Get the user settings file path.
	 * @return Path to settings.yml in the user directory.
	 */
	[[nodiscard]] auto getSettingsPath() const -> std::filesystem::path;

	/**
	 * @brief
	 *  Load game defaults from a YAML file (game_settings.yml in assets).
	 * @param[in] iPath Path to the game defaults file.
	 */
	void loadDefaults(const std::filesystem::path& iPath);

	/**
	 * @brief
	 *  Load game defaults from a YAML string (for pack-based loading).
	 * @param[in] iContent The YAML content as a string.
	 */
	void loadDefaultsFromString(const std::string& iContent);

	/**
	 * @brief
	 *  Load user overrides from settings.yml.
	 */
	void loadUserSettings();

	/**
	 * @brief
	 *  Save user overrides to settings.yml, atomically: a failed save keeps the previous file.
	 * @return True on success.
	 */
	[[nodiscard]] auto saveUserSettings() const -> bool;

	/**
	 * @brief
	 *  Format descriptor shared by `game_settings.yml` and `settings.yml`, with its migration chain.
	 * @return The settings format.
	 */
	[[nodiscard]] static auto format() -> const core::DocumentFormat&;

	/**
	 * @brief
	 *  Set a default value for a key.
	 * @param[in] iKey The key.
	 * @param[in] iValue The default value.
	 */
	void setDefault(const std::string& iKey, Value iValue);

	/**
	 * @brief
	 *  Set a user override for a key.
	 * @param[in] iKey The key.
	 * @param[in] iValue The value.
	 */
	void set(const std::string& iKey, Value iValue);

	/**
	 * @brief
	 *  Get a setting (user override > default > nullopt).
	 * @param[in] iKey The key.
	 * @return The value, or nullopt if not found.
	 */
	[[nodiscard]] auto get(const std::string& iKey) const -> std::optional<Value>;

	/**
	 * @brief
	 *  Get a setting with a fallback.
	 * @param[in] iKey The key.
	 * @param[in] iDefault Fallback if key not found.
	 * @return The value.
	 */
	[[nodiscard]] auto get(const std::string& iKey, const Value& iDefault) const -> Value;

	/**
	 * @brief
	 *  Typed getter convenience.
	 * @tparam T The expected type.
	 * @param[in] iKey The key.
	 * @return The value if found and matching type, or nullopt.
	 */
	template<typename T>
	[[nodiscard]] auto getAs(const std::string& iKey) const -> std::optional<T> {
		if (const auto val = get(iKey); val.has_value()) {
			if (const auto* ptr = std::get_if<T>(&val.value()))
				return *ptr;
		}
		return std::nullopt;
	}

	/**
	 * @brief
	 *  Remove a user override (reverts to default).
	 * @param[in] iKey The key.
	 */
	void resetToDefault(const std::string& iKey);

	/**
	 * @brief
	 *  Reset all user overrides to defaults.
	 */
	void resetAllToDefaults();

	/**
	 * @brief
	 *  Check if a user override exists for a key.
	 * @return True when override is present.
	 * @param[in] iKey The setting key.
	 */
	[[nodiscard]] auto hasOverride(const std::string& iKey) const -> bool;

	/**
	 * @brief
	 *  Check if a key exists (in overrides or defaults).
	 * @return True when the key exists.
	 * @param[in] iKey The setting key.
	 */
	[[nodiscard]] auto has(const std::string& iKey) const -> bool;

	/**
	 * @brief
	 *  Get all keys (union of defaults and overrides).
	 * @return The std vector.
	 */
	[[nodiscard]] auto keys() const -> std::vector<std::string>;

	/**
	 * @brief
	 *  Apply built-in settings to engine subsystems (window, sound).
	 *
	 * Applies resolution, fullscreen, resizable, vsync and the present mode to the window and the frame rate limits to
	 * the application (the window settings), the `volume_*` keys to the player's volume of the mixer buses
	 * (applyVolumes), `sound_max_voices` to the voice budget of the sound backend, the language to the engine context
	 * and the reduced motion (`Accessibility`) to its screen transition, the `quality_*` keys to the renderer
	 * (`applyQuality`) and `brightness` and `gamma` to its colour encoding. The window settings apply only when the
	 * game owns the window (`setWindowOwned`, the runner) and only when they changed since the last application: an
	 * editor window is never resized nor paced, and changing another setting keeps a window the player resized.
	 */
	void applyBuiltins() const;

	/**
	 * @brief
	 *  Set whether the game owns the application window, so the window settings apply to it (the runner); Owl Nest
	 *  keeps its own window.
	 * @param[in] iOwned True when the window is the game's.
	 */
	void setWindowOwned(const bool iOwned) {
		m_windowOwned = iOwned;
		m_appliedWindow.reset();
	}

	/**
	 * @brief
	 *  Whether the game owns the application window.
	 * @return True when the window settings apply to the window.
	 */
	[[nodiscard]] auto isWindowOwned() const -> bool { return m_windowOwned; }

	/**
	 * @brief
	 *  Give the `volume_*` keys to the player's volume of the mixer buses (`volume_master` to Master,
	 *  `volume_music`, `volume_sfx`, `volume_ambient`, `volume_voice`); a missing key leaves its bus as it is.
	 * @param[in,out] ioMixer The mixer.
	 */
	void applyVolumes(sound::Mixer& ioMixer) const;

	/**
	 * @brief
	 *  Clear all data (defaults + overrides). Used for testing.
	 */
	void clear();

	/// Built-in setting key constants.
	static constexpr auto KeyResolutionWidth = "resolution_width";
	/// Built-in key for window height.
	static constexpr auto KeyResolutionHeight = "resolution_height";
	/// Built-in key for fullscreen mode.
	static constexpr auto KeyFullscreen = "fullscreen";
	/// Built-in key for resizable window.
	static constexpr auto KeyResizable = "resizable";
	/// Built-in key: vertical synchronisation of the window (bool).
	static constexpr auto KeyVSync = "vsync";
	/// Built-in key: present mode of the swap chain (`auto`, `fifo`, `mailbox`, `immediate`; Vulkan).
	static constexpr auto KeyPresentMode = "present_mode";
	/// Built-in key: most frames per second of the main loop (integer, 0 for no limit).
	static constexpr auto KeyFrameRateLimit = "frame_rate_limit";
	/// Built-in key: most frames per second while the window is out of focus or minimized (integer, 0 for no cap).
	static constexpr auto KeyBackgroundFrameRateLimit = "background_frame_rate_limit";
	/// Built-in key for master volume.
	static constexpr auto KeyVolumeMaster = "volume_master";
	/// Built-in key for music volume.
	static constexpr auto KeyVolumeMusic = "volume_music";
	/// Built-in key for SFX volume.
	static constexpr auto KeyVolumeSfx = "volume_sfx";
	/// Built-in key for the volume of the Ambient bus.
	static constexpr auto KeyVolumeAmbient = "volume_ambient";
	/// Built-in key for the volume of the Voice bus.
	static constexpr auto KeyVolumeVoice = "volume_voice";
	/// Built-in key: most sounds playing through a real source at once, the others virtual (integer, 32 by default).
	static constexpr auto KeySoundMaxVoices = "sound_max_voices";
	/// Built-in key: brightness of the world of the main view, from 0.5 to 2 (1 leaves it).
	static constexpr auto KeyBrightness = "brightness";
	/// Built-in key: gamma of the world of the main view, from 0.5 to 3 (1 leaves it).
	static constexpr auto KeyGamma = "gamma";
	/// Built-in key: code of the language of the texts (`Localisation`), applied to the engine context.
	static constexpr auto KeyLanguage = "language";
	/// Built-in key: name of the graphics quality preset (`low`, `medium`, `high`, `ultra`, `custom`).
	static constexpr auto KeyQualityPreset = "quality_preset";
	/// Built-in key: render scale of the graphics quality (inert).
	static constexpr auto KeyQualityRenderScale = "quality_render_scale";
	/// Built-in key: shadow map scale of the graphics quality.
	static constexpr auto KeyQualityShadowScale = "quality_shadow_scale";
	/// Built-in key: most shadow cascades of the graphics quality.
	static constexpr auto KeyQualityMaxCascades = "quality_max_cascades";
	/// Built-in key: levels of detail bias of the graphics quality.
	static constexpr auto KeyQualityLodBias = "quality_lod_bias";
	/// Built-in key: MSAA samples of the graphics quality (inert).
	static constexpr auto KeyQualityMsaaSamples = "quality_msaa_samples";
	/// Built-in key: particle emission scale of the graphics quality.
	static constexpr auto KeyQualityParticleScale = "quality_particle_scale";
	/// Built-in key: texture size scale of the graphics quality (inert).
	static constexpr auto KeyQualityTextureScale = "quality_texture_scale";
	/// Built-in key: steps of the march through the volumes of the graphics quality.
	static constexpr auto KeyQualityVolumeSteps = "quality_volume_steps";
	/// Built-in key: size scale of the volumetric planet clouds of the graphics quality.
	static constexpr auto KeyQualityCloudScale = "quality_cloud_scale";
	/// Built-in key: anisotropic filtering of the graphics quality (1 for off, 2, 4, 8, 16).
	static constexpr auto KeyQualityAnisotropy = "quality_anisotropy";
	/// Built-in key: screen size below which an assembly is drawn as an impostor (0 for never).
	static constexpr auto KeyQualityImpostorSize = "quality_impostor_size";
	/// Built-in key: temporal anti-aliasing of the graphics quality (a boolean, kept across the presets).
	static constexpr auto KeyQualityTemporal = "quality_temporal";
	/// Built-in key: dynamic resolution of the graphics quality (a boolean, kept across the presets).
	static constexpr auto KeyQualityDynamicResolution = "quality_dynamic_resolution";
	/// Built-in key: GPU frame time the dynamic resolution holds, in milliseconds (kept across the presets).
	static constexpr auto KeyQualityTargetFrameMs = "quality_target_frame_ms";
	/// Built-in key: frames a far shadow cascade or a still local light keeps its map (1 draws them every frame).
	static constexpr auto KeyQualityShadowCacheFrames = "quality_shadow_cache_frames";
	/// Built-in key: size on screen, in pixels, under which a far body gives back its maps (0 keeps them).
	static constexpr auto KeyQualityFarBodyPixels = "quality_far_body_pixels";
	/// Built-in key: megabytes the maps of the bodies of a scene may hold (0 for no budget).
	static constexpr auto KeyQualityBodyMemoryMb = "quality_body_memory_mb";
	/// Detail of the planet liquids, 0 to 3 (`QualitySettings::liquidDetail`).
	static constexpr auto KeyQualityLiquidDetail = "quality_liquid_detail";

	/**
	 * @brief
	 *  Read the graphics quality: the preset named by `quality_preset` (`high` when absent), each `quality_*` key
	 *  overriding the field it names.
	 * @return The quality, clamped to its ranges.
	 */
	[[nodiscard]] auto readQuality() const -> renderer::QualitySettings;

	/**
	 * @brief
	 *  Store a graphics quality as user overrides: the preset it matches (`custom` otherwise) and every field.
	 * @param[in] iQuality The quality.
	 */
	void writeQuality(const renderer::QualitySettings& iQuality);

	/**
	 * @brief
	 *  Give the renderer of the engine context the graphics quality of these settings.
	 */
	void applyQuality() const;

private:
	/**
	 * @brief
	 *  Apply the window settings that changed since the last application (all of them the first time).
	 */
	void applyWindow() const;

	/**
	 * @brief
	 *  Read a frame rate key, stored as an integer or a number.
	 * @param[in] iKey The key (`frame_rate_limit`, `background_frame_rate_limit`).
	 * @return The limit, empty when the key is absent.
	 */
	[[nodiscard]] auto readFrameRateLimit(const char* iKey) const -> std::optional<int64_t>;

	/// Game name for directory path.
	std::string m_gameName;
	/// Game defaults (from game_settings.yml).
	std::unordered_map<std::string, Value> m_defaults;
	/// User overrides (from settings.yml).
	std::unordered_map<std::string, Value> m_overrides;
	/// Window settings as last applied to the window.
	struct WindowSettings {
		/// Resolution width, if set.
		std::optional<int64_t> width;
		/// Resolution height, if set.
		std::optional<int64_t> height;
		/// Fullscreen, if set.
		std::optional<bool> fullscreen;
		/// Resizable, if set.
		std::optional<bool> resizable;
		/// Vertical synchronisation, if set.
		std::optional<bool> vsync;
		/// Present mode name, if set.
		std::optional<std::string> presentMode;
		/// Frame rate limit, if set.
		std::optional<int64_t> frameRateLimit;
		/// Frame rate limit out of focus, if set.
		std::optional<int64_t> backgroundFrameRateLimit;
		/**
		 * @brief
		 *  Compare two window settings.
		 * @param[in] iOther The other settings.
		 * @return True when equal.
		 */
		auto operator==(const WindowSettings& iOther) const -> bool = default;
	};
	/// Whether the window settings apply to the application window.
	bool m_windowOwned = false;
	/// Window settings of the last application, empty before the first one.
	mutable std::optional<WindowSettings> m_appliedWindow;
};

}// namespace owl::scene
