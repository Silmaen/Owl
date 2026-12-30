/**
 * @file PlanetScatterCache.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "renderer/PlanetScatter.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace owl::renderer {

/**
 * @brief
 *  The placed scatter cells of a surface, the least recently used ones dropped past a number of objects.
 */
class PlanetScatterCache final {
public:
	/**
	 * @brief
	 *  Find a placed cell.
	 * @param[in] iRule The rule.
	 * @param[in] iCell Packed key of the cell.
	 * @return The cell, null when it is not placed.
	 */
	[[nodiscard]] auto find(const PlanetScatterRule& iRule, uint64_t iCell) -> shared<const PlanetScatterCell>;

	/**
	 * @brief
	 *  Keep a placed cell.
	 * @param[in] iRule The rule.
	 * @param[in] iCell Packed key of the cell.
	 * @param[in] iPlaced The cell.
	 * @return The cell kept: the one another thread placed first, if any.
	 */
	auto insert(const PlanetScatterRule& iRule, uint64_t iCell, shared<const PlanetScatterCell> iPlaced)
			-> shared<const PlanetScatterCell>;

	/**
	 * @brief
	 *  Get the memory of the kept cells.
	 * @return The bytes.
	 */
	[[nodiscard]] auto getBytes() -> uint64_t;

	/**
	 * @brief
	 *  Drop every kept cell, placed again at its next use.
	 */
	void clear();

private:
	/// A kept cell.
	struct Entry {
		/// The cell.
		shared<const PlanetScatterCell> cell;
		/// Clock of its last use.
		uint64_t lastUsed = 0;
	};
	/// The cells of one placement.
	struct Slot {
		/// The rule, reduced to what places its objects.
		PlanetScatterRule rule;
		/// The cells, by packed key.
		std::unordered_map<uint64_t, Entry> cells;
	};
	/**
	 * @brief
	 *  Slot of a rule.
	 * @param[in] iRule The rule.
	 * @return The slot, null when the rule has none.
	 */
	[[nodiscard]] auto findSlot(const PlanetScatterRule& iRule) -> Slot*;
	/**
	 * @brief
	 *  Drops the least recently used cells past the limit.
	 */
	void trim();
	/// Guards everything below.
	std::mutex m_mutex;
	/// The placements.
	std::vector<Slot> m_slots;
	/// Uses so far.
	uint64_t m_clock = 0;
	/// Weight of the kept cells.
	size_t m_weight = 0;
	/// Objects of the kept cells.
	size_t m_objects = 0;
};

}// namespace owl::renderer
