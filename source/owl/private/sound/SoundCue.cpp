/**
 * @file SoundCue.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "sound/SoundCue.h"

#include "core/FormatVersionYaml.h"
#include "core/YamlEmitter.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "platform/AtomicFile.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>

namespace owl::sound {

namespace {

constexpr std::array<core::MigrationStep, 0> g_soundCueMigrations{};
constexpr core::DocumentFormat g_soundCueFormat{.name = "SoundCue", .migrations = g_soundCueMigrations};

auto splitMix(uint64_t& ioState) -> uint64_t {
	ioState += 0x9e3779b97f4a7c15ULL;
	uint64_t value = ioState;
	value = (value ^ (value >> 30u)) * 0xbf58476d1ce4e5b9ULL;
	value = (value ^ (value >> 27u)) * 0x94d049bb133111ebULL;
	return value ^ (value >> 31u);
}

// A value in [-1, 1) from the top 24 bits.
auto toSigned(const uint64_t iValue) -> float {
	return static_cast<float>(iValue >> 40u) / static_cast<float>(1u << 23u) - 1.f;
}

auto parseVariant(const core::YamlNode& iNode) -> SoundVariant {
	return {.file = data::assets::toAssetPath(iNode["file"].as<std::string>("")),
			.trimStart = std::max(0.f, iNode["trimStart"].as<float>(0.f)),
			.trimEnd = std::max(0.f, iNode["trimEnd"].as<float>(0.f)),
			.loopStart = std::max(0.f, iNode["loopStart"].as<float>(0.f)),
			.loopEnd = std::max(0.f, iNode["loopEnd"].as<float>(0.f)),
			.weight = std::max(0.f, iNode["weight"].as<float>(1.f))};
}

}// namespace

auto SoundCue::isCue(const std::filesystem::path& iPath) -> bool { return iPath.extension() == fileExtension(); }

auto SoundCue::format() -> const core::DocumentFormat& { return g_soundCueFormat; }

auto SoundCue::serializeToString() const -> std::string {
	core::YamlEmitter out;
	out << core::yaml::BeginMap;
	out << core::yaml::Key << "SoundCue" << core::yaml::Value << "";
	core::emitFormatVersion(out, g_soundCueFormat);
	out << core::yaml::Key << "volume" << core::yaml::Value << volume;
	out << core::yaml::Key << "volumeJitter" << core::yaml::Value << volumeJitter;
	out << core::yaml::Key << "pitch" << core::yaml::Value << pitch;
	out << core::yaml::Key << "pitchJitter" << core::yaml::Value << pitchJitter;
	out << core::yaml::Key << "loop" << core::yaml::Value << loop;
	out << core::yaml::Key << "bus" << core::yaml::Value << std::string{getBusName(bus)};
	out << core::yaml::Key << "variants" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& variant: variants) {
		out << core::yaml::BeginMap;
		out << core::yaml::Key << "file" << core::yaml::Value << data::assets::toAssetReference(variant.file);
		out << core::yaml::Key << "trimStart" << core::yaml::Value << variant.trimStart;
		out << core::yaml::Key << "trimEnd" << core::yaml::Value << variant.trimEnd;
		out << core::yaml::Key << "loopStart" << core::yaml::Value << variant.loopStart;
		out << core::yaml::Key << "loopEnd" << core::yaml::Value << variant.loopEnd;
		out << core::yaml::Key << "weight" << core::yaml::Value << variant.weight;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;
	return std::string{out.str()};
}

auto SoundCue::deserializeFromString(const std::string_view iYaml) -> std::optional<SoundCue> {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("SoundCue: Failed to parse YAML: {}.", e.what())
		return std::nullopt;
	}
	const auto root = rootDocument->getEditableRoot();
	if (!root || !root.isMap() || !root["SoundCue"]) {
		OWL_CORE_WARN("SoundCue: Document is not a sound cue.")
		return std::nullopt;
	}
	if (!core::upgradeYamlDocument(g_soundCueFormat, root, "<buffer>")) {
		OWL_CORE_ERROR("SoundCue: Document cannot be read.")
		return std::nullopt;
	}
	try {
		SoundCue cue{.variants = {},
					 .volume = std::max(0.f, root["volume"].as<float>(1.f)),
					 .volumeJitter = std::clamp(root["volumeJitter"].as<float>(0.f), 0.f, 1.f),
					 .pitch = std::max(0.01f, root["pitch"].as<float>(1.f)),
					 .pitchJitter = std::clamp(root["pitchJitter"].as<float>(0.f), 0.f, 0.9f),
					 .loop = root["loop"].as<bool>(false),
					 .bus = parseBus(root["bus"].as<std::string>("SFX")).value_or(Bus::SFX)};
		for (const auto variant: root["variants"]) cue.variants.push_back(parseVariant(variant));
		return cue;
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("SoundCue: Invalid value: {}.", e.what())
		return std::nullopt;
	}
}

auto SoundCue::saveToFile(const std::filesystem::path& iPath) const -> bool {
	if (const auto written = platform::writeFileAtomic(iPath, serializeToString()); !written) {
		OWL_CORE_ERROR("SoundCue: Failed to write '{}': {}.", iPath.string(), describe(written.error()))
		return false;
	}
	return true;
}

auto SoundCue::load(const std::filesystem::path& iPath) -> std::optional<SoundCue> {
	const auto bytes = data::assets::readAssetBytes(iPath);
	if (!bytes) {
		OWL_CORE_WARN("SoundCue: '{}' not found in the pack nor the asset folders.", iPath.string())
		return std::nullopt;
	}
	return deserializeFromString({reinterpret_cast<const char*>(bytes->data()), bytes->size()});
}

auto SoundCue::pick(const uint64_t iRandom) const -> std::optional<SoundCuePick> {
	float total = 0.f;
	for (const auto& variant: variants) total += variant.weight;
	if (total <= 0.f) {
		OWL_CORE_WARN("SoundCue: No take to play.")
		return std::nullopt;
	}
	uint64_t state = iRandom;
	const float target = (toSigned(splitMix(state)) + 1.f) * 0.5f * total;
	SoundCuePick result{.variant = 0,
						.volume = volume * (1.f + volumeJitter * toSigned(splitMix(state))),
						.pitch = pitch * (1.f + pitchJitter * toSigned(splitMix(state)))};
	float sum = 0.f;
	for (size_t i = 0; i < variants.size(); ++i) {
		if (variants[i].weight <= 0.f)
			continue;
		result.variant = i;
		sum += variants[i].weight;
		if (target < sum)
			break;
	}
	return result;
}

auto getVariantSpecification(const SoundVariant& iVariant) -> SoundData::Specification {
	return {.file = iVariant.file,
			.trimStart = iVariant.trimStart,
			.trimEnd = iVariant.trimEnd,
			.loopStart = iVariant.loopStart,
			.loopEnd = iVariant.loopEnd};
}

auto getVariantKey(const SoundVariant& iVariant) -> std::string {
	if (iVariant.trimStart == 0.f && iVariant.trimEnd == 0.f && iVariant.loopStart == 0.f && iVariant.loopEnd == 0.f)
		return iVariant.file;
	return std::format("{}#{}:{}:{}:{}", iVariant.file, iVariant.trimStart, iVariant.trimEnd, iVariant.loopStart,
					   iVariant.loopEnd);
}

}// namespace owl::sound
