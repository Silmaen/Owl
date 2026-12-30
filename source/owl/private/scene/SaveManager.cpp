/**
 * @file SaveManager.cpp
 * @author Silmaen
 * @date 13/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/RegistryAccess.h"
#include "scene/SaveManager.h"

#include "TilemapCodec.h"
#include "core/FormatVersionYaml.h"
#include "core/SerializerImpl.h"
#include "data/assets/AssetSearchPaths.h"
#include "physics/PhysicCommand.h"
#include "platform/AtomicFile.h"
#include "platform/UserDirectory.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/SceneSerializer.h"
#include "scene/TilemapAsset.h"
#include "scene/component/PhysicBody.h"
#include "scene/component/Tilemap.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {

// A save file that reads: the YAML parses and holds the save header; null otherwise.
auto readSaveFile(const std::filesystem::path& iPath) -> uniq<core::YamlDocument> {
	std::error_code error;
	if (!exists(iPath, error))
		return nullptr;
	try {
		auto document = core::YamlDocument::fromFile(iPath);
		if (document == nullptr || !document->getRoot()["OwlSave"].isMap())
			return nullptr;
		return document;
	} catch (const std::exception& e) {
		OWL_CORE_WARN("SaveManager: Cannot read '{}': {}.", iPath.string(), e.what())
		return nullptr;
	}
}

// The document of a slot: its file, else its backup; the path read and whether it is the backup.
struct SlotDocument {
	uniq<core::YamlDocument> document;
	std::filesystem::path path;
	bool fromBackup = false;
};
constexpr std::array<core::MigrationStep, 0> g_saveMigrations{};
constexpr core::DocumentFormat g_saveFormat{.name = "Save", .migrations = g_saveMigrations};

// Put the saved widget values back into the HUD the scene draws (shared with the other scenes asking for it).
void restoreHud(Scene& ioScene, const core::YamlNode& iHudData) {
	if (const auto path = iHudData["path"];
		path && path.isScalar() && path.as<std::string>() != ioScene.getEffectiveHudPath())
		ioScene.setHudPath(path.as<std::string>());
	const auto hud = ioScene.getHud();
	const auto entities = iHudData["state"]["Entities"];
	if (!hud || !entities.isSequence())
		return;
	for (const auto node: entities) {
		if (!node["Entity"])
			continue;
		const auto widget = hud->findEntityByUUID(core::UUID{node["Entity"].as<uint64_t>()});
		if (!widget)
			continue;
		std::ignore = SceneSerializer::applyEntityFromString(widget, node.emit());
	}
}
// Whether a runtime tilemap holds what its asset file holds (a file that cannot be read counts as changed).
auto matchesItsFile(const component::Tilemap& iTilemap) -> bool {
	const auto text = data::assets::readAssetText(iTilemap.tilemapPath);
	if (!text)
		return false;
	TilemapAsset source;
	return source.deserializeFromString(*text) && source.hasSameContent(*iTilemap.asset);
}

// The cells of the tilemaps changed since they were read from their file.
void emitTilemapCells(core::YamlEmitter& ioEmitter, const Scene& iScene) {
	bool started = false;
	for (const auto view = iScene.view<component::ID, component::Tilemap>(); const auto entity: view) {
		const auto& tilemap = view.get<component::Tilemap>(entity);
		if (!tilemap.asset || tilemap.tilemapPath.empty() || matchesItsFile(tilemap))
			continue;
		if (!started) {
			ioEmitter << core::yaml::Key << "TilemapCells" << core::yaml::Value << core::yaml::BeginSeq;
			started = true;
		}
		const auto& asset = *tilemap.asset;
		const std::string payload = codec::encodePayload(asset.layers, asset.getCornerHeights());
		ioEmitter << core::yaml::BeginMap;
		ioEmitter << core::yaml::Key << "uuid" << core::yaml::Value
				  << static_cast<uint64_t>(view.get<component::ID>(entity).id);
		ioEmitter << core::yaml::Key << "width" << core::yaml::Value << asset.width;
		ioEmitter << core::yaml::Key << "height" << core::yaml::Value << asset.height;
		ioEmitter << core::yaml::Key << "layers" << core::yaml::Value << asset.layers.size();
		ioEmitter << core::yaml::Key << "payload" << core::yaml::Value
				  << core::YamlBinary{.bytes = std::as_bytes(std::span{payload.data(), payload.size()})};
		ioEmitter << core::yaml::EndMap;
	}
	if (started)
		ioEmitter << core::yaml::EndSeq;
}

auto readTilemapCells(const core::YamlNode& iNode) -> std::unordered_map<uint64_t, SaveManager::TilemapCells> {
	std::unordered_map<uint64_t, SaveManager::TilemapCells> cells;
	if (!iNode || !iNode.isSequence())
		return cells;
	for (const auto entry: iNode) {
		if (!entry["uuid"] || !entry["payload"])
			continue;
		std::string payload;
		if (!core::decodeBase64(entry["payload"].as<std::string>(), payload)) {
			OWL_CORE_WARN("SaveManager: Saved cells of tilemap {} are not base64, they are skipped.",
						  entry["uuid"].as<uint64_t>())
			continue;
		}
		cells[entry["uuid"].as<uint64_t>()] =
				SaveManager::TilemapCells{.width = entry["width"] ? entry["width"].as<uint32_t>() : 0,
										  .height = entry["height"] ? entry["height"].as<uint32_t>() : 0,
										  .layerCount = entry["layers"] ? entry["layers"].as<uint32_t>() : 0,
										  .payload = std::move(payload)};
	}
	return cells;
}

}// namespace

auto SaveManager::restoreTilemapCells(Scene& ioScene, const std::unordered_map<uint64_t, TilemapCells>& iCells)
		-> size_t {
	size_t restored = 0;
	for (const auto& [uuid, cells]: iCells) {
		const auto entity = ioScene.findEntityByUUID(core::UUID{uuid});
		auto* tilemap = entity ? scene::RegistryAccess::get(ioScene).try_get<component::Tilemap>(
										 static_cast<entt::entity>(entity))
							   : nullptr;
		if (tilemap == nullptr || !tilemap->asset) {
			OWL_CORE_WARN("SaveManager: No tilemap {} to restore the saved cells into.", uuid)
			continue;
		}
		auto& asset = *tilemap->asset;
		if (asset.width != cells.width || asset.height != cells.height || asset.layers.size() != cells.layerCount) {
			OWL_CORE_WARN("SaveManager: Tilemap {} has another grid than the saved one, its cells are not restored.",
						  uuid)
			continue;
		}
		auto layers = asset.layers;
		for (auto& layer: layers) layer.fill(component::g_EmptyTileIndex);
		std::vector<uint8_t> heights;
		const size_t cornerCount = (static_cast<size_t>(asset.width) + 1) * (static_cast<size_t>(asset.height) + 1);
		if (!codec::decodePayload(cells.payload, layers, heights, cornerCount, true)) {
			OWL_CORE_WARN("SaveManager: Saved cells of tilemap {} are corrupted, the file ones are kept.", uuid)
			continue;
		}
		asset.layers = std::move(layers);
		std::ignore = asset.setCornerHeights(std::move(heights));
		++restored;
	}
	return restored;
}

auto SaveManager::format() -> const core::DocumentFormat& { return g_saveFormat; }

std::string SaveManager::s_gameName;

void SaveManager::setGameName(const std::string& iGameName) { s_gameName = iGameName; }

auto SaveManager::getSaveDirectory() -> std::filesystem::path {
	const auto saveDir = platform::getGameDirectory(s_gameName) / "saves";
	std::error_code error;
	if (!exists(saveDir, error) && !create_directories(saveDir, error) && error)
		OWL_CORE_WARN("SaveManager: Cannot create the save directory '{}': {}.", saveDir.string(), error.message())
	return saveDir;
}

auto SaveManager::getSlotPath(const uint32_t iSlot) -> std::filesystem::path {
	return getSaveDirectory() / std::format("save_{}.owl_save", iSlot);
}

auto SaveManager::getBackupPath(const uint32_t iSlot) -> std::filesystem::path {
	auto path = getSlotPath(iSlot);
	path += ".bak";
	return path;
}

namespace {
auto openSlot(const std::filesystem::path& iSlotPath, const std::filesystem::path& iBackupPath) -> SlotDocument {
	if (auto document = readSaveFile(iSlotPath); document != nullptr)
		return {.document = std::move(document), .path = iSlotPath, .fromBackup = false};
	if (auto backup = readSaveFile(iBackupPath); backup != nullptr) {
		OWL_CORE_WARN("SaveManager: '{}' does not read, its backup is used.", iSlotPath.string())
		return {.document = std::move(backup), .path = iBackupPath, .fromBackup = true};
	}
	return {};
}

// Size and date of a file as it was written.
struct FileStamp {
	uintmax_t size = 0;
	std::filesystem::file_time_type date;

	auto operator==(const FileStamp&) const -> bool = default;
};

auto stampOf(const std::filesystem::path& iPath) -> std::optional<FileStamp> {
	std::error_code error;
	FileStamp stamp{.size = file_size(iPath, error), .date = {}};
	if (!error)
		stamp.date = last_write_time(iPath, error);
	return error ? std::nullopt : std::optional{stamp};
}

// The slot files this process wrote: one left untouched since is known to read, without parsing it again.
class WrittenSaves {
public:
	void note(const std::filesystem::path& iPath) {
		const auto stamp = stampOf(iPath);
		const std::scoped_lock<std::mutex> lock{m_mutex};
		if (stamp)
			m_stamps.insert_or_assign(iPath.string(), *stamp);
		else
			m_stamps.erase(iPath.string());
	}

	[[nodiscard]] auto isUntouched(const std::filesystem::path& iPath) -> bool {
		const auto stamp = stampOf(iPath);
		const std::scoped_lock<std::mutex> lock{m_mutex};
		const auto found = m_stamps.find(iPath.string());
		return stamp && found != m_stamps.end() && found->second == *stamp;
	}

private:
	std::mutex m_mutex;
	std::unordered_map<std::string, FileStamp> m_stamps;
};

auto writtenSaves() -> WrittenSaves& {
	static WrittenSaves saves;
	return saves;
}

// Keep the slot file as the backup before it is written again, unless it does not read (the backup stays).
void keepBackup(const std::filesystem::path& iSlotPath, const std::filesystem::path& iBackupPath) {
	if (!writtenSaves().isUntouched(iSlotPath) && readSaveFile(iSlotPath) == nullptr)
		return;
	std::error_code error;
	if (std::filesystem::copy_file(iSlotPath, iBackupPath, std::filesystem::copy_options::overwrite_existing, error);
		error)
		OWL_CORE_WARN("SaveManager: Cannot keep the backup '{}': {}.", iBackupPath.string(), error.message())
}
}// namespace

auto SaveManager::save(const uint32_t iSlot, const shared<Scene>& iScene, const std::string& iScenePath) -> bool {
	OWL_PROFILE_FUNCTION()

	try {
		// Interpolated transforms lag the simulation: save the poses that match the saved velocities.
		physics::PhysicCommand::syncSimulatedTransforms(*iScene);

		// Timestamp.
		const auto now = std::chrono::system_clock::now();
		const auto timeT = std::chrono::system_clock::to_time_t(now);
		std::string timestamp(30, '\0');
		if (const auto len =
					std::strftime(timestamp.data(), timestamp.size(), "%Y-%m-%dT%H:%M:%S", std::localtime(&timeT)))
			timestamp.resize(len);

		// Build save file using a single Serializer.
		const core::Serializer sOut;
		sOut.getImpl()->emitter << core::yaml::BeginMap;
		emitFormatVersion(sOut.getImpl()->emitter, g_saveFormat);
		sOut.getImpl()->emitter << core::yaml::Key << "OwlSave" << core::yaml::Value << core::yaml::BeginMap;
		sOut.getImpl()->emitter << core::yaml::Key << "timestamp" << core::yaml::Value << timestamp;
		sOut.getImpl()->emitter << core::yaml::Key << "scenePath" << core::yaml::Value << iScenePath;
		sOut.getImpl()->emitter << core::yaml::EndMap;

		// GameState (emitted directly).
		iScene->getGameState().serialize(sOut);

		sOut.getImpl()->emitter << core::yaml::Key << "SceneData" << core::yaml::Value;
		SceneSerializer(iScene).serialize(sOut);

		// Widget values of the HUD asset.
		if (const auto hud = iScene->getHud(); hud) {
			sOut.getImpl()->emitter << core::yaml::Key << "HudData" << core::yaml::Value << core::yaml::BeginMap;
			sOut.getImpl()->emitter << core::yaml::Key << "path" << core::yaml::Value << iScene->getEffectiveHudPath();
			sOut.getImpl()->emitter << core::yaml::Key << "state" << core::yaml::Value;
			SceneSerializer(hud, DocumentKind::Hud).serialize(sOut);
			sOut.getImpl()->emitter << core::yaml::EndMap;
		}

		emitTilemapCells(sOut.getImpl()->emitter, *iScene);

		// Physics snapshots (velocities for dynamic bodies).
		if (physics::PhysicCommand::isInitialized(*iScene)) {
			sOut.getImpl()->emitter << core::yaml::Key << "PhysicsSnapshots" << core::yaml::Value
									<< core::yaml::BeginSeq;
			for (const auto& entity: iScene->getAllEntities()) {
				if (!entity.hasComponent<component::PhysicBody>())
					continue;
				const auto& [body] = entity.getComponent<component::PhysicBody>();
				if (body.type == SceneBody::BodyType::Static)
					continue;
				const auto snap = physics::PhysicCommand::getSnapshot(entity);
				sOut.getImpl()->emitter << core::yaml::BeginMap;
				sOut.getImpl()->emitter << core::yaml::Key << "uuid" << core::yaml::Value
										<< static_cast<uint64_t>(entity.getUUID());
				sOut.getImpl()->emitter << core::yaml::Key << "vx" << core::yaml::Value << snap.linearVelocity.x();
				sOut.getImpl()->emitter << core::yaml::Key << "vy" << core::yaml::Value << snap.linearVelocity.y();
				if (body.dimension == SceneBody::Dimension::Space) {
					sOut.getImpl()->emitter << core::yaml::Key << "vz" << core::yaml::Value << snap.linearVelocity.z();
					sOut.getImpl()->emitter << core::yaml::Key << "avx" << core::yaml::Value
											<< snap.angularVelocity.x();
					sOut.getImpl()->emitter << core::yaml::Key << "avy" << core::yaml::Value
											<< snap.angularVelocity.y();
				}
				sOut.getImpl()->emitter << core::yaml::Key << "av" << core::yaml::Value << snap.angularVelocity.z();
				sOut.getImpl()->emitter << core::yaml::Key << "awake" << core::yaml::Value << snap.awake;
				sOut.getImpl()->emitter << core::yaml::EndMap;
			}
			sOut.getImpl()->emitter << core::yaml::EndSeq;
		}

		sOut.getImpl()->emitter << core::yaml::EndMap;

		keepBackup(getSlotPath(iSlot), getBackupPath(iSlot));
		if (const auto written = platform::writeFileAtomic(getSlotPath(iSlot), sOut.getImpl()->emitter.str());
			!written) {
			OWL_CORE_ERROR("SaveManager: Cannot write to slot {}: {}.", iSlot, describe(written.error()))
			return false;
		}
		writtenSaves().note(getSlotPath(iSlot));
		OWL_CORE_INFO("SaveManager: Saved to slot {} at {}.", iSlot, timestamp)
		return true;
	} catch (const std::exception& e) {
		OWL_CORE_ERROR("SaveManager: Save failed: {}.", e.what())
		return false;
	}
}

auto SaveManager::load(const uint32_t iSlot, const shared<Scene>& iScene) -> LoadResult {
	OWL_PROFILE_FUNCTION()

	LoadResult result;
	try {
		auto [document, path, fromBackup] = openSlot(getSlotPath(iSlot), getBackupPath(iSlot));
		if (document == nullptr) {
			OWL_CORE_ERROR("SaveManager: No readable save file for slot {}.", iSlot)
			return result;
		}
		result.fromBackup = fromBackup;
		const auto root = document->getEditableRoot();
		if (const auto version = upgradeYamlDocument(g_saveFormat, root, path.string()); !version) {
			OWL_CORE_ERROR("SaveManager: Cannot load slot {}: {}.", iSlot, describe(version.error()))
			result.formatError = version.error();
			return result;
		}

		// Load GameState.
		if (root["GameState"]) {
			const core::Serializer gsNode;
			gsNode.getImpl()->node = root.view();
			iScene->getGameState().deserialize(gsNode);
			iScene->getGameState().markLoadedFromSave();
		}

		// Load Scene.
		if (root["SceneData"]) {
			const std::string sceneYaml = root["SceneData"].emit();
			const std::vector<uint8_t> sceneData(sceneYaml.begin(), sceneYaml.end());
			const SceneSerializer serializer(iScene);
			if (!serializer.deserializeFromBuffer(sceneData, "save_slot_" + std::to_string(iSlot)))
				return result;
		}

		if (const auto hudData = root["HudData"]; hudData.isMap())
			restoreHud(*iScene, hudData);

		result.tilemapCells = readTilemapCells(root["TilemapCells"]);
		iScene->resolveAllTilemapAssets();
		std::ignore = restoreTilemapCells(*iScene, result.tilemapCells);

		// Load physics snapshots.
		if (const auto snapNode = root["PhysicsSnapshots"].view(); snapNode.isSequence()) {
			for (const auto entry: snapNode) {
				if (!entry["uuid"])
					continue;
				const auto uuid = entry["uuid"].as<uint64_t>();
				physics::PhysicCommand::PhysicsSnapshot snap;
				if (entry["vx"])
					snap.linearVelocity.x() = entry["vx"].as<float>();
				if (entry["vy"])
					snap.linearVelocity.y() = entry["vy"].as<float>();
				if (entry["av"])
					snap.angularVelocity.z() = entry["av"].as<float>();
				if (entry["vz"])
					snap.linearVelocity.z() = entry["vz"].as<float>();
				if (entry["avx"])
					snap.angularVelocity.x() = entry["avx"].as<float>();
				if (entry["avy"])
					snap.angularVelocity.y() = entry["avy"].as<float>();
				if (entry["awake"])
					snap.awake = entry["awake"].as<bool>();
				result.physicsSnapshots[uuid] = snap;
			}
		}

		// Mark as loaded from save in GameState.
		iScene->getGameState().set("loaded_from_save", true);

		OWL_CORE_INFO("SaveManager: Loaded slot {} ({} physics snapshots).", iSlot, result.physicsSnapshots.size())
		result.success = true;
		return result;
	} catch (const std::exception& e) {
		OWL_CORE_ERROR("SaveManager: Load failed: {}.", e.what())
		return result;
	}
}

auto SaveManager::listSaves() -> std::vector<SaveInfo> {
	std::vector<SaveInfo> saves;
	const auto saveDir = getSaveDirectory();
	// Another process may add or remove saves while they are listed: a vanished entry is skipped, never thrown.
	std::error_code error;
	if (!exists(saveDir, error))
		return saves;
	for (auto it = std::filesystem::directory_iterator(saveDir, error);
		 !error && it != std::filesystem::directory_iterator{}; it.increment(error)) {
		const auto& entry = *it;
		std::error_code entryError;
		if (!entry.is_regular_file(entryError) || entry.path().extension() != ".owl_save")
			continue;
		try {
			auto backup = entry.path();
			backup += ".bak";
			const auto document = openSlot(entry.path(), backup).document;
			if (document == nullptr)
				continue;
			if (const auto header = document->getRoot()["OwlSave"]) {
				SaveInfo info;
				// Parse slot number from filename: save_N.owl_save
				const std::string stem = entry.path().stem().string();
				if (stem.starts_with("save_"))
					info.slot = static_cast<uint32_t>(std::stoul(stem.substr(5)));
				if (header["timestamp"])
					info.timestamp = header["timestamp"].as<std::string>();
				if (header["scenePath"])
					info.scenePath = header["scenePath"].as<std::string>();
				saves.push_back(info);
			}
		} catch (const std::exception& e) {
			OWL_CORE_WARN("SaveManager: Skipping corrupt save '{}': {}.", entry.path().string(), e.what())
		}
	}
	if (error)
		OWL_CORE_WARN("SaveManager: Listing of '{}' stopped: {}.", saveDir.string(), error.message())
	std::ranges::sort(saves, [](const auto& iA, const auto& iB) -> auto { return iA.slot < iB.slot; });
	return saves;
}

auto SaveManager::hasSave(const uint32_t iSlot) -> bool {
	std::error_code error;
	return exists(getSlotPath(iSlot), error) || exists(getBackupPath(iSlot), error);
}

void SaveManager::deleteSave(const uint32_t iSlot) {
	const auto path = getSlotPath(iSlot);
	std::error_code error;
	for (const auto& file: {path, getBackupPath(iSlot)}) {
		if (std::filesystem::remove(file, error); error)
			OWL_CORE_WARN("SaveManager: Cannot delete '{}': {}.", file.string(), error.message())
	}
}

auto SaveManager::getPrefabDirectory() -> std::filesystem::path {
	const auto directory = platform::getGameDirectory(s_gameName) / "prefabs";
	std::error_code error;
	if (!exists(directory, error) && !create_directories(directory, error) && error)
		OWL_CORE_WARN("SaveManager: Cannot create the prefab directory '{}': {}.", directory.string(), error.message())
	return directory;
}

auto SaveManager::isValidPrefabName(const std::string_view iName) -> bool {
	constexpr size_t maxLength = 64;
	if (iName.empty() || iName.size() > maxLength)
		return false;
	return std::ranges::all_of(iName, [](const char iChar) -> bool {
		return (iChar >= 'a' && iChar <= 'z') || (iChar >= 'A' && iChar <= 'Z') || (iChar >= '0' && iChar <= '9') ||
			   iChar == '_' || iChar == '-';
	});
}

auto SaveManager::writePrefab(const Entity& iRoot, const Scene& iScene, const std::string& iName)
		-> std::optional<std::string> {
	if (!isValidPrefabName(iName)) {
		OWL_CORE_WARN("SaveManager: '{}' is not a prefab name (1 to 64 letters, digits, '_' or '-').", iName)
		return std::nullopt;
	}
	if (!iRoot) {
		OWL_CORE_WARN("SaveManager: No entity to write as prefab '{}'.", iName)
		return std::nullopt;
	}
	if (!PrefabSerializer::serializeDetached(iRoot, iScene, getPrefabDirectory() / (iName + ".owlprefab"), iName))
		return std::nullopt;
	return std::format("{}{}.owlprefab", g_userPrefabScheme, iName);
}

auto SaveManager::listPrefabs() -> std::vector<std::string> {
	std::vector<std::string> names;
	const auto directory = getPrefabDirectory();
	std::error_code error;
	for (auto it = std::filesystem::directory_iterator(directory, error);
		 !error && it != std::filesystem::directory_iterator{}; it.increment(error)) {
		std::error_code entryError;
		if (const auto& entry = *it; entry.is_regular_file(entryError) && entry.path().extension() == ".owlprefab" &&
									 isValidPrefabName(entry.path().stem().string()))
			names.push_back(entry.path().stem().string());
	}
	std::ranges::sort(names);
	return names;
}

auto SaveManager::deletePrefab(const std::string& iName) -> bool {
	if (!isValidPrefabName(iName))
		return false;
	std::error_code error;
	const bool removed = std::filesystem::remove(getPrefabDirectory() / (iName + ".owlprefab"), error);
	if (error)
		OWL_CORE_WARN("SaveManager: Cannot delete the prefab '{}': {}.", iName, error.message())
	return removed;
}

auto SaveManager::isUserPrefabPath(const std::string_view iPath) -> bool {
	return iPath.starts_with(g_userPrefabScheme);
}

auto SaveManager::readUserPrefab(const std::string_view iPath) -> std::optional<std::string> {
	if (!isUserPrefabPath(iPath))
		return std::nullopt;
	std::string_view name = iPath.substr(std::string_view{g_userPrefabScheme}.size());
	if (name.ends_with(".owlprefab"))
		name.remove_suffix(std::string_view{".owlprefab"}.size());
	if (!isValidPrefabName(name))
		return std::nullopt;
	std::ifstream file(getPrefabDirectory() / (std::string{name} + ".owlprefab"), std::ios::binary);
	if (!file.is_open())
		return std::nullopt;
	return std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

auto SaveManager::getScenePath(const uint32_t iSlot) -> std::string {
	try {
		const auto document = openSlot(getSlotPath(iSlot), getBackupPath(iSlot)).document;
		if (document == nullptr)
			return {};
		if (const auto header = document->getRoot()["OwlSave"]; header && header["scenePath"])
			return header["scenePath"].as<std::string>();
	} catch (const std::exception& e) { OWL_CORE_WARN("SaveManager: Cannot read save slot {}: {}.", iSlot, e.what()) }
	return {};
}

}// namespace owl::scene
