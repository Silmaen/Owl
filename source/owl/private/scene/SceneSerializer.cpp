/**
 * @file SceneSerializer.cpp
 * @author Silmaen
 * @date 27/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "data/assets/AssetReference.h"
#include "scene/RegistryAccess.h"
#include "scene/SceneSerializer.h"

#include "EntityChunks.h"
#include "EntityLinkMigration.h"
#include "HudLayoutMigration.h"
#include "PhysicalLightMigration.h"
#include "SceneScriptMigration.h"
#include "UiRendererTagMigration.h"
#include "UiTextMigration.h"
#include "app/Application.h"
#include "core/FormatVersionYaml.h"
#include "core/Serializer.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "platform/AtomicFile.h"
#include "renderer/RenderStackYaml.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/component/Hierarchy.h"
#include "scene/component/Transform.h"
#include "scene/component/WorldPosition.h"
#include "scene/component/componentsSerialization.h"
#include "sound/Bus.h"
#include "sound/Mixer.h"

#include <magic_enum/magic_enum.hpp>

#include <cmath>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace owl::scene {

auto describe(const SceneLoadError iError) -> std::string_view {
	switch (iError) {
		case SceneLoadError::FileUnreadable:
			return "the file cannot be read";
		case SceneLoadError::InvalidYaml:
			return "the file is not valid YAML";
		case SceneLoadError::NotAScene:
			return "the file is not a scene";
		case SceneLoadError::InvalidEntity:
			return "an entity is malformed";
		case SceneLoadError::InvalidFormatVersion:
			return describe(core::FormatError::InvalidVersion);
		case SceneLoadError::NewerFormatVersion:
			return describe(core::FormatError::NewerVersion);
		case SceneLoadError::MigrationFailed:
			return describe(core::FormatError::MigrationFailed);
	}
	return "unknown error";
}

auto fixHint(const SceneLoadError iError) -> std::string_view {
	switch (iError) {
		case SceneLoadError::FileUnreadable:
			return "check that the file exists, is readable and that its path is relative to the project folder";
		case SceneLoadError::InvalidYaml:
			return "fix the YAML syntax at the reported line, or restore the file from version control";
		case SceneLoadError::NotAScene:
			return "open the file with its own editor: a scene is an `.owl` file with a root `Scene:` key, a HUD an "
				   "`.owlhud` file with a root `Hud:` key";
		case SceneLoadError::InvalidEntity:
			return "fix or remove the reported entity in the file, then reload the scene";
		case SceneLoadError::InvalidFormatVersion:
			return "set `FormatVersion` to a positive integer, or remove the key";
		case SceneLoadError::NewerFormatVersion:
			return "open the scene with the Owl version that saved it, or update Owl";
		case SceneLoadError::MigrationFailed:
			return "restore the file from version control and report the issue with the file attached";
	}
	return "check the scene file";
}

auto documentKindOf(const std::filesystem::path& iPath) -> DocumentKind {
	if (iPath.extension() == ".owlhud")
		return DocumentKind::Hud;
	return iPath.extension() == ".owlprefab" ? DocumentKind::Prefab : DocumentKind::Scene;
}

SceneSerializer::SceneSerializer(const shared<Scene>& iScene)
	: mp_scene(iScene), m_kind(iScene ? iScene->getDocumentKind() : DocumentKind::Scene) {}

SceneSerializer::SceneSerializer(const shared<Scene>& iScene, const DocumentKind iKind)
	: mp_scene(iScene), m_kind(iKind) {}

namespace {

// Steps 1 to 7: links by UUID, UiText, Y-down HUD, no `ui` tag, physical lights, scene script.
constexpr std::array<core::MigrationStep, 6> g_sceneMigrations{&bindEntityLinksByName,   &centreLegacyUiText,
															   &convertLegacyHudLayout,  &dropUiRendererTag,
															   &convertToPhysicalLights, &moveCameraSceneScript};
constexpr core::DocumentFormat g_sceneFormat{.name = "Scene", .migrations = g_sceneMigrations};

constexpr std::array<core::MigrationStep, 0> g_hudMigrations{};
constexpr core::DocumentFormat g_hudFormat{.name = "Hud", .migrations = g_hudMigrations};

auto formatOf(const DocumentKind iKind) -> const core::DocumentFormat& {
	switch (iKind) {
		case DocumentKind::Hud:
			return g_hudFormat;
		case DocumentKind::Prefab:
			return PrefabSerializer::format();
		case DocumentKind::Scene:
			break;
	}
	return g_sceneFormat;
}

auto rootKeyOf(const DocumentKind iKind) -> std::string_view {
	switch (iKind) {
		case DocumentKind::Hud:
			return "Hud";
		case DocumentKind::Prefab:
			return "Prefab";
		case DocumentKind::Scene:
			break;
	}
	return "Scene";
}

auto toSceneLoadError(const core::FormatError iError) -> SceneLoadError {
	switch (iError) {
		case core::FormatError::InvalidVersion:
			return SceneLoadError::InvalidFormatVersion;
		case core::FormatError::NewerVersion:
			return SceneLoadError::NewerFormatVersion;
		case core::FormatError::MigrationFailed:
			return SceneLoadError::MigrationFailed;
	}
	return SceneLoadError::MigrationFailed;
}

auto createEntityFromNode(const shared<Scene>& ioScene, const core::YamlNode& iNode, const uint64_t iUuid) -> Entity {
	std::string name;
	if (const auto tagComponent = iNode["Tag"]; tagComponent && tagComponent["tag"])
		name = tagComponent["tag"].as<std::string>();
	OWL_CORE_TRACE("SceneSerializer: Entity {} '{}' deserialized.", iUuid, name)
	return ioScene->createEntityWithUUID(core::UUID{iUuid}, name);
}

using SeenUuids = std::unordered_set<uint64_t>;

auto isValidEntityNode(const core::YamlNode& iNode) -> bool { return iNode.isMap() && iNode["Entity"].isScalar(); }

auto describeEntityNode(const core::YamlNode& iNode, const size_t iIndex) -> std::string {
	std::string label = std::format("#{}", iIndex);
	try {
		if (iNode.isMap() && iNode["Entity"].isScalar())
			label += std::format(" (id {})", iNode["Entity"].getScalar());
		if (iNode.isMap() && iNode["Tag"].isMap() && iNode["Tag"]["tag"].isScalar())
			label += std::format(" '{}'", iNode["Tag"]["tag"].getScalar());
		if (const auto line = iNode.getLine(); line > 0)
			label += std::format(" at line {}", line);
	} catch (...) { label += " (unreadable)"; }
	return label;
}

auto uniqueUuid(const uint64_t iUuid, SeenUuids& ioSeen, const std::string& iSceneName) -> uint64_t {
	if (iUuid != 0 && ioSeen.insert(iUuid).second)
		return iUuid;
	const auto fresh = static_cast<uint64_t>(core::UUID{});
	OWL_CORE_WARN("SceneSerializer: Entity UUID {} duplicated or null in scene '{}', renamed to {}.", iUuid, iSceneName,
				  fresh)
	ioSeen.insert(fresh);
	return fresh;
}

void rollback(const shared<Scene>& ioScene, std::vector<Entity>& ioCreated) {
	// Detach first so destroyEntity neither walks nor rewires half-loaded parents.
	for (const auto& entity: ioCreated) {
		auto& hierarchy = entity.getComponent<component::Hierarchy>();
		hierarchy.parentId = core::UUID{0};
		hierarchy.childrenIds.clear();
	}
	for (auto& entity: ioCreated) ioScene->destroyEntity(entity);
	ioCreated.clear();
}

auto readFile(const std::filesystem::path& iFilepath) -> std::optional<std::vector<uint8_t>> {
	std::ifstream file(iFilepath, std::ios::binary | std::ios::ate);
	if (!file.is_open()) {
		OWL_CORE_ERROR("SceneSerializer: Unable to open scene file '{}'.", iFilepath.string())
		return std::nullopt;
	}
	const auto size = file.tellg();
	if (size < 0) {
		OWL_CORE_ERROR("SceneSerializer: Unable to read scene file '{}'.", iFilepath.string())
		return std::nullopt;
	}
	file.seekg(0);
	std::vector<uint8_t> bytes(static_cast<size_t>(size));
	if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
		OWL_CORE_ERROR("SceneSerializer: Unable to read scene file '{}'.", iFilepath.string())
		return std::nullopt;
	}
	return bytes;
}

void serializePhysicsSettings(core::YamlEmitter& ioEmitter, const PhysicsSettings& iSettings) {
	if (iSettings == PhysicsSettings{})
		return;
	ioEmitter << core::yaml::Key << "Physics" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "solverSubSteps" << core::yaml::Value << iSettings.solverSubSteps;
	ioEmitter << core::yaml::Key << "interpolate" << core::yaml::Value << iSettings.interpolate;
	ioEmitter << core::yaml::Key << "workerCount" << core::yaml::Value << iSettings.workerCount;
	ioEmitter << core::yaml::Key << "gravity" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			  << iSettings.gravity.x() << iSettings.gravity.y() << iSettings.gravity.z() << core::yaml::EndSeq;
	ioEmitter << core::yaml::Key << "railsTimeScale" << core::yaml::Value << iSettings.railsTimeScale;
	ioEmitter << core::yaml::Key << "velocitySteps" << core::yaml::Value << iSettings.velocitySteps;
	ioEmitter << core::yaml::Key << "positionSteps" << core::yaml::Value << iSettings.positionSteps;
	if (iSettings.gravityModel != PhysicsSettings::GravityModel::Sum)
		ioEmitter << core::yaml::Key << "gravityModel" << core::yaml::Value
				  << std::string(magic_enum::enum_name(iSettings.gravityModel));
	if (iSettings.regionRadius > 0.0)
		ioEmitter << core::yaml::Key << "regionRadius" << core::yaml::Value << iSettings.regionRadius;
	ioEmitter << core::yaml::EndMap;
}

auto deserializePhysicsSettings(const core::YamlNode& iNode) -> PhysicsSettings {
	PhysicsSettings settings;
	if (!iNode.isMap())
		return settings;
	if (iNode["tickRate"] || iNode["maxStepsPerFrame"])
		OWL_CORE_WARN("SceneSerializer: Physics 'tickRate' and 'maxStepsPerFrame' ignored, see the project tick rate.")
	settings.solverSubSteps = iNode["solverSubSteps"].as<uint32_t>(settings.solverSubSteps);
	settings.interpolate = iNode["interpolate"].as<bool>(settings.interpolate);
	settings.workerCount = iNode["workerCount"].as<uint32_t>(settings.workerCount);
	if (const auto gravityNode = iNode["gravity"]; gravityNode)
		settings.gravity = gravityNode.as<math::vec3f>();
	settings.railsTimeScale = iNode["railsTimeScale"].as<float>(settings.railsTimeScale);
	settings.velocitySteps = iNode["velocitySteps"].as<uint32_t>(settings.velocitySteps);
	settings.positionSteps = iNode["positionSteps"].as<uint32_t>(settings.positionSteps);
	settings.regionRadius = iNode["regionRadius"].as<double>(settings.regionRadius);
	if (const auto model = magic_enum::enum_cast<PhysicsSettings::GravityModel>(
				iNode["gravityModel"].as<std::string>(std::string{}));
		model)
		settings.gravityModel = *model;
	return settings.clamped();
}

void serializeFloatingOrigin(core::YamlEmitter& ioEmitter, const Scene& iScene) {
	const auto& settings = iScene.getFloatingOriginSettings();
	const auto& origin = iScene.getWorldOrigin();
	if (settings == FloatingOriginSettings{} && origin == math::vec3d{0.0, 0.0, 0.0})
		return;
	ioEmitter << core::yaml::Key << "FloatingOrigin" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "enabled" << core::yaml::Value << settings.enabled;
	ioEmitter << core::yaml::Key << "shiftRadius" << core::yaml::Value << settings.shiftRadius;
	ioEmitter << core::yaml::Key << "origin" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			  << origin.x() << origin.y() << origin.z() << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndMap;
}

void deserializeFloatingOrigin(Scene& ioScene, const core::YamlNode& iNode) {
	FloatingOriginSettings settings;
	math::vec3d origin{0.0, 0.0, 0.0};
	if (iNode.isMap()) {
		settings.enabled = iNode["enabled"].as<bool>(settings.enabled);
		settings.shiftRadius = iNode["shiftRadius"].as<double>(settings.shiftRadius);
		if (const auto originNode = iNode["origin"]; originNode)
			origin = originNode.as<math::vec3d>();
	}
	ioScene.getFloatingOriginSettings() = settings.clamped();
	ioScene.shiftWorldOrigin(origin);
}

void serializeSimulation(core::YamlEmitter& ioEmitter, const Scene& iScene) {
	if (iScene.getRandomSeed() == 0)
		return;
	ioEmitter << core::yaml::Key << "Simulation" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "seed" << core::yaml::Value << iScene.getRandomSeed();
	ioEmitter << core::yaml::EndMap;
}

auto deserializeSimulationSeed(const core::YamlNode& iNode) -> uint64_t {
	return iNode.isMap() ? iNode["seed"].as<uint64_t>(0) : 0;
}

void serializeMix(core::YamlEmitter& ioEmitter, const sound::MixSettings& iMix) {
	if (iMix == sound::MixSettings{})
		return;
	ioEmitter << core::yaml::Key << "Mixer" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "dopplerFactor" << core::yaml::Value << iMix.dopplerFactor;
	ioEmitter << core::yaml::Key << "buses" << core::yaml::Value << core::yaml::BeginMap;
	for (const sound::Bus bus: sound::g_allBuses) {
		const auto& settings = iMix.getBus(bus);
		ioEmitter << core::yaml::Key << std::string{sound::getBusName(bus)} << core::yaml::Value << core::yaml::Flow
				  << core::yaml::BeginMap;
		ioEmitter << core::yaml::Key << "volume" << core::yaml::Value << settings.volume;
		ioEmitter << core::yaml::Key << "muted" << core::yaml::Value << settings.muted;
		ioEmitter << core::yaml::Key << "solo" << core::yaml::Value << settings.solo;
		ioEmitter << core::yaml::EndMap;
	}
	ioEmitter << core::yaml::EndMap;
	ioEmitter << core::yaml::EndMap;
}

auto deserializeMix(const core::YamlNode& iNode) -> sound::MixSettings {
	sound::MixSettings mix;
	if (!iNode.isMap())
		return mix;
	mix.dopplerFactor = iNode["dopplerFactor"].as<float>(mix.dopplerFactor);
	if (const auto buses = iNode["buses"]; buses.isMap()) {
		for (const sound::Bus bus: sound::g_allBuses) {
			const auto node = buses[sound::getBusName(bus)];
			if (!node.isMap())
				continue;
			auto& settings = mix.getBus(bus);
			settings.volume = node["volume"].as<float>(settings.volume);
			settings.muted = node["muted"].as<bool>(settings.muted);
			settings.solo = node["solo"].as<bool>(settings.solo);
		}
	}
	return mix.clamped();
}

void serializeWorldPartition(core::YamlEmitter& ioEmitter, const Scene& iScene) {
	const auto& settings = iScene.getWorldPartitionSettings();
	if (settings == WorldPartitionSettings{})
		return;
	ioEmitter << core::yaml::Key << "WorldPartition" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "enabled" << core::yaml::Value << settings.enabled;
	ioEmitter << core::yaml::Key << "cellSize" << core::yaml::Value << settings.cellSize;
	ioEmitter << core::yaml::Key << "loadRadius" << core::yaml::Value << settings.loadRadius;
	ioEmitter << core::yaml::Key << "unloadRadius" << core::yaml::Value << settings.unloadRadius;
	ioEmitter << core::yaml::Key << "cells" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& cell: settings.cells) {
		ioEmitter << core::yaml::Flow << core::yaml::BeginMap;
		ioEmitter << core::yaml::Key << "coords" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
				  << cell.coords.x() << cell.coords.y() << cell.coords.z() << core::yaml::EndSeq;
		ioEmitter << core::yaml::Key << "scene" << core::yaml::Value << data::assets::toAssetReference(cell.scene);
		ioEmitter << core::yaml::EndMap;
	}
	ioEmitter << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndMap;
}

void deserializeWorldPartition(Scene& ioScene, const core::YamlNode& iNode) {
	WorldPartitionSettings settings;
	if (iNode.isMap()) {
		settings.enabled = iNode["enabled"].as<bool>(settings.enabled);
		settings.cellSize = iNode["cellSize"].as<double>(settings.cellSize);
		settings.loadRadius = iNode["loadRadius"].as<double>(settings.loadRadius);
		settings.unloadRadius = iNode["unloadRadius"].as<double>(settings.unloadRadius);
		if (const auto cells = iNode["cells"]; cells.isSequence()) {
			for (const auto cell: cells) {
				const auto coords = cell["coords"];
				const auto scene = cell["scene"];
				if (!coords.isSequence() || coords.size() < 3 || !scene.isScalar()) {
					OWL_CORE_WARN("SceneSerializer: A world partition cell without 'coords' or 'scene' is skipped.")
					continue;
				}
				settings.cells.push_back(
						{.coords = {coords[0].as<int32_t>(), coords[1].as<int32_t>(), coords[2].as<int32_t>()},
						 .scene = data::assets::toAssetPath(scene.as<std::string>())});
			}
		}
	}
	ioScene.getWorldPartitionSettings() = settings.clamped();
}

void serializeSubspaces(core::YamlEmitter& ioEmitter, const Scene& iScene) {
	if (iScene.getSubspaceRates().empty())
		return;
	ioEmitter << core::yaml::Key << "Subspaces" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& [id, rate]: iScene.getSubspaceRates()) {
		ioEmitter << core::yaml::BeginMap;
		ioEmitter << core::yaml::Key << "id" << core::yaml::Value << id;
		ioEmitter << core::yaml::Key << "rate" << core::yaml::Value << rate;
		ioEmitter << core::yaml::EndMap;
	}
	ioEmitter << core::yaml::EndSeq;
}

void deserializeSubspaces(Scene& ioScene, const core::YamlNode& iNode) {
	while (!ioScene.getSubspaceRates().empty())
		std::ignore = ioScene.removeSubspaceRate(ioScene.getSubspaceRates().begin()->first);
	if (!iNode.isSequence())
		return;
	for (const auto entry: iNode)
		if (entry.isMap())
			ioScene.setSubspaceRate(entry["id"].as<uint32_t>(0), entry["rate"].as<double>(1.0));
}

// The keys of an orbit on rails, in the open map.
void serializeRailsOrbit(core::YamlEmitter& ioEmitter, const RailsOrbit& iRecord) {
	const auto& elements = iRecord.elements;
	ioEmitter << core::yaml::Key << "reference" << core::yaml::Value << static_cast<uint64_t>(iRecord.reference);
	ioEmitter << core::yaml::Key << "epoch" << core::yaml::Value << iRecord.epoch;
	ioEmitter << core::yaml::Key << "semiMajorAxis" << core::yaml::Value << elements.semiMajorAxis;
	ioEmitter << core::yaml::Key << "eccentricity" << core::yaml::Value << elements.eccentricity;
	ioEmitter << core::yaml::Key << "inclination" << core::yaml::Value << elements.inclination;
	ioEmitter << core::yaml::Key << "ascendingNode" << core::yaml::Value << elements.ascendingNode;
	ioEmitter << core::yaml::Key << "periapsisArgument" << core::yaml::Value << elements.periapsisArgument;
	ioEmitter << core::yaml::Key << "meanAnomaly" << core::yaml::Value << elements.meanAnomaly;
	if (!iRecord.isThrusting())
		return;
	ioEmitter << core::yaml::Key << "thrust" << core::yaml::Value << iRecord.thrust;
	if (std::isfinite(iRecord.thrustEnd))
		ioEmitter << core::yaml::Key << "thrustEnd" << core::yaml::Value << iRecord.thrustEnd;
}

auto deserializeRailsOrbit(const core::YamlNode& iNode) -> RailsOrbit {
	RailsOrbit orbit;
	orbit.reference = core::UUID{iNode["reference"].as<uint64_t>(0)};
	orbit.epoch = iNode["epoch"].as<double>(0.0);
	orbit.elements = {.semiMajorAxis = iNode["semiMajorAxis"].as<double>(1.0),
					  .eccentricity = iNode["eccentricity"].as<double>(0.0),
					  .inclination = iNode["inclination"].as<double>(0.0),
					  .ascendingNode = iNode["ascendingNode"].as<double>(0.0),
					  .periapsisArgument = iNode["periapsisArgument"].as<double>(0.0),
					  .meanAnomaly = iNode["meanAnomaly"].as<double>(0.0)};
	orbit.thrust = iNode["thrust"].as<math::vec3d>(orbit.thrust);
	orbit.thrustEnd = iNode["thrustEnd"].as<double>(orbit.thrustEnd);
	return orbit;
}

// What a record carries, as keys of its open map.
void serializeRailsLedger(core::YamlEmitter& ioEmitter, const RailsLedger& iLedger) {
	if (!iLedger.resources.empty()) {
		ioEmitter << core::yaml::Key << "resources" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& [name, resource]: iLedger.resources) {
			ioEmitter << core::yaml::BeginMap;
			ioEmitter << core::yaml::Key << "name" << core::yaml::Value << name;
			ioEmitter << core::yaml::Key << "amount" << core::yaml::Value << resource.amount;
			if (std::isfinite(resource.capacity))
				ioEmitter << core::yaml::Key << "capacity" << core::yaml::Value << resource.capacity;
			ioEmitter << core::yaml::Key << "rate" << core::yaml::Value << resource.rate;
			ioEmitter << core::yaml::Key << "epoch" << core::yaml::Value << resource.epoch;
			ioEmitter << core::yaml::EndMap;
		}
		ioEmitter << core::yaml::EndSeq;
	}
	if (iLedger.alarm)
		ioEmitter << core::yaml::Key << "alarm" << core::yaml::Value << *iLedger.alarm;
	if (!iLedger.isWatching())
		return;
	ioEmitter << core::yaml::Key << "watch" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "time" << core::yaml::Value << iLedger.watchedTo;
	if (iLedger.shadowBody != core::UUID{0}) {
		ioEmitter << core::yaml::Key << "shadowBody" << core::yaml::Value << static_cast<uint64_t>(iLedger.shadowBody);
		if (iLedger.shadowSun != core::UUID{0})
			ioEmitter << core::yaml::Key << "sun" << core::yaml::Value << static_cast<uint64_t>(iLedger.shadowSun);
		if (iLedger.shadowed)
			ioEmitter << core::yaml::Key << "shadowed" << core::yaml::Value << *iLedger.shadowed;
	}
	if (iLedger.influence) {
		ioEmitter << core::yaml::Key << "influence" << core::yaml::Value << true;
		if (iLedger.sphere)
			ioEmitter << core::yaml::Key << "sphere" << core::yaml::Value << static_cast<uint64_t>(*iLedger.sphere);
	}
	// Without a burn the arc is the record itself.
	if (iLedger.arc.isThrusting()) {
		ioEmitter << core::yaml::Key << "arc" << core::yaml::Value << core::yaml::BeginMap;
		serializeRailsOrbit(ioEmitter, iLedger.arc);
		ioEmitter << core::yaml::EndMap;
	}
	ioEmitter << core::yaml::EndMap;
}

void serializeRailsOrbits(core::YamlEmitter& ioEmitter, const Scene& iScene) {
	const auto& records = iScene.getRailsOrbits();
	if (records.empty() && iScene.getRailsTime() == 0.0)
		return;
	ioEmitter << core::yaml::Key << "RailsOrbits" << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "time" << core::yaml::Value << iScene.getRailsTime();
	ioEmitter << core::yaml::Key << "records" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& [id, record]: records) {
		ioEmitter << core::yaml::BeginMap;
		ioEmitter << core::yaml::Key << "id" << core::yaml::Value << id;
		serializeRailsOrbit(ioEmitter, record);
		if (const auto ledger = iScene.getRailsLedgers().find(id); ledger != iScene.getRailsLedgers().end())
			serializeRailsLedger(ioEmitter, ledger->second);
		ioEmitter << core::yaml::EndMap;
	}
	ioEmitter << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndMap;
}

auto deserializeRailsLedger(const core::YamlNode& iNode, const RailsOrbit& iRecord) -> RailsLedger {
	RailsLedger ledger;
	if (const auto resources = iNode["resources"]; resources.isSequence())
		for (const auto entry: resources) {
			RailsResource resource;
			resource.amount = entry["amount"].as<double>(0.0);
			resource.capacity = entry["capacity"].as<double>(resource.capacity);
			resource.rate = entry["rate"].as<double>(0.0);
			resource.epoch = entry["epoch"].as<double>(0.0);
			ledger.resources[entry["name"].as<std::string>(std::string{})] = resource;
		}
	if (const auto alarm = iNode["alarm"]; alarm.isScalar())
		ledger.alarm = alarm.as<double>(0.0);
	const auto watch = iNode["watch"];
	if (!watch.isMap())
		return ledger;
	ledger.watchedTo = watch["time"].as<double>(0.0);
	ledger.shadowBody = core::UUID{watch["shadowBody"].as<uint64_t>(0)};
	ledger.shadowSun = core::UUID{watch["sun"].as<uint64_t>(0)};
	if (const auto shadowed = watch["shadowed"]; shadowed.isScalar())
		ledger.shadowed = shadowed.as<bool>(false);
	ledger.influence = watch["influence"].as<bool>(false);
	if (const auto sphere = watch["sphere"]; sphere.isScalar())
		ledger.sphere = core::UUID{sphere.as<uint64_t>(0)};
	const auto arc = watch["arc"];
	ledger.arc = arc.isMap() ? deserializeRailsOrbit(arc) : iRecord;
	return ledger;
}

void deserializeRailsOrbits(Scene& ioScene, const core::YamlNode& iNode) {
	ioScene.getRailsOrbits().clear();
	ioScene.getRailsLedgers().clear();
	ioScene.resetRailsSchedule();
	ioScene.setRailsTime(0.0);
	if (!iNode.isMap())
		return;
	ioScene.setRailsTime(iNode["time"].as<double>(0.0));
	const auto records = iNode["records"];
	if (!records.isSequence())
		return;
	for (const auto record: records) {
		if (!record["id"].isScalar()) {
			OWL_CORE_WARN("SceneSerializer: A rails orbit without 'id' is skipped.")
			continue;
		}
		const auto id = record["id"].as<uint64_t>();
		const RailsOrbit orbit = deserializeRailsOrbit(record);
		ioScene.getRailsOrbits()[id] = orbit;
		if (auto ledger = deserializeRailsLedger(record, orbit); !ledger.isEmpty())
			ioScene.getRailsLedgers()[id] = std::move(ledger);
	}
}

void linkIntoHierarchy(Scene& ioScene, const Entity& iEntity) {
	ioScene.markVisibilityChanged();
	const core::UUID uuid = iEntity.getUUID();
	auto& hierarchy = iEntity.getComponent<component::Hierarchy>();
	if (hierarchy.parentId != core::UUID{0}) {
		if (const Entity parent = ioScene.findEntityByUUID(hierarchy.parentId); parent) {
			if (auto& siblings = parent.getComponent<component::Hierarchy>().childrenIds;
				std::ranges::find(siblings, uuid) == siblings.end())
				siblings.push_back(uuid);
		} else {
			OWL_CORE_WARN("SceneSerializer: Parent {} of entity {} not found, entity moved to the root.",
						  static_cast<uint64_t>(hierarchy.parentId), static_cast<uint64_t>(uuid))
			hierarchy.parentId = core::UUID{0};
		}
	}
	for (const auto [handle, other]: ioScene.view<component::Hierarchy>().each()) {
		if (other.parentId != uuid)
			continue;
		if (const auto childId = scene::RegistryAccess::get(ioScene).get<component::ID>(handle).id;
			std::ranges::find(hierarchy.childrenIds, childId) == hierarchy.childrenIds.end())
			hierarchy.childrenIds.push_back(childId);
	}
}

// The current value is written into a tree, so that it compares with the incoming one structurally.
auto isUnchanged(const core::Serializer& iCurrent, const std::string_view iKey, const core::YamlNode& iIncoming)
		-> bool {
	return iCurrent.getImpl()->emitter.getRoot()[iKey].isSameAs(iIncoming);
}

template<typename Component>
auto isComponentUnchanged(const Component& iComponent, const core::YamlNode& iIncoming) -> bool {
	const core::Serializer sOut;
	sOut.getImpl()->emitter << core::yaml::BeginMap;
	iComponent.serialize(sOut);
	sOut.getImpl()->emitter << core::yaml::EndMap;
	return isUnchanged(sOut, Component::key(), iIncoming);
}

template<typename Component>
void applyComponent(Entity& ioEntity, const core::YamlNode& iEntityNode, const bool iMandatory,
					const core::Serializer& iScratch) {
	const auto node = iEntityNode[Component::key()];
	const bool present = ioEntity.hasComponent<Component>();
	if (!node) {
		if (iMandatory)
			ioEntity.getComponent<Component>() = Component{};
		else if (present)
			ioEntity.removeComponent<Component>();
		return;
	}
	if (present && isComponentUnchanged(ioEntity.getComponent<Component>(), node))
		return;
	auto& comp = ioEntity.addOrReplaceComponent<Component>();
	iScratch.getImpl()->node = node;
	bindEngineContext(iScratch, ioEntity);
	comp.deserialize(iScratch);
}

auto isDescriptorUnchanged(const ComponentDescriptor& iDesc, const Entity& iEntity, const core::YamlNode& iIncoming)
		-> bool {
	const core::Serializer sOut;
	sOut.getImpl()->emitter << core::yaml::BeginMap;
	iDesc.serialize(iEntity, sOut);
	sOut.getImpl()->emitter << core::yaml::EndMap;
	return isUnchanged(sOut, iDesc.key, iIncoming);
}

void applyOptionalComponents(Entity& ioEntity, const core::YamlNode& iEntityNode, const core::Serializer& iScratch) {
	for (const auto& desc: ComponentRegistry::getAll()) {
		if (!desc.optional)
			continue;
		const auto node = iEntityNode[desc.key];
		const bool present = desc.has(ioEntity);
		if (!node) {
			if (present)
				desc.remove(ioEntity);
			continue;
		}
		if (present && isDescriptorUnchanged(desc, ioEntity, node))
			continue;
		iScratch.getImpl()->node = node;
		desc.deserialize(ioEntity, iScratch);
	}
}


auto serializeComponentByKey(const Entity& iEntity, const std::string_view iKey) -> std::string {
	const auto& all = ComponentRegistry::getAll();
	const auto desc = std::ranges::find(all, iKey, &ComponentDescriptor::key);
	if (desc == all.end() || !desc->has(iEntity))
		return {};
	const core::Serializer sOut;
	sOut.getImpl()->emitter << core::yaml::BeginMap;
	desc->serialize(iEntity, sOut);
	sOut.getImpl()->emitter << core::yaml::EndMap;
	return sOut.getImpl()->emitter.str();
}

}// namespace

auto SceneSerializer::format(const DocumentKind iKind) -> const core::DocumentFormat& { return formatOf(iKind); }

auto SceneSerializer::serializeToString() const -> std::string {
	const core::Serializer sOut;
	serialize(sOut);
	return sOut.getImpl()->emitter.str();
}

void openSceneDocument(Scene& ioScene, const DocumentKind iKind, const core::Serializer& ioOut) {
	ioOut.getImpl()->emitter << core::yaml::BeginMap;
	ioOut.getImpl()->emitter << core::yaml::Key << std::string{rootKeyOf(iKind)} << core::yaml::Value
							 << (iKind == DocumentKind::Prefab ? ioScene.getPrefabName() : std::string{"untitled"});
	emitFormatVersion(ioOut.getImpl()->emitter, formatOf(iKind));
	if (iKind == DocumentKind::Prefab)
		ioOut.getImpl()->emitter << core::yaml::Key << "Version" << core::yaml::Value << ioScene.getPrefabVersion();
	ioScene.assignEntityLinkIds();
	if (iKind == DocumentKind::Scene) {
		if (const auto& hudPath = ioScene.getHudPath(); hudPath)
			ioOut.getImpl()->emitter << core::yaml::Key << "Hud" << core::yaml::Value
									 << data::assets::toAssetReference(*hudPath);
		if (const auto& enabled = ioScene.getEnabledRenderers(); !enabled.isEmpty()) {
			ioOut.getImpl()->emitter << core::yaml::Key << "EnabledRenderers" << core::yaml::Value;
			renderer::emitEnabled(ioOut.getImpl()->emitter, enabled);
		}
		serializePhysicsSettings(ioOut.getImpl()->emitter, ioScene.getPhysicsSettings());
		serializeFloatingOrigin(ioOut.getImpl()->emitter, ioScene);
		serializeSimulation(ioOut.getImpl()->emitter, ioScene);
		serializeMix(ioOut.getImpl()->emitter, ioScene.getMixSettings());
		serializeWorldPartition(ioOut.getImpl()->emitter, ioScene);
		serializeRailsOrbits(ioOut.getImpl()->emitter, ioScene);
		serializeSubspaces(ioOut.getImpl()->emitter, ioScene);
		if (ioScene.getActiveFrame() != core::UUID{0})
			ioOut.getImpl()->emitter << core::yaml::Key << "ActiveFrame" << core::yaml::Value
									 << static_cast<uint64_t>(ioScene.getActiveFrame());
		if (const auto& loading = ioScene.getLoadingScreen(); !loading.empty())
			ioOut.getImpl()->emitter << core::yaml::Key << "LoadingScreen" << core::yaml::Value
									 << data::assets::toAssetReference(loading);
	}
	if (const auto& themePath = ioScene.getHudThemePath(); iKind != DocumentKind::Prefab && themePath)
		ioOut.getImpl()->emitter << core::yaml::Key << "HudTheme" << core::yaml::Value
								 << data::assets::toAssetReference(*themePath);
	if (iKind != DocumentKind::Prefab)
		if (const auto& sceneScript = ioScene.getSceneScript(); !sceneScript.scriptPath.empty())
			sceneScript.serializeAs(ioOut, "SceneScript");
	ioOut.getImpl()->emitter << core::yaml::Key << "Entities" << core::yaml::Value << core::yaml::BeginSeq;
}

void closeSceneDocument(core::YamlEmitter& ioEmitter) { ioEmitter << core::yaml::EndSeq << core::yaml::EndMap; }

void SceneSerializer::serialize(const core::Serializer& ioOut) const {
	openSceneDocument(*mp_scene, m_kind, ioOut);
	const auto components = component::getPresentComponents(*mp_scene);
	for (const auto& entity: mp_scene->getAllEntities()) {
		if (!entity)
			continue;
		component::serializeEntity(entity, components, ioOut);
	}
	closeSceneDocument(ioOut.getImpl()->emitter);
}

auto SceneSerializer::serialize(const std::filesystem::path& iFilepath) const -> bool {
	const core::Serializer sOut;
	serialize(sOut);
	if (m_kind == DocumentKind::Prefab) {
		// A prefab whose entities changed takes the next version, so its instances know they are out of date.
		if (const auto version =
					PrefabSerializer::nextVersion(iFilepath, sOut.getImpl()->emitter.getRoot()["Entities"]);
			version != mp_scene->getPrefabVersion()) {
			mp_scene->setPrefabInfo(mp_scene->getPrefabName(), version);
			const core::Serializer versioned;
			serialize(versioned);
			return writeText(iFilepath, versioned.getImpl()->emitter.str());
		}
	}
	return writeText(iFilepath, sOut.getImpl()->emitter.str());
}

auto SceneSerializer::writeText(const std::filesystem::path& iFilepath, const std::string& iText) -> bool {
	if (const auto written = platform::writeFileAtomic(iFilepath, iText); !written) {
		OWL_CORE_ERROR("SceneSerializer: Unable to save scene '{}': {}.", iFilepath.string(), describe(written.error()))
		return false;
	}
	return true;
}

auto SceneSerializer::deserialize(const std::filesystem::path& iFilepath) const -> SceneLoadResult {
	const auto bytes = readFile(iFilepath);
	if (!bytes) {
		OWL_CORE_ERROR("SceneSerializer: Cannot load scene '{}': {}. Fix: {}.", iFilepath.string(),
					   describe(SceneLoadError::FileUnreadable), fixHint(SceneLoadError::FileUnreadable))
		return unexpected{SceneLoadError::FileUnreadable};
	}
	return deserializeFromBuffer(*bytes, iFilepath.string());
}

auto SceneSerializer::deserializeFromBuffer(const std::vector<uint8_t>& iData, const std::string& iSourceName) const
		-> SceneLoadResult {
	const auto parsed = parseBuffer(iData, iSourceName, m_kind);
	if (!parsed.valid) {
		OWL_CORE_ERROR("SceneSerializer: Cannot load scene '{}': {}. Fix: {}.", iSourceName, parsed.error,
					   fixHint(parsed.failure))
		return unexpected{parsed.failure};
	}
	return applyParsed(parsed);
}

auto SceneSerializer::parseBuffer(const std::vector<uint8_t>& iData, const std::string& iSourceName,
								  const DocumentKind iKind) -> ParsedScene {
	using clk = std::chrono::steady_clock;
	const auto t0 = clk::now();
	ParsedScene out;
	out.sourceName = iSourceName;
	out.kind = iKind;
	const auto& docFormat = formatOf(iKind);
	const std::string rootKey{rootKeyOf(iKind)};
	try {
		const std::string_view text{reinterpret_cast<const char*>(iData.data()), iData.size()};
		const auto document = mkShared<core::YamlDocument>(text, iSourceName);
		if (const auto head = document->getRoot(); !head.isMap() || !head[rootKey].isScalar()) {
			out.error = std::string{describe(SceneLoadError::NotAScene)};
			out.failure = SceneLoadError::NotAScene;
			return out;
		}
		if (!canReadWithoutMigration(document->getRoot(), docFormat)) {
			const SceneScriptMigrationSource migrationSource{iSourceName};
			if (const auto version = upgradeYamlDocument(docFormat, document->getEditableRoot(), iSourceName);
				!version) {
				out.error = std::string{describe(version.error())};
				out.failure = toSceneLoadError(version.error());
				return out;
			}
		}
		out.serializer = mkShared<core::Serializer>();
		out.serializer->getImpl()->source = document;
		out.serializer->getImpl()->node = document->getRoot();
		const auto root = document->getRoot();
		if (const auto entities = root["Entities"]; entities && !entities.isNull() && !entities.isSequence()) {
			out.error = std::string{describe(SceneLoadError::NotAScene)};
			out.failure = SceneLoadError::NotAScene;
			out.serializer.reset();
			return out;
		}
		out.sceneName = root[rootKey].as<std::string>();
		out.valid = true;
	} catch (const std::exception& iEx) {
		out.error = iEx.what();
		out.failure = SceneLoadError::InvalidYaml;
		out.serializer.reset();
	} catch (...) {
		out.error = "unknown YAML parser failure";
		out.failure = SceneLoadError::InvalidYaml;
		out.serializer.reset();
	}
	const auto dur = std::chrono::duration<double, std::milli>{clk::now() - t0}.count();
	OWL_CORE_DEBUG("SceneSerializer: '{}' parsed in {:.1f} ms ({} bytes, {}).", iSourceName, dur, iData.size(),
				   out.valid ? "ok" : out.error)
	return out;
}

auto SceneSerializer::applyParsed(const ParsedScene& iParsed) const -> SceneLoadResult {
	using clk = std::chrono::steady_clock;
	const auto t0 = clk::now();
	if (!iParsed.valid || !iParsed.serializer) {
		OWL_CORE_ERROR("SceneSerializer: Cannot apply an invalid parsed scene ({}).", iParsed.error)
		return unexpected{iParsed.valid ? SceneLoadError::InvalidYaml : iParsed.failure};
	}
	OWL_CORE_DEBUG("SceneSerializer: Applying '{}'.", iParsed.sceneName)
	const auto& sData = *iParsed.serializer;
	const auto previousRenderers = mp_scene->getEnabledRenderers();
	const auto previousPhysics = mp_scene->getPhysicsSettings();
	const auto previousFloatingOrigin = mp_scene->getFloatingOriginSettings();
	const auto previousMix = mp_scene->getMixSettings();
	const auto previousPartition = mp_scene->getWorldPartitionSettings();
	const auto previousWorldOrigin = mp_scene->getWorldOrigin();
	const auto previousSeed = mp_scene->getRandomSeed();
	const auto previousRails = mp_scene->getRailsOrbits();
	const auto previousRailsTime = mp_scene->getRailsTime();
	const auto previousLedgers = mp_scene->getRailsLedgers();
	const auto previousFrame = mp_scene->getActiveFrame();
	const auto previousHud = mp_scene->getHudPath();
	const auto previousHudTheme = mp_scene->getHudThemePath();
	const auto previousLoadingScreen = mp_scene->getLoadingScreen();
	const auto previousSceneScript = mp_scene->getSceneScript();
	const bool isScene = iParsed.kind == DocumentKind::Scene;
	const auto& source = iParsed.sourceName.empty() ? iParsed.sceneName : iParsed.sourceName;
	std::vector<Entity> created;
	core::YamlNode current;
	std::optional<size_t> currentIndex;
	const auto fail = [&](const std::string_view iReason) -> SceneLoadResult {
		const auto where = currentIndex ? std::format("entity {}", describeEntityNode(current, *currentIndex))
										: std::string{"the scene header"};
		OWL_CORE_ERROR("SceneSerializer: Cannot load scene '{}': {} {}. Fix: {}.", source, where, iReason,
					   fixHint(SceneLoadError::InvalidEntity))
		rollback(mp_scene, created);
		mp_scene->getEnabledRenderers() = previousRenderers;
		mp_scene->getPhysicsSettings() = previousPhysics;
		mp_scene->getFloatingOriginSettings() = previousFloatingOrigin;
		mp_scene->getMixSettings() = previousMix;
		mp_scene->getWorldPartitionSettings() = previousPartition;
		mp_scene->shiftWorldOrigin(previousWorldOrigin);
		mp_scene->setRandomSeed(previousSeed);
		mp_scene->getRailsOrbits() = previousRails;
		mp_scene->setRailsTime(previousRailsTime);
		mp_scene->getRailsLedgers() = previousLedgers;
		mp_scene->resetRailsSchedule();
		mp_scene->setActiveFrameId(previousFrame);
		mp_scene->setHudPath(previousHud);
		mp_scene->setHudThemePath(previousHudTheme);
		mp_scene->setLoadingScreen(previousLoadingScreen);
		mp_scene->getSceneScript() = previousSceneScript;
		return unexpected{SceneLoadError::InvalidEntity};
	};
	try {
		const auto& root = sData.getImpl()->node;
		if (iParsed.kind == DocumentKind::Prefab) {
			const auto version = root["Version"];
			mp_scene->setPrefabInfo(iParsed.sceneName, version.isScalar() ? version.as<uint32_t>(1) : 1);
		}
		if (!isScene) {
			mp_scene->setHudPath(std::string{});
		} else {
			if (const auto hud = root["Hud"]; hud.isScalar())
				mp_scene->setHudPath(data::assets::toAssetPath(hud.as<std::string>()));
			if (const auto loading = root["LoadingScreen"]; loading.isScalar())
				mp_scene->setLoadingScreen(data::assets::toAssetPath(loading.as<std::string>()));
			if (const auto enabled = root["EnabledRenderers"]; enabled)
				mp_scene->getEnabledRenderers() = renderer::enabledFromYaml(enabled);
			mp_scene->getPhysicsSettings() = deserializePhysicsSettings(root["Physics"]);
			deserializeFloatingOrigin(*mp_scene, root["FloatingOrigin"]);
			mp_scene->setRandomSeed(deserializeSimulationSeed(root["Simulation"]));
			mp_scene->getMixSettings() = deserializeMix(root["Mixer"]);
			deserializeWorldPartition(*mp_scene, root["WorldPartition"]);
			deserializeRailsOrbits(*mp_scene, root["RailsOrbits"]);
			deserializeSubspaces(*mp_scene, root["Subspaces"]);
			mp_scene->setActiveFrameId(core::UUID{root["ActiveFrame"].as<uint64_t>(0)});
		}
		if (const auto theme = root["HudTheme"]; iParsed.kind != DocumentKind::Prefab && theme.isScalar())
			mp_scene->setHudThemePath(data::assets::toAssetPath(theme.as<std::string>()));
		mp_scene->getSceneScript() = component::LuaScript{};
		if (const auto script = root["SceneScript"]; iParsed.kind != DocumentKind::Prefab && script.isMap()) {
			const core::Serializer scriptNode;
			scriptNode.getImpl()->node = script;
			mp_scene->getSceneScript().deserialize(scriptNode);
		}
		SeenUuids seen;
		if (const auto entities = root["Entities"]; entities.isSequence()) {
			created.reserve(entities.size());
			seen.reserve(entities.size());
			const core::Serializer scratch;
			for (const auto entity: entities) {
				currentIndex = created.size();
				current = entity;
				if (!isValidEntityNode(entity))
					return fail("has no `Entity:` id");
				const auto uuid = uniqueUuid(entity["Entity"].as<uint64_t>(), seen, source);
				created.push_back(createEntityFromNode(mp_scene, entity, uuid));
				component::deserializeComponents(created.back(), entity, scratch, true);
			}
		}
	} catch (const std::exception& iEx) { return fail(std::format("is malformed ({})", iEx.what())); } catch (...) {
		return fail("is malformed");
	}
	const auto hierStart = clk::now();
	mp_scene->rebuildHierarchyChildren();
	OWL_CORE_DEBUG("SceneSerializer: Hierarchy children rebuilt in {:.1f} ms.",
				   std::chrono::duration<double, std::milli>{clk::now() - hierStart}.count())
	mp_scene->setDocumentKind(iParsed.kind);
	if (isScene)
		mp_scene->setLevelName(iParsed.sourceName);
	OWL_CORE_DEBUG("SceneSerializer: '{}' applied in {:.1f} ms ({} entities).", iParsed.sceneName,
				   std::chrono::duration<double, std::milli>{clk::now() - t0}.count(), created.size())
	return {};
}

auto SceneSerializer::mergeParsed(const ParsedScene& iParsed, const math::vec3& iOffset) const
		-> expected<std::vector<Entity>, SceneLoadError> {
	OWL_PROFILE_FUNCTION()

	if (!iParsed.valid || !iParsed.serializer) {
		OWL_CORE_ERROR("SceneSerializer: Cannot merge an invalid parsed scene ({}).", iParsed.error)
		return unexpected{iParsed.valid ? SceneLoadError::InvalidYaml : iParsed.failure};
	}
	const auto& source = iParsed.sourceName.empty() ? iParsed.sceneName : iParsed.sourceName;
	std::vector<Entity> created;
	std::unordered_map<uint64_t, uint64_t> renamed;
	try {
		const auto& root = iParsed.serializer->getImpl()->node;
		SeenUuids seen;
		if (const auto entities = root["Entities"]; entities.isSequence()) {
			created.reserve(entities.size());
			const core::Serializer scratch;
			for (const auto entity: entities) {
				if (!isValidEntityNode(entity)) {
					OWL_CORE_ERROR("SceneSerializer: Cannot merge scene '{}': {} has no 'Entity' id.", source,
								   describeEntityNode(entity, created.size()))
					rollback(mp_scene, created);
					return unexpected{SceneLoadError::InvalidEntity};
				}
				auto uuid = uniqueUuid(entity["Entity"].as<uint64_t>(), seen, source);
				if (mp_scene->findEntityByUUID(core::UUID{uuid})) {
					OWL_CORE_WARN("SceneSerializer: Entity {} of '{}' is already in the scene, it gets a new id.", uuid,
								  source)
					const auto fresh = static_cast<uint64_t>(mp_scene->generateEntityUUID());
					renamed.emplace(uuid, fresh);
					uuid = fresh;
				}
				created.push_back(createEntityFromNode(mp_scene, entity, uuid));
				component::deserializeComponents(created.back(), entity, scratch, true);
			}
		}
	} catch (const std::exception& iEx) {
		OWL_CORE_ERROR("SceneSerializer: Cannot merge scene '{}': it is malformed ({}).", source, iEx.what())
		rollback(mp_scene, created);
		return unexpected{SceneLoadError::InvalidEntity};
	}
	for (auto& entity: created) {
		auto& parent = entity.getComponent<component::Hierarchy>().parentId;
		if (const auto found = renamed.find(static_cast<uint64_t>(parent)); found != renamed.end())
			parent = core::UUID{found->second};
	}
	for (auto& entity: created) {
		if (!entity.hasComponent<component::Transform>() || entity.hasComponent<component::WorldPosition>())
			continue;
		if (entity.hasComponent<component::Hierarchy>() &&
			entity.getComponent<component::Hierarchy>().parentId != core::UUID{0})
			continue;
		auto& translation = entity.getComponent<component::Transform>().transform.translation();
		translation = translation + iOffset;
	}
	mp_scene->rebuildHierarchyChildren();
	return created;
}

auto SceneSerializer::serializeEntityToString(const Entity& iEntity) -> std::string {
	const core::Serializer sOut;
	serializeEntity(iEntity, sOut);
	return sOut.getImpl()->emitter.str();
}

void SceneSerializer::serializeEntity(const Entity& iEntity, const core::Serializer& ioOut) {
	ioOut.getImpl()->emitter << core::yaml::BeginMap;
	ioOut.getImpl()->emitter << core::yaml::Key << "Entity" << core::yaml::Value << iEntity.getUUID();
	component::serializeComponents(iEntity, ioOut);
	ioOut.getImpl()->emitter << core::yaml::EndMap;
}

auto SceneSerializer::deserializeEntityFromString(const shared<Scene>& ioScene, const std::string& iYamlData) -> bool {
	try {
		const core::YamlDocument document{iYamlData};
		const auto root = document.getRoot();
		const auto uuid = root["Entity"].as<uint64_t>();
		auto entity = createEntityFromNode(ioScene, root, uuid);
		const core::Serializer scratch;
		component::deserializeComponents(entity, root, scratch, true);
		linkIntoHierarchy(*ioScene, entity);
	} catch (...) {
		OWL_CORE_ERROR("SceneSerializer: Unable to deserialize an entity from a string.")
		return false;
	}
	return true;
}

auto SceneSerializer::applyEntityFromString(const Entity& iEntity, const std::string& iYamlData) -> bool {
	if (!iEntity) {
		OWL_CORE_ERROR("SceneSerializer: Cannot apply entity data to an invalid entity.")
		return false;
	}
	try {
		const core::YamlDocument document{iYamlData};
		return applyEntity(iEntity, document.getRoot());
	} catch (...) {
		OWL_CORE_ERROR("SceneSerializer: Unable to apply entity data from string.")
		return false;
	}
}

auto SceneSerializer::applyEntity(const Entity& iEntity, const core::YamlNode& iNode) -> bool {
	if (!iEntity) {
		OWL_CORE_ERROR("SceneSerializer: Cannot apply entity data to an invalid entity.")
		return false;
	}
	try {
		if (!iNode["Entity"] || core::UUID{iNode["Entity"].as<uint64_t>()} != iEntity.getUUID()) {
			OWL_CORE_ERROR("SceneSerializer: Entity data does not describe entity {}.",
						   static_cast<uint64_t>(iEntity.getUUID()))
			return false;
		}
		Entity entity = iEntity;
		if (const auto tag = iNode["Tag"]; tag && tag["tag"])
			entity.getComponent<component::Tag>().tag = tag["tag"].as<std::string>();
		const core::Serializer scratch;
		applyComponent<component::Transform>(entity, iNode, true, scratch);
		applyComponent<component::Visibility>(entity, iNode, true, scratch);
		applyOptionalComponents(entity, iNode, scratch);
		component::keepUnknownComponents(entity, iNode);
	} catch (...) {
		OWL_CORE_ERROR("SceneSerializer: Unable to apply entity data.")
		return false;
	}
	return true;
}

auto SceneSerializer::serializeComponentToString(const Entity& iEntity, const std::string_view iComponentKey)
		-> std::string {
	if (!iEntity)
		return {};
	return serializeComponentByKey(iEntity, iComponentKey);
}

auto SceneSerializer::replaceComponentInString(const std::string& iEntityYaml, const std::string_view iComponentKey,
											   const std::string& iComponentYaml) -> std::string {
	try {
		core::YamlDocument document{iEntityYaml};
		const auto entity = document.getEditableRoot();
		if (!entity.isMap()) {
			OWL_CORE_WARN("SceneSerializer: Entity data is not a map, cannot replace component '{}'.", iComponentKey)
			return {};
		}
		const std::string key{iComponentKey};
		if (iComponentYaml.empty()) {
			entity.remove(key);
		} else {
			const core::YamlDocument component{iComponentYaml};
			if (!component.getRoot()[key]) {
				OWL_CORE_WARN("SceneSerializer: Component data does not describe component '{}'.", iComponentKey)
				return {};
			}
			entity.getOrAdd(key).assign(component.getRoot()[key]);
		}
		return document.emit();
	} catch (const std::exception& e) {
		OWL_CORE_WARN("SceneSerializer: Cannot replace component '{}': {}.", iComponentKey, e.what())
		return {};
	}
}

}// namespace owl::scene
