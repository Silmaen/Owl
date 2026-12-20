/**
 * @file Autosave.h
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Macros.h"

#include <cstdint>

namespace owl::scene {

/**
 * @brief
 *  When a game saves itself: every so many seconds, when a scene starts, or both. A project setting (`autosave:` in
 *  `owl_project.yml`), changed by a script with `save.set_autosave`.
 */
struct OWL_API AutosaveSettings {
	/// Slot the autosave writes, apart from the slots the player picks.
	static constexpr uint32_t defaultSlot = 99;
	/// Seconds between two saves, 0 for no timed save.
	float intervalSeconds{0.f};
	/// Whether a save is written when a scene starts (a level change or a load).
	bool onSceneChange{false};
	/// Slot written.
	uint32_t slot{defaultSlot};

	/**
	 * @brief
	 *  Whether the game saves itself at all.
	 * @return True when a timed or a scene-change save is set.
	 */
	[[nodiscard]] auto isEnabled() const -> bool { return intervalSeconds > 0.f || onSceneChange; }

	/**
	 * @brief
	 *  Compare two policies.
	 * @param[in] iOther The other policy.
	 * @return True when all fields match.
	 */
	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	auto operator==(const AutosaveSettings& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  Counts the time and the scene changes of a running game and tells when its autosave policy asks for a save.
 *
 * The runner and the editor tick one, and answer by raising `Scene::saveLoadRequest`.
 */
class OWL_API Autosaver final {
public:
	/**
	 * @brief
	 *  Count a frame of the game.
	 * @param[in] iSettings The policy in force.
	 * @param[in] iSeconds Duration of the frame.
	 * @return True once the interval elapsed: save now.
	 */
	[[nodiscard]] auto onUpdate(const AutosaveSettings& iSettings, double iSeconds) -> bool;

	/**
	 * @brief
	 *  A scene started.
	 * @param[in] iSettings The policy in force.
	 * @return True when the policy saves on scene change: save now.
	 */
	[[nodiscard]] auto onSceneChange(const AutosaveSettings& iSettings) -> bool;

	/**
	 * @brief
	 *  Count a frame and notice a new scene: the one call a game loop makes.
	 * @param[in] iSettings The policy in force.
	 * @param[in] iSeconds Duration of the frame.
	 * @param[in] iSceneKey Identity of the running scene (its address); a change is a scene change.
	 * @return True when the policy asks for a save now.
	 */
	[[nodiscard]] auto onFrame(const AutosaveSettings& iSettings, double iSeconds, const void* iSceneKey) -> bool;

	/**
	 * @brief
	 *  Start counting the interval again.
	 */
	void reset() { m_elapsed = 0.0; }

private:
	/// Seconds since the last save or reset.
	double m_elapsed{0.0};
	/// Scene seen by the last frame.
	const void* mp_scene{nullptr};
};

}// namespace owl::scene
