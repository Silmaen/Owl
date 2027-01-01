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

#include "EntityChunks.h"
#include "TilemapCodec.h"
#include "core/FormatVersionYaml.h"
#include "core/SerializerImpl.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "data/assets/AssetSearchPaths.h"
#include "physics/PhysicCommand.h"
#include "platform/AtomicFile.h"
#include "platform/UserDirectory.h"
#include "scene/Entity.h"
#include "scene/KeptScenes.h"
#include "scene/PrefabSerializer.h"
#include "scene/SceneSerializer.h"
#include "scene/TilemapAsset.h"
#include "scene/component/PhysicBody.h"
#include "scene/component/Tilemap.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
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

namespace {

using WriteState = SaveManager::WriteState;

// The values of a save, detached from the scene: one document, or one cut at the entities of a large scene.
struct SaveSnapshot {
	// The save; when `rest` is set, left open inside the entity sequence of its scene.
	core::Serializer document;
	// The entities missing from the document.
	EntityChunks entities;
	// A map of the keys that follow the scene; null when the document is whole.
	uniq<core::Serializer> rest;

	// The text of the save, the document being made whole first.
	[[nodiscard]] auto toText() -> std::string {
		auto& out = document.getImpl()->emitter;
		if (rest != nullptr) {
			entities.joinInto(out);
			closeSceneDocument(out);
			for (const auto child: rest->getImpl()->emitter.getRoot())
				out << core::yaml::Key << child.getKey() << core::yaml::Value << child;
			out << core::yaml::EndMap;
			rest.reset();
		}
		return out.str();
	}
};

// Writes the scene of a save: the entities of a large one are shared between the threads of the scheduler.
void snapshotScene(SaveSnapshot& ioSnapshot, const shared<Scene>& iScene, core::task::Scheduler* ioScheduler) {
	if (ioScheduler == nullptr || !EntityChunks::isWorthwhile(iScene->getEntityCount())) {
		SceneSerializer(iScene).serialize(ioSnapshot.document);
		return;
	}
	openSceneDocument(*iScene, iScene->getDocumentKind(), ioSnapshot.document);
	ioSnapshot.entities.serialize(iScene->getAllEntities(), *ioScheduler);
	ioSnapshot.rest = mkUniq<core::Serializer>();
	ioSnapshot.rest->getImpl()->emitter << core::yaml::BeginMap;
}

// A save taken on the calling thread, waiting for its write: the snapshot owns its text, the paths are the slot's.
struct PendingWrite {
	uint32_t slot = 0;
	std::filesystem::path slotPath;
	std::filesystem::path backupPath;
	std::string timestamp;
	// Null when the snapshot could not be taken: the write then reports that, in its turn.
	uniq<SaveSnapshot> snapshot;
};

// Reads the scene into a detached snapshot: the ECS is not touched again once this returns.
auto takeSnapshot(const uint32_t iSlot, const shared<Scene>& iScene, const std::string& iScenePath,
				  std::filesystem::path iSlotPath, std::filesystem::path iBackupPath,
				  core::task::Scheduler* ioScheduler) -> PendingWrite {
	PendingWrite write{.slot = iSlot,
					   .slotPath = std::move(iSlotPath),
					   .backupPath = std::move(iBackupPath),
					   .timestamp = {},
					   .snapshot = nullptr};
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

		auto snapshot = mkUniq<SaveSnapshot>();
		const auto& sOut = snapshot->document;
		sOut.getImpl()->emitter << core::yaml::BeginMap;
		emitFormatVersion(sOut.getImpl()->emitter, g_saveFormat);
		sOut.getImpl()->emitter << core::yaml::Key << "OwlSave" << core::yaml::Value << core::yaml::BeginMap;
		sOut.getImpl()->emitter << core::yaml::Key << "timestamp" << core::yaml::Value << timestamp;
		sOut.getImpl()->emitter << core::yaml::Key << "scenePath" << core::yaml::Value << iScenePath;
		if (const auto level = KeptScenes::levelKey(iScene->getLevelName()); !level.empty())
			sOut.getImpl()->emitter << core::yaml::Key << "level" << core::yaml::Value << level;
		sOut.getImpl()->emitter << core::yaml::EndMap;

		// GameState (emitted directly).
		iScene->getGameState().serialize(sOut);

		sOut.getImpl()->emitter << core::yaml::Key << "SceneData" << core::yaml::Value;
		snapshotScene(*snapshot, iScene, ioScheduler);
		const auto& sEnd = snapshot->rest != nullptr ? *snapshot->rest : snapshot->document;

		// Widget values of the HUD asset.
		if (const auto hud = iScene->getHud(); hud) {
			sEnd.getImpl()->emitter << core::yaml::Key << "HudData" << core::yaml::Value << core::yaml::BeginMap;
			sEnd.getImpl()->emitter << core::yaml::Key << "path" << core::yaml::Value << iScene->getEffectiveHudPath();
			sEnd.getImpl()->emitter << core::yaml::Key << "state" << core::yaml::Value;
			SceneSerializer(hud, DocumentKind::Hud).serialize(sEnd);
			sEnd.getImpl()->emitter << core::yaml::EndMap;
		}

		emitTilemapCells(sEnd.getImpl()->emitter, *iScene);

		// Physics snapshots (velocities for dynamic bodies).
		if (physics::PhysicCommand::isInitialized(*iScene)) {
			sEnd.getImpl()->emitter << core::yaml::Key << "PhysicsSnapshots" << core::yaml::Value
									<< core::yaml::BeginSeq;
			for (const auto& entity: iScene->getAllEntities()) {
				if (!entity.hasComponent<component::PhysicBody>())
					continue;
				const auto& [body] = entity.getComponent<component::PhysicBody>();
				if (body.type == SceneBody::BodyType::Static)
					continue;
				const auto snap = physics::PhysicCommand::getSnapshot(entity);
				sEnd.getImpl()->emitter << core::yaml::BeginMap;
				sEnd.getImpl()->emitter << core::yaml::Key << "uuid" << core::yaml::Value
										<< static_cast<uint64_t>(entity.getUUID());
				sEnd.getImpl()->emitter << core::yaml::Key << "vx" << core::yaml::Value << snap.linearVelocity.x();
				sEnd.getImpl()->emitter << core::yaml::Key << "vy" << core::yaml::Value << snap.linearVelocity.y();
				if (body.dimension == SceneBody::Dimension::Space) {
					sEnd.getImpl()->emitter << core::yaml::Key << "vz" << core::yaml::Value << snap.linearVelocity.z();
					sEnd.getImpl()->emitter << core::yaml::Key << "avx" << core::yaml::Value
											<< snap.angularVelocity.x();
					sEnd.getImpl()->emitter << core::yaml::Key << "avy" << core::yaml::Value
											<< snap.angularVelocity.y();
				}
				sEnd.getImpl()->emitter << core::yaml::Key << "av" << core::yaml::Value << snap.angularVelocity.z();
				sEnd.getImpl()->emitter << core::yaml::Key << "awake" << core::yaml::Value << snap.awake;
				sEnd.getImpl()->emitter << core::yaml::EndMap;
			}
			sEnd.getImpl()->emitter << core::yaml::EndSeq;
		}

		sEnd.getImpl()->emitter << core::yaml::EndMap;
		write.timestamp = timestamp;
		write.snapshot = std::move(snapshot);
	} catch (const std::exception& e) { OWL_CORE_ERROR("SaveManager: Save failed: {}.", e.what()) }
	return write;
}

// Encodes a snapshot, then writes it over its slot file, keeping the previous file as the backup.
auto writeSnapshot(const PendingWrite& iWrite) -> std::optional<std::string> {
	if (iWrite.snapshot == nullptr)
		return std::string{"the snapshot was not taken"};
	OWL_PROFILE_SCOPE("Save write")
	try {
		// The text is produced here: the snapshot holds every value the file needs.
		const std::string text = iWrite.snapshot->toText();
		keepBackup(iWrite.slotPath, iWrite.backupPath);
		if (const auto written = platform::writeFileAtomic(iWrite.slotPath, text); !written) {
			OWL_CORE_ERROR("SaveManager: Cannot write to slot {}: {}.", iWrite.slot, describe(written.error()))
			return std::format("cannot write to slot {}: {}", iWrite.slot, describe(written.error()));
		}
		writtenSaves().note(iWrite.slotPath);
		OWL_CORE_INFO("SaveManager: Saved to slot {} at {}.", iWrite.slot, iWrite.timestamp)
		return std::nullopt;
	} catch (const std::exception& e) {
		OWL_CORE_ERROR("SaveManager: Save failed: {}.", e.what())
		return std::format("save failed: {}", e.what());
	}
}

// One queue per slot, written in request order by one writer at a time; never destroyed, a worker may still hold it.
class SlotWriter final {
public:
	SlotWriter(const SlotWriter&) = delete;

	SlotWriter(SlotWriter&&) = delete;

	auto operator=(const SlotWriter&) -> SlotWriter& = delete;

	auto operator=(SlotWriter&&) -> SlotWriter& = delete;

	~SlotWriter() = delete;

	static auto instance() -> SlotWriter& {
		static auto* writer = new SlotWriter();// NOLINT(cppcoreguidelines-owning-memory) intentional leak.
		return *writer;
	}

	// Queues a write; a worker of the scheduler writes it, or the calling thread when there is none.
	void enqueue(PendingWrite iWrite, core::task::Scheduler* ioScheduler) {
		const uint32_t slot = iWrite.slot;
		{
			const std::scoped_lock<std::mutex> lock{m_mutex};
			auto& queue = m_slots[slot];
			queue.state = WriteState::Pending;
			queue.waiting.push_back(std::move(iWrite));
		}
		if (ioScheduler != nullptr) {
			ioScheduler->pushTask(core::task::Task{[this, slot]() -> void { drain(slot); }});
			return;
		}
		wait(slot);
	}

	// Waits until the writes of a slot are in place; writes them on this thread while no worker holds the slot.
	void wait(const uint32_t iSlot) {
		std::unique_lock<std::mutex> lock{m_mutex};
		for (;;) {
			const auto& queue = m_slots[iSlot];
			if (queue.running) {
				m_idle.wait(lock);
				continue;
			}
			if (queue.waiting.empty())
				return;
			lock.unlock();
			drain(iSlot);
			lock.lock();
		}
	}

	void waitAll() {
		std::vector<uint32_t> busy;
		{
			const std::scoped_lock<std::mutex> lock{m_mutex};
			for (const auto& [slot, queue]: m_slots)
				if (queue.running || !queue.waiting.empty())
					busy.push_back(slot);
		}
		for (const auto slot: busy) wait(slot);
	}

	// Keeps the outcome of a write made on the calling thread, as the asynchronous ones are kept.
	void record(const uint32_t iSlot, const std::optional<std::string>& iError) {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		auto& queue = m_slots[iSlot];
		queue.state = iError ? WriteState::Failed : WriteState::Written;
		queue.error = iError.value_or(std::string{});
	}

	[[nodiscard]] auto state(const uint32_t iSlot) -> WriteState {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		return m_slots[iSlot].state;
	}

	[[nodiscard]] auto error(const uint32_t iSlot) -> std::string {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		return m_slots[iSlot].error;
	}

private:
	SlotWriter() = default;

	struct SlotQueue {
		std::deque<PendingWrite> waiting;
		// True while one thread writes the queue: the writes of a slot never overlap.
		bool running = false;
		WriteState state = WriteState::Idle;
		std::string error;
	};

	// Writes the queue of a slot until it is empty; a call finds the queue busy and leaves it to its writer.
	void drain(const uint32_t iSlot) {
		std::unique_lock<std::mutex> lock{m_mutex};
		auto& queue = m_slots[iSlot];
		if (queue.running)
			return;
		queue.running = true;
		while (!queue.waiting.empty()) {
			std::optional<std::string> error;
			{
				// Freed before the lock is taken back: the tree of a large scene is long to free.
				const PendingWrite write = std::move(queue.waiting.front());
				queue.waiting.pop_front();
				lock.unlock();
				error = writeSnapshot(write);
			}
			lock.lock();
			// The state is that of the last write asked, still to come when another one waits.
			if (queue.waiting.empty())
				queue.state = error ? WriteState::Failed : WriteState::Written;
			queue.error = error.value_or(std::string{});
		}
		queue.running = false;
		lock.unlock();
		m_idle.notify_all();
	}

	std::mutex m_mutex;
	std::condition_variable m_idle;
	std::map<uint32_t, SlotQueue> m_slots;
};

}// namespace

auto SaveManager::save(const uint32_t iSlot, const shared<Scene>& iScene, const std::string& iScenePath) -> bool {
	OWL_PROFILE_FUNCTION()

	SlotWriter::instance().wait(iSlot);
	auto write = takeSnapshot(iSlot, iScene, iScenePath, getSlotPath(iSlot), getBackupPath(iSlot),
							  iScene->getTaskScheduler());
	if (write.snapshot == nullptr) {
		SlotWriter::instance().record(iSlot, std::string{"the snapshot was not taken"});
		return false;
	}
	auto error = writeSnapshot(write);
	SlotWriter::instance().record(iSlot, error);
	return !error;
}

auto SaveManager::saveAsync(const uint32_t iSlot, const shared<Scene>& iScene, const std::string& iScenePath,
							core::task::Scheduler* ioScheduler) -> bool {
	OWL_PROFILE_FUNCTION()

	auto write = takeSnapshot(iSlot, iScene, iScenePath, getSlotPath(iSlot), getBackupPath(iSlot), ioScheduler);
	const bool taken = write.snapshot != nullptr;
	SlotWriter::instance().enqueue(std::move(write), ioScheduler);
	return taken;
}

auto SaveManager::getWriteState(const uint32_t iSlot) -> WriteState { return SlotWriter::instance().state(iSlot); }

auto SaveManager::getWriteError(const uint32_t iSlot) -> std::string { return SlotWriter::instance().error(iSlot); }

void SaveManager::waitWrites(const uint32_t iSlot) { SlotWriter::instance().wait(iSlot); }

void SaveManager::waitAllWrites() { SlotWriter::instance().waitAll(); }

auto SaveManager::load(const uint32_t iSlot, const shared<Scene>& iScene) -> LoadResult {
	OWL_PROFILE_FUNCTION()

	waitWrites(iSlot);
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
		// The level the saved scene was, not the slot it is read from.
		const auto level = root["OwlSave"].view()["level"];
		iScene->setLevelName(level.isScalar() ? level.as<std::string>() : std::string{});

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
	waitAllWrites();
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
	waitWrites(iSlot);
	std::error_code error;
	return exists(getSlotPath(iSlot), error) || exists(getBackupPath(iSlot), error);
}

void SaveManager::deleteSave(const uint32_t iSlot) {
	waitWrites(iSlot);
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
	waitWrites(iSlot);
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
