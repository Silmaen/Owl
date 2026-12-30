/**
 * @file SettingsManager.cpp
 * @author Silmaen
 * @date 14/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/SettingsManager.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/FormatVersionYaml.h"
#include "platform/AtomicFile.h"
#include "platform/UserDirectory.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/PresentMode.h"
#include "scene/Accessibility.h"
#include "scene/ScreenTransition.h"
#include "sound/Bus.h"
#include "sound/SoundSystem.h"


#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
namespace owl::scene {


void SettingsManager::setGameName(const std::string& iGameName) { m_gameName = iGameName; }

auto SettingsManager::getUserDirectory() const -> std::filesystem::path {
	const auto userDir = platform::getGameDirectory(m_gameName);
	if (!exists(userDir))
		create_directories(userDir);
	return userDir;
}

auto SettingsManager::getSettingsPath() const -> std::filesystem::path { return getUserDirectory() / "settings.yml"; }

namespace {

constexpr std::array<core::MigrationStep, 0> g_settingsMigrations{};
constexpr core::DocumentFormat g_settingsFormat{.name = "Settings", .migrations = g_settingsMigrations};

void serializeValue(core::YamlEmitter& iOut, const std::string& iKey, const SettingsManager::Value& iValue) {
	iOut << core::yaml::BeginMap;
	iOut << core::yaml::Key << "key" << core::yaml::Value << iKey;
	std::visit(
			[&]<typename T0>(const T0& iVal) -> auto {
				using T = std::decay_t<T0>;
				if constexpr (std::is_same_v<T, int64_t>) {
					iOut << core::yaml::Key << "type" << core::yaml::Value << "int";
					iOut << core::yaml::Key << "value" << core::yaml::Value << iVal;
				} else if constexpr (std::is_same_v<T, float>) {
					iOut << core::yaml::Key << "type" << core::yaml::Value << "float";
					iOut << core::yaml::Key << "value" << core::yaml::Value << iVal;
				} else if constexpr (std::is_same_v<T, std::string>) {
					iOut << core::yaml::Key << "type" << core::yaml::Value << "string";
					iOut << core::yaml::Key << "value" << core::yaml::Value << iVal;
				} else if constexpr (std::is_same_v<T, bool>) {
					iOut << core::yaml::Key << "type" << core::yaml::Value << "bool";
					iOut << core::yaml::Key << "value" << core::yaml::Value << iVal;
				}
			},
			iValue);
	iOut << core::yaml::EndMap;
}

auto deserializeEntries(const core::YamlNode& iNode) -> std::unordered_map<std::string, SettingsManager::Value> {
	std::unordered_map<std::string, SettingsManager::Value> result;
	if (!iNode || !iNode.isSequence())
		return result;
	for (const auto entry: iNode) {
		if (!entry["key"] || !entry["type"] || !entry["value"])
			continue;
		const auto entryKey = entry["key"].as<std::string>();
		if (const auto type = entry["type"].as<std::string>(); type == "int")
			result[entryKey] = entry["value"].as<int64_t>();
		else if (type == "float")
			result[entryKey] = entry["value"].as<float>();
		else if (type == "string")
			result[entryKey] = entry["value"].as<std::string>();
		else if (type == "bool")
			result[entryKey] = entry["value"].as<bool>();
	}
	return result;
}

auto loadSettingsEntries(core::YamlDocument& ioDocument, const std::string_view iSection,
						 const std::string_view iSourceName)
		-> std::optional<std::unordered_map<std::string, SettingsManager::Value>> {
	const auto root = ioDocument.getRoot();
	if (!core::upgradeYamlDocument(g_settingsFormat, ioDocument.getEditableRoot(), iSourceName)) {
		OWL_CORE_WARN("SettingsManager: Ignoring settings from '{}'.", iSourceName)
		return std::nullopt;
	}
	const auto entries = root[std::string{iSection}];
	if (!entries)
		return std::nullopt;
	return deserializeEntries(entries);
}

}// namespace

auto SettingsManager::format() -> const core::DocumentFormat& { return g_settingsFormat; }

void SettingsManager::loadDefaults(const std::filesystem::path& iPath) {
	if (!exists(iPath))
		return;
	try {
		const auto document = core::YamlDocument::fromFile(iPath);
		if (auto entries = loadSettingsEntries(*document, "GameSettings", iPath.string()); entries)
			m_defaults = std::move(*entries);
	} catch (...) { OWL_CORE_WARN("SettingsManager: Failed to load game settings from '{}'.", iPath.string()) }
}

void SettingsManager::loadDefaultsFromString(const std::string& iContent) {
	try {
		core::YamlDocument document{iContent};
		if (auto entries = loadSettingsEntries(document, "GameSettings", "<buffer>"); entries)
			m_defaults = std::move(*entries);
	} catch (...) { OWL_CORE_WARN("SettingsManager: Failed to parse game settings from a string.") }
}

void SettingsManager::loadUserSettings() {
	const auto path = getSettingsPath();
	if (!exists(path))
		return;
	try {
		const auto document = core::YamlDocument::fromFile(path);
		if (auto entries = loadSettingsEntries(*document, "UserSettings", path.string()); entries)
			m_overrides = std::move(*entries);
	} catch (...) { OWL_CORE_WARN("SettingsManager: Failed to load user settings from '{}'.", path.string()) }
}

auto SettingsManager::saveUserSettings() const -> bool {
	const auto path = getSettingsPath();
	std::error_code ec;
	create_directories(path.parent_path(), ec);
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	core::emitFormatVersion(out, g_settingsFormat);
	out << core::yaml::Key << "UserSettings" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& [key, value]: m_overrides) serializeValue(out, key, value);
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;
	if (const auto written = platform::writeFileAtomic(path, out.str()); !written) {
		OWL_CORE_ERROR("SettingsManager: Cannot save user settings to '{}': {}.", path.string(),
					   describe(written.error()))
		return false;
	}
	return true;
}

void SettingsManager::setDefault(const std::string& iKey, Value iValue) { m_defaults[iKey] = std::move(iValue); }

void SettingsManager::set(const std::string& iKey, Value iValue) { m_overrides[iKey] = std::move(iValue); }

auto SettingsManager::get(const std::string& iKey) const -> std::optional<Value> {
	if (const auto it = m_overrides.find(iKey); it != m_overrides.end())
		return it->second;
	if (const auto it = m_defaults.find(iKey); it != m_defaults.end())
		return it->second;
	return std::nullopt;
}

auto SettingsManager::get(const std::string& iKey, const Value& iDefault) const -> Value {
	if (const auto val = get(iKey); val.has_value())
		return val.value();
	return iDefault;
}

void SettingsManager::resetToDefault(const std::string& iKey) { m_overrides.erase(iKey); }

void SettingsManager::resetAllToDefaults() { m_overrides.clear(); }

auto SettingsManager::hasOverride(const std::string& iKey) const -> bool { return m_overrides.contains(iKey); }

auto SettingsManager::has(const std::string& iKey) const -> bool {
	return m_overrides.contains(iKey) || m_defaults.contains(iKey);
}

auto SettingsManager::keys() const -> std::vector<std::string> {
	std::unordered_set<std::string> allKeys;
	for (const auto& key: m_defaults | std::views::keys) allKeys.insert(key);
	for (const auto& key: m_overrides | std::views::keys) allKeys.insert(key);
	return {allKeys.begin(), allKeys.end()};
}

void SettingsManager::applyBuiltins() const {
	if (!app::Application::instanced())
		return;
	if (m_windowOwned)
		applyWindow();

	if (auto* mixer = app::Application::get().getEngineContext().getSound().getMixer(); mixer != nullptr)
		applyVolumes(*mixer);
	if (const auto voices = getAs<int64_t>(KeySoundMaxVoices); voices.has_value()) {
		if (auto* backend = app::Application::get().getEngineContext().getSound().getBackend(); backend != nullptr)
			backend->setMaxVoices(static_cast<uint32_t>(std::clamp<int64_t>(*voices, 1, 1024)));
	}

	if (const auto language = getAs<std::string>(KeyLanguage); language.has_value())
		app::Application::get().getEngineContext().setLanguage(language.value());

	app::Application::get().getEngineContext().getScreenTransition().setReducedMotion(
			Accessibility::read(*this).reducedMotion);
	applyQuality();
	renderer::DisplayAdjust adjust;
	const auto number = [this](const char* iKey, float& ioValue) -> void {
		if (const auto value = getAs<float>(iKey); value.has_value())
			ioValue = *value;
		else if (const auto whole = getAs<int64_t>(iKey); whole.has_value())
			ioValue = static_cast<float>(*whole);
	};
	number(KeyBrightness, adjust.brightness);
	number(KeyGamma, adjust.gamma);
	app::Application::get().getEngineContext().getRenderer().setDisplayAdjust(adjust);
}

auto SettingsManager::readQuality() const -> renderer::QualitySettings {
	auto quality = renderer::QualitySettings::fromPreset(renderer::QualityPreset::High);
	// The environment names the preset a run starts from (image tests, debugging), under the settings of the player.
	if (const char* const fromEnvironment = std::getenv("OWL_QUALITY"); fromEnvironment != nullptr) {
		if (const auto preset = renderer::QualitySettings::parsePreset(fromEnvironment); preset.has_value())
			quality = renderer::QualitySettings::fromPreset(*preset);
	}
	if (const auto name = getAs<std::string>(KeyQualityPreset); name.has_value()) {
		if (const auto preset = renderer::QualitySettings::parsePreset(*name); preset.has_value())
			quality = renderer::QualitySettings::fromPreset(*preset);
	}
	const auto number = [this](const char* iKey, auto& ioField) -> void {
		using Field = std::remove_reference_t<decltype(ioField)>;
		if (const auto value = getAs<float>(iKey); value.has_value())
			ioField = static_cast<Field>(*value);
		else if (const auto whole = getAs<int64_t>(iKey); whole.has_value())
			ioField = static_cast<Field>(*whole);
	};
	number(KeyQualityRenderScale, quality.renderScale);
	number(KeyQualityShadowScale, quality.shadowScale);
	number(KeyQualityMaxCascades, quality.maxCascades);
	number(KeyQualityLodBias, quality.lodBias);
	number(KeyQualityMsaaSamples, quality.msaaSamples);
	number(KeyQualityParticleScale, quality.particleScale);
	number(KeyQualityTextureScale, quality.textureScale);
	number(KeyQualityVolumeSteps, quality.volumeSteps);
	number(KeyQualityCloudScale, quality.cloudScale);
	number(KeyQualityAnisotropy, quality.anisotropy);
	number(KeyQualityImpostorSize, quality.impostorScreenSize);
	// The environment turns the temporal anti-aliasing on for a run (image tests), under the settings of the player.
	if (const char* const temporal = std::getenv("OWL_TEMPORAL_AA"); temporal != nullptr)
		quality.temporalAntiAliasing = std::string_view{temporal} == "1";
	if (const auto temporal = getAs<bool>(KeyQualityTemporal); temporal.has_value())
		quality.temporalAntiAliasing = *temporal;
	if (const auto dynamic = getAs<bool>(KeyQualityDynamicResolution); dynamic.has_value())
		quality.dynamicResolution = *dynamic;
	number(KeyQualityTargetFrameMs, quality.targetFrameMs);
	number(KeyQualityShadowCacheFrames, quality.shadowCacheFrames);
	number(KeyQualityFarBodyPixels, quality.farBodyPixels);
	number(KeyQualityBodyMemoryMb, quality.bodyMemoryMb);
	number(KeyQualityLiquidDetail, quality.liquidDetail);
	return quality.clamped();
}

void SettingsManager::writeQuality(const renderer::QualitySettings& iQuality) {
	const auto quality = iQuality.clamped();
	set(KeyQualityPreset, std::string{renderer::QualitySettings::presetName(quality.getPreset())});
	set(KeyQualityRenderScale, quality.renderScale);
	set(KeyQualityShadowScale, quality.shadowScale);
	set(KeyQualityMaxCascades, static_cast<int64_t>(quality.maxCascades));
	set(KeyQualityLodBias, quality.lodBias);
	set(KeyQualityMsaaSamples, static_cast<int64_t>(quality.msaaSamples));
	set(KeyQualityParticleScale, quality.particleScale);
	set(KeyQualityTextureScale, quality.textureScale);
	set(KeyQualityVolumeSteps, static_cast<int64_t>(quality.volumeSteps));
	set(KeyQualityCloudScale, quality.cloudScale);
	set(KeyQualityAnisotropy, static_cast<int64_t>(quality.anisotropy));
	set(KeyQualityImpostorSize, quality.impostorScreenSize);
	set(KeyQualityTemporal, quality.temporalAntiAliasing);
	set(KeyQualityDynamicResolution, quality.dynamicResolution);
	set(KeyQualityTargetFrameMs, quality.targetFrameMs);
	set(KeyQualityShadowCacheFrames, static_cast<int64_t>(quality.shadowCacheFrames));
	set(KeyQualityFarBodyPixels, quality.farBodyPixels);
	set(KeyQualityBodyMemoryMb, static_cast<int64_t>(quality.bodyMemoryMb));
	set(KeyQualityLiquidDetail, static_cast<int64_t>(quality.liquidDetail));
}

void SettingsManager::applyQuality() const {
	if (app::Application::instanced())
		app::Application::get().getEngineContext().getRenderer().setQuality(readQuality());
}

auto SettingsManager::readFrameRateLimit(const char* iKey) const -> std::optional<int64_t> {
	if (const auto whole = getAs<int64_t>(iKey); whole.has_value())
		return whole;
	if (const auto number = getAs<float>(iKey); number.has_value())
		return static_cast<int64_t>(std::lround(*number));
	return std::nullopt;
}

void SettingsManager::applyWindow() const {
	const WindowSettings wanted{.width = getAs<int64_t>(KeyResolutionWidth),
								.height = getAs<int64_t>(KeyResolutionHeight),
								.fullscreen = getAs<bool>(KeyFullscreen),
								.resizable = getAs<bool>(KeyResizable),
								.vsync = getAs<bool>(KeyVSync),
								.presentMode = getAs<std::string>(KeyPresentMode),
								.frameRateLimit = readFrameRateLimit(KeyFrameRateLimit),
								.backgroundFrameRateLimit = readFrameRateLimit(KeyBackgroundFrameRateLimit)};
	const WindowSettings applied = m_appliedWindow.value_or(WindowSettings{});
	const bool first = !m_appliedWindow.has_value();
	auto& window = app::Application::get().getWindow();
	if (wanted.width && wanted.height && (first || wanted.width != applied.width || wanted.height != applied.height))
		window.setSize(static_cast<uint32_t>(*wanted.width), static_cast<uint32_t>(*wanted.height));
	if (wanted.fullscreen && (first || wanted.fullscreen != applied.fullscreen))
		window.setFullscreen(*wanted.fullscreen);
	if (wanted.resizable && (first || wanted.resizable != applied.resizable))
		window.setResizable(*wanted.resizable);
	if (wanted.vsync && (first || wanted.vsync != applied.vsync))
		window.setVSync(*wanted.vsync);
	if (wanted.presentMode && (first || wanted.presentMode != applied.presentMode)) {
		const auto mode = renderer::gpu::parsePresentMode(*wanted.presentMode);
		if (!mode)
			OWL_CORE_WARN("Settings: Unknown present mode '{}', kept as it is.", *wanted.presentMode)
		else
			app::Application::get().getRenderer().getDevice().setPresentModePreference(*mode);
	}
	if (wanted.frameRateLimit && (first || wanted.frameRateLimit != applied.frameRateLimit))
		app::Application::get().setFrameRateLimit(static_cast<uint32_t>(std::max<int64_t>(*wanted.frameRateLimit, 0)));
	if (wanted.backgroundFrameRateLimit &&
		(first || wanted.backgroundFrameRateLimit != applied.backgroundFrameRateLimit))
		app::Application::get().setBackgroundFrameRateLimit(
				static_cast<uint32_t>(std::max<int64_t>(*wanted.backgroundFrameRateLimit, 0)));
	m_appliedWindow = wanted;
}

void SettingsManager::applyVolumes(sound::Mixer& ioMixer) const {
	for (const auto& [key, bus]:
		 {std::pair{KeyVolumeMaster, sound::Bus::Master}, std::pair{KeyVolumeMusic, sound::Bus::Music},
		  std::pair{KeyVolumeSfx, sound::Bus::SFX}, std::pair{KeyVolumeAmbient, sound::Bus::Ambient},
		  std::pair{KeyVolumeVoice, sound::Bus::Voice}}) {
		if (const auto volume = getAs<float>(key); volume.has_value())
			ioMixer.setUserVolume(bus, volume.value());
	}
}

void SettingsManager::clear() {
	m_defaults.clear();
	m_overrides.clear();
	m_gameName.clear();
	m_appliedWindow.reset();
}

}// namespace owl::scene
