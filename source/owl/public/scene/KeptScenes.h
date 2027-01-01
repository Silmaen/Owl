/**
 * @file KeptScenes.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace owl::scene {
class Scene;

/**
 * @brief
 *  The scenes a game left and keeps in memory, suspended, to come back to them as they were.
 *
 * The running scene holds them (`Scene::getKeptScenes`) and hands them to the scene that takes its place; the end of
 * its runtime ends them too. `LevelLoader` keeps the scene a request asks to keep and resumes the one a level names.
 * A scene is known by its level, whatever the way the level is written (with or without `.owl`, `scenes/` or the
 * asset folder). Used from the main thread.
 */
class OWL_API KeptScenes final {
public:
	/// Number of scenes kept when the game sets none.
	static constexpr size_t defaultLimit = 1;

	KeptScenes(const KeptScenes&) = delete;

	KeptScenes(KeptScenes&&) = delete;

	auto operator=(const KeptScenes&) -> KeptScenes& = delete;

	auto operator=(KeptScenes&&) -> KeptScenes& = delete;

	/**
	 * @brief
	 *  Default constructor.
	 */
	KeptScenes();

	~KeptScenes();

	/**
	 * @brief
	 *  The name a level is known by: relative to its asset folder, with its extension, without `scenes/`.
	 * @param[in] iLevel The level: an asset path, a level name or a file path.
	 * @return The key, empty for an empty name.
	 */
	[[nodiscard]] static auto levelKey(const std::string& iLevel) -> std::string;

	/**
	 * @brief
	 *  Whether a scene plays in an open network session: such a scene is neither kept nor resumed.
	 * @param[in] iScene The scene.
	 * @return True when the session of its engine context has a role.
	 */
	[[nodiscard]] static auto isNetworked(const Scene& iScene) -> bool;

	/**
	 * @brief
	 *  Suspend a playing scene and keep it; the oldest ones over the limit end.
	 *
	 * Refused, with a warning, when the scene does not play, has no level name, or plays in a network session.
	 * @param[in] iScene The scene.
	 * @return True when kept; false leaves the scene running.
	 */
	auto keep(const shared<Scene>& iScene) -> bool;

	/**
	 * @brief
	 *  Whether the scene of a level is kept.
	 * @param[in] iLevel The level.
	 * @return True when kept.
	 */
	[[nodiscard]] auto isKept(const std::string& iLevel) const -> bool;

	/**
	 * @brief
	 *  Take the scene of a level out, still suspended.
	 * @param[in] iLevel The level.
	 * @return The scene, null when it is not kept.
	 */
	[[nodiscard]] auto take(const std::string& iLevel) -> shared<Scene>;

	/**
	 * @brief
	 *  End the scene of a level and forget it.
	 * @param[in] iLevel The level.
	 * @return True when it was kept.
	 */
	auto drop(const std::string& iLevel) -> bool;

	/**
	 * @brief
	 *  End every kept scene, the oldest first.
	 */
	void clear();

	/**
	 * @brief
	 *  Number of scenes kept.
	 * @return The count.
	 */
	[[nodiscard]] auto getCount() const -> size_t { return m_entries.size(); }

	/**
	 * @brief
	 *  Set how many scenes are kept at most; the oldest ones over it end.
	 * @param[in] iLimit The limit, 0 to keep none.
	 */
	void setLimit(size_t iLimit);

	/**
	 * @brief
	 *  How many scenes are kept at most.
	 * @return The limit.
	 */
	[[nodiscard]] auto getLimit() const -> size_t { return m_limit; }

	/**
	 * @brief
	 *  Tell every kept scene that a file changed on disk; each applies it when it resumes.
	 * @param[in] iFile The changed file.
	 */
	void onAssetFileChanged(const std::filesystem::path& iFile) const;

private:
	/// A kept scene.
	struct Entry {
		/// Key of its level.
		std::string key;
		/// The suspended scene.
		shared<Scene> scene;
	};

	/**
	 * @brief
	 *  End the oldest scenes until the limit holds.
	 */
	void endOverLimit();

	/// The kept scenes, the oldest first.
	std::vector<Entry> m_entries;
	/// How many are kept at most.
	size_t m_limit = defaultLimit;
};

}// namespace owl::scene
