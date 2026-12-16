/**
 * @file UpgradePrompt.h
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "../ProjectUpgrade.h"

#include <cstdint>

namespace owl::nest::panel {

/**
 * @brief
 *  Modal shown when a project of an earlier Owl opens: the documents to migrate, by format, and the choice to back
 *  the project up and upgrade it; a project holding files of a newer Owl is only reported.
 */
class UpgradePrompt final {
public:
	/**
	 * @brief
	 *  The user's answer.
	 */
	enum struct Choice : uint8_t {
		None,///< No choice this frame (modal closed or still open).
		Upgrade,///< Copy the project aside, then migrate its documents.
		Skip,///< Open the project as it is; its documents are migrated in memory when loaded.
	};

	/**
	 * @brief
	 *  Show the modal for a plan.
	 * @param[in] iPlan The documents found by the scan.
	 */
	void open(UpgradePlan iPlan);

	/**
	 * @brief
	 *  Whether the modal waits for a choice.
	 * @return True while it is open.
	 */
	[[nodiscard]] auto isOpen() const -> bool { return m_open; }

	/**
	 * @brief
	 *  The plan shown.
	 * @return The plan.
	 */
	[[nodiscard]] auto getPlan() const -> const UpgradePlan& { return m_plan; }

	/**
	 * @brief
	 *  Draw the modal.
	 * @return The choice made this frame.
	 */
	auto onImGuiRender() -> Choice;

private:
	/// The documents found by the scan.
	UpgradePlan m_plan;
	/// True while the modal waits for a choice.
	bool m_open = false;
	/// True until the ImGui popup is opened.
	bool m_openRequested = false;
};

}// namespace owl::nest::panel
