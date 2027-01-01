/**
 * @file SaveManager.h
 * @author Silmaen
 * @date 13/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Scene.h"
#include "core/FormatVersion.h"
#include "scene/PhysicsSnapshot.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::scene {
/**
 * @brief
 *  Information about a save file.
 */
struct OWL_API SaveInfo {
	/// Save slot number.
	uint32_t slot = 0;
	/// Timestamp of the save.
	std::string timestamp;
	/// Scene path at the time of saving.
	std::string scenePath;
};

/**
 * @brief
 *  Manages game save/load to the user's save directory.
 *
 * Save files are stored as YAML in platform-specific user directories.
 * Each slot is a separate file `save_<N>.owl_save`.
 */
class OWL_API SaveManager final {
public:
	SaveManager() = delete;

	/**
	 * @brief
	 *  Format descriptor of the save files (`.owl_save`), with its migration chain.
	 *
	 * The embedded scene keeps its own scene format version.
	 * @return The save format.
	 */
	[[nodiscard]] static auto format() -> const core::DocumentFormat&;

	/**
	 * @brief
	 *  Set the game name (used for the save directory).
	 * @param[in] iGameName The game name.
	 */
	static void setGameName(const std::string& iGameName);

	/**
	 * @brief
	 *  Get the platform-specific save directory.
	 * @return The save directory path (created if it doesn't exist).
	 */
	[[nodiscard]] static auto getSaveDirectory() -> std::filesystem::path;

	/**
	 * @brief
	 *  Save the current scene and game state to a slot, atomically: a failed save keeps the previous one, and the
	 *  previous one, when it reads, becomes the backup of the slot (getBackupPath).
	 * @param[in] iSlot Save slot number.
	 * @param[in] iScene The scene to save.
	 * @param[in] iScenePath The current scene file path (for restore).
	 * @return True on success.
	 */
	[[nodiscard]] static auto save(uint32_t iSlot, const shared<Scene>& iScene, const std::string& iScenePath) -> bool;

	/**
	 * @brief
	 *  State of the last write of a slot: `Idle` when none was requested, `Pending` while it waits for a worker.
	 */
	enum struct WriteState : uint8_t {
		Idle,///< No asynchronous write of the slot was requested.
		Pending,///< The snapshot waits for its worker, or is being written.
		Written,///< The file is in place.
		Failed,///< The file is not written: `getWriteError` gives the cause.
	};

	/**
	 * @brief
	 *  Save the current scene to a slot on a worker of the scheduler: the main thread takes the snapshot, the worker
	 *  encodes the text, rotates the backup and writes the file.
	 *
	 * Writes of one slot run one after the other in the order they were requested. Without a scheduler the write is
	 * done on the calling thread, as `save` does.
	 * @param[in] iSlot Save slot number.
	 * @param[in] iScene The scene to save; only read on the calling thread.
	 * @param[in] iScenePath The current scene file path (for restore).
	 * @param[in] ioScheduler The scheduler whose workers write the file, null to write on the calling thread.
	 * @return True when the snapshot was taken (the write is queued or done); false when taking it failed.
	 */
	[[nodiscard]] static auto saveAsync(uint32_t iSlot, const shared<Scene>& iScene, const std::string& iScenePath,
										core::task::Scheduler* ioScheduler) -> bool;

	/**
	 * @brief
	 *  State of the last write of a slot, asynchronous or not.
	 * @param[in] iSlot Save slot number.
	 * @return The state.
	 */
	[[nodiscard]] static auto getWriteState(uint32_t iSlot) -> WriteState;

	/**
	 * @brief
	 *  Cause of the last failed write of a slot.
	 * @param[in] iSlot Save slot number.
	 * @return The message, empty when the last write did not fail.
	 */
	[[nodiscard]] static auto getWriteError(uint32_t iSlot) -> std::string;

	/**
	 * @brief
	 *  Wait until the writes requested for a slot are in place. The waiting thread writes them itself when no worker
	 *  has started them yet.
	 * @param[in] iSlot Save slot number.
	 */
	static void waitWrites(uint32_t iSlot);

	/**
	 * @brief
	 *  Wait until every requested write is in place, for the end of the game or of the editor.
	 */
	static void waitAllWrites();

	/**
	 * @brief
	 *  Cells of a tilemap as a save keeps them: the grid and the binary payload of its layers and heights.
	 */
	struct TilemapCells {
		/// Columns of the grid.
		uint32_t width = 0;
		/// Rows of the grid.
		uint32_t height = 0;
		/// Number of layers.
		uint32_t layerCount = 0;
		/// The payload of `.owltilemap` files: the non-empty chunks of every layer and the corner heights.
		std::string payload;
	};

	/**
	 * @brief
	 *  Result of a load operation.
	 */
	struct LoadResult {
		/// Whether the load succeeded.
		bool success = false;
		/// Why the save file could not be read, when its format version is the cause.
		std::optional<core::FormatError> formatError;
		/// Whether the slot file was corrupt and its backup was loaded instead.
		bool fromBackup = false;
		/// Physics snapshots to apply after onStartRuntime (keyed by entity UUID).
		std::unordered_map<uint64_t, PhysicsSnapshot> physicsSnapshots;
		/// Saved cells of the tilemaps changed at runtime (keyed by entity UUID), for `restoreTilemapCells`.
		std::unordered_map<uint64_t, TilemapCells> tilemapCells;
	};

	/**
	 * @brief
	 *  Put saved cells back into the tilemaps of a scene, before `onStartRuntime()` builds their colliders.
	 *
	 * An entry is skipped (and logged) when its entity has no resolved tilemap or the grid differs from the saved one.
	 * @param[in,out] ioScene The scene, its tilemap assets resolved.
	 * @param[in] iCells The saved cells, keyed by entity UUID.
	 * @return The number of tilemaps restored.
	 */
	static auto restoreTilemapCells(Scene& ioScene, const std::unordered_map<uint64_t, TilemapCells>& iCells) -> size_t;

	/**
	 * @brief
	 *  Load a save file into a scene; a slot file that does not read (corrupt, truncated, without its header) gives
	 *  way to the backup of the slot when there is one.
	 * @param[in] iSlot Save slot number.
	 * @param[in] iScene The scene to load into (will be cleared).
	 * @return Load result with success flag and physics snapshots.
	 */
	[[nodiscard]] static auto load(uint32_t iSlot, const shared<Scene>& iScene) -> LoadResult;

	/**
	 * @brief
	 *  List all available saves.
	 * @return List of save info (slot, timestamp, scene path).
	 */
	[[nodiscard]] static auto listSaves() -> std::vector<SaveInfo>;

	/**
	 * @brief
	 *  Check if a save exists for a given slot.
	 * @param[in] iSlot Save slot number.
	 * @return True if the save file or its backup exists.
	 */
	[[nodiscard]] static auto hasSave(uint32_t iSlot) -> bool;

	/**
	 * @brief
	 *  Delete a save file and its backup.
	 * @param[in] iSlot Save slot number.
	 */
	static void deleteSave(uint32_t iSlot);

	/**
	 * @brief
	 *  Path of the backup of a slot: the previous save, kept when the slot is written again.
	 * @param[in] iSlot Save slot number.
	 * @return `save_<slot>.owl_save.bak` in the save directory.
	 */
	[[nodiscard]] static auto getBackupPath(uint32_t iSlot) -> std::filesystem::path;

	/**
	 * @brief
	 *  Get the scene path stored in a save file.
	 * @param[in] iSlot Save slot number.
	 * @return The scene path, or empty string if not found.
	 */
	[[nodiscard]] static auto getScenePath(uint32_t iSlot) -> std::string;

	/// Scheme of the paths of the prefabs a game wrote (`user://prefabs/<name>.owlprefab`).
	static constexpr const char* g_userPrefabScheme = "user://prefabs/";

	/**
	 * @brief
	 *  Get the directory of the prefabs the game writes, next to its saves.
	 * @return `<game directory>/prefabs` (created if it does not exist).
	 */
	[[nodiscard]] static auto getPrefabDirectory() -> std::filesystem::path;

	/**
	 * @brief
	 *  Tell whether a name can name a user prefab: 1 to 64 letters, digits, `_` or `-`, so that it never leaves the
	 *  prefab directory.
	 * @param[in] iName The name.
	 * @return True when the name is accepted.
	 */
	[[nodiscard]] static auto isValidPrefabName(std::string_view iName) -> bool;

	/**
	 * @brief
	 *  Write an entity subtree of a running game as a user prefab, atomically (`PrefabSerializer::serializeDetached`).
	 *
	 * The prefab is a template of its own: its root has no parent and the world placement of the entity, the entity
	 * references between its members follow the copies when it is spawned, and the prefab links of the subtree are
	 * dropped.
	 * @param[in] iRoot The root of the subtree.
	 * @param[in] iScene The scene holding it.
	 * @param[in] iName The name of the prefab (see `isValidPrefabName`); an existing prefab of that name is replaced.
	 * @return The path to give `scene.spawn_prefab` (`user://prefabs/<name>.owlprefab`), or nothing on failure.
	 */
	[[nodiscard]] static auto writePrefab(const Entity& iRoot, const Scene& iScene, const std::string& iName)
			-> std::optional<std::string>;

	/**
	 * @brief
	 *  List the prefabs the game wrote.
	 * @return Their names, sorted.
	 */
	[[nodiscard]] static auto listPrefabs() -> std::vector<std::string>;

	/**
	 * @brief
	 *  Delete a prefab the game wrote.
	 * @param[in] iName The name of the prefab.
	 * @return True when a file was removed.
	 */
	static auto deletePrefab(const std::string& iName) -> bool;

	/**
	 * @brief
	 *  Tell whether a path names a user prefab (`user://prefabs/...`).
	 * @param[in] iPath The path.
	 * @return True for the scheme of the user prefabs.
	 */
	[[nodiscard]] static auto isUserPrefabPath(std::string_view iPath) -> bool;

	/**
	 * @brief
	 *  Read the text of a user prefab.
	 * @param[in] iPath Its path (`user://prefabs/<name>.owlprefab`, the extension optional).
	 * @return The text, or nothing when the path is not a valid user prefab or the file cannot be read.
	 */
	[[nodiscard]] static auto readUserPrefab(std::string_view iPath) -> std::optional<std::string>;

private:
	/// The game name.
	static std::string s_gameName;

	/**
	 * @brief
	 *  Get the file path for a slot.
	 * @return The slot path.
	 */
	[[nodiscard]] static auto getSlotPath(uint32_t iSlot) -> std::filesystem::path;
};

}// namespace owl::scene
