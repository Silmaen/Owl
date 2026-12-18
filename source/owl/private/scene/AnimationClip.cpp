/**
 * @file AnimationClip.cpp
 * @author Silmaen
 * @date 27/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/FormatVersionYaml.h"
#include "core/YamlEmitter.h"
#include "platform/AtomicFile.h"
#include "renderer/gpu/Texture.h"
#include "scene/AnimationClip.h"

#include <magic_enum/magic_enum.hpp>

#include <cstdint>
#include <fstream>
#include <sstream>

namespace owl::scene {

namespace {
constexpr std::array<core::MigrationStep, 0> g_animationClipMigrations{};
constexpr core::DocumentFormat g_animationClipFormat{.name = "AnimationClip", .migrations = g_animationClipMigrations};
}// namespace

auto AnimationClip::format() -> const core::DocumentFormat& { return g_animationClipFormat; }

namespace {
void emitSpeedCurve(core::YamlEmitter& ioEmitter, const math::Curve& iCurve) {
	if (iCurve.empty())
		return;
	ioEmitter << core::yaml::Key << "speedCurve";
	ioEmitter << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "interpolation" << core::yaml::Value
			  << std::string{magic_enum::enum_name(iCurve.getInterpolation())};
	ioEmitter << core::yaml::Key << "keys" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& k: iCurve.keys())
		ioEmitter << core::yaml::Flow << core::yaml::BeginSeq << k.time << k.value << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndMap;
}

void readSpeedCurve(const core::YamlNode& iNode, math::Curve& oCurve) {
	oCurve.clear();
	if (!iNode || !iNode.isMap())
		return;
	if (const auto interp = iNode["interpolation"]) {
		const auto cast = magic_enum::enum_cast<math::CurveInterpolation>(interp.as<std::string>());
		if (cast.has_value())
			oCurve.setInterpolation(cast.value());
	}
	if (const auto keys = iNode["keys"]; keys && keys.isSequence()) {
		for (const auto entry: keys) {
			if (entry.isSequence() && entry.size() >= 2)
				oCurve.addKey({entry[0].as<float>(), entry[1].as<float>()});
		}
	}
}

}// namespace

auto AnimationClip::serializeToString(const std::string_view iName) const -> std::string {
	core::YamlEmitter emitter;
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "AnimationClip" << core::yaml::Value << std::string{iName};
	core::emitFormatVersion(emitter, g_animationClipFormat);
	if (const auto reference = texture ? texture->getSerializeString() : textureReference; !reference.empty())
		emitter << core::yaml::Key << "texture" << core::yaml::Value << reference;
	emitter << core::yaml::Key << "columns" << core::yaml::Value << columns;
	emitter << core::yaml::Key << "rows" << core::yaml::Value << rows;
	emitter << core::yaml::Key << "firstFrame" << core::yaml::Value << firstFrame;
	emitter << core::yaml::Key << "lastFrame" << core::yaml::Value << lastFrame;
	emitter << core::yaml::Key << "frameDuration" << core::yaml::Value << frameDuration;
	emitter << core::yaml::Key << "loop" << core::yaml::Value << loop;
	emitSpeedCurve(emitter, speedCurve);
	emitter << core::yaml::EndMap;
	return std::string{emitter.str()};
}

auto AnimationClip::deserializeFromString(const std::string_view iYaml) -> bool {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("AnimationClip: Failed to parse YAML: {}.", e.what())
		return false;
	}
	const auto root = rootDocument->getEditableRoot();
	if (!root || !root.isMap() || !root["AnimationClip"]) {
		OWL_CORE_WARN("AnimationClip: Document is not an animation clip.")
		return false;
	}
	if (!core::upgradeYamlDocument(g_animationClipFormat, root, "<buffer>")) {
		OWL_CORE_ERROR("AnimationClip: Document cannot be read.")
		return false;
	}
	AnimationClip parsed;
	try {
		if (root["texture"])
			parsed.textureReference = root["texture"].as<std::string>();
		if (root["columns"])
			parsed.columns = std::max(1u, root["columns"].as<uint32_t>());
		if (root["rows"])
			parsed.rows = std::max(1u, root["rows"].as<uint32_t>());
		if (root["firstFrame"])
			parsed.firstFrame = root["firstFrame"].as<uint32_t>();
		if (root["lastFrame"])
			parsed.lastFrame = root["lastFrame"].as<uint32_t>();
		if (root["frameDuration"])
			parsed.frameDuration = root["frameDuration"].as<float>();
		if (root["loop"])
			parsed.loop = root["loop"].as<bool>();
		readSpeedCurve(root["speedCurve"], parsed.speedCurve);
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("AnimationClip: Invalid value: {}.", e.what())
		return false;
	}
	*this = std::move(parsed);
	return true;
}

auto AnimationClip::saveToFile(const std::filesystem::path& iPath, const std::string_view iName) const -> bool {
	const auto displayName = iName.empty() ? iPath.stem().string() : std::string{iName};
	if (const auto written = platform::writeFileAtomic(iPath, serializeToString(displayName)); !written) {
		OWL_CORE_ERROR("AnimationClip: Failed to write '{}': {}.", iPath.string(), describe(written.error()))
		return false;
	}
	return true;
}

auto AnimationClip::loadFromFile(const std::filesystem::path& iPath) -> bool {
	std::ifstream in(iPath, std::ios::binary);
	if (!in.is_open()) {
		OWL_CORE_ERROR("AnimationClip: Failed to open '{}' for reading.", iPath.string())
		return false;
	}
	std::stringstream buffer;
	buffer << in.rdbuf();
	return deserializeFromString(buffer.str());
}

}// namespace owl::scene
