/**
 * @file RailsSchedule.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "scene/RailsLedger.h"

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace owl::scene {

/**
 * @brief
 *  The next date of every ledger of a scene, in one ordered list. It holds nothing the ledgers do not give again: it is
 *  neither saved nor copied.
 */
class RailsSchedule final {
public:
	/// Most events given per time of the rails clock; the others wait for its next advance, their dates kept.
	static constexpr uint32_t maxEvents = 256;
	/// Most searches of a shadow or a sphere of influence per time of the rails clock.
	static constexpr uint32_t maxSearches = 64;
	/// Most events of one record at one date given per time of the rails clock: a loop holds no other record.
	static constexpr uint32_t maxEventsAtDate = 64;

	/// What a search of the shadow and of the spheres of influence finds.
	struct Found {
		/// Date of the event, or the one the search starts again at; infinity when nothing can ever come.
		double date = 0.0;
		/// The event, none when the search only ran out.
		std::optional<RailsEvent> event;
	};

	/// The place of a ledger in the list.
	struct Entry {
		/// Date it is listed at, none out of the list.
		std::optional<double> date;
		/// The event of that date; none to search again there.
		std::optional<RailsEvent> event;
		/// Result of the last search, none when it must be done again.
		std::optional<Found> found;
		/// Date of the last event given.
		double lastDate = 0.0;
		/// Number of events given at `lastDate` since the clock moved.
		uint32_t repeats = 0;
	};

	/**
	 * @brief
	 *  Mark a ledger as changed: its next date is worked out again at the next read.
	 * @param[in] iId The id of the record.
	 * @param[in] iSearch The shadow and the spheres of influence are searched again too.
	 */
	void invalidate(const uint64_t iId, const bool iSearch) {
		auto& entry = m_entries[iId];
		unlist(iId, entry);
		if (iSearch)
			entry.found.reset();
		m_changed.insert(iId);
	}

	/**
	 * @brief
	 *  Forget a ledger.
	 * @param[in] iId The id of the record.
	 */
	void erase(const uint64_t iId) {
		if (const auto it = m_entries.find(iId); it != m_entries.end()) {
			unlist(iId, it->second);
			m_entries.erase(it);
		}
		m_changed.erase(iId);
	}

	/**
	 * @brief
	 *  List a ledger at its next date.
	 * @param[in] iId The id of the record.
	 * @param[in] iNext The date and its event; nothing is listed at infinity.
	 */
	void list(const uint64_t iId, const Found& iNext) {
		auto& entry = m_entries[iId];
		unlist(iId, entry);
		m_changed.erase(iId);
		if (iNext.date >= std::numeric_limits<double>::infinity())
			return;
		entry.date = iNext.date;
		entry.event = iNext.event;
		m_dates.emplace(iNext.date, iId);
	}

	/**
	 * @brief
	 *  Put a ledger aside until the clock moves, its date kept.
	 * @param[in] iId The id of the record.
	 */
	void hold(const uint64_t iId) {
		const auto& entry = m_entries[iId];
		if (!entry.date)
			return;
		m_dates.erase({*entry.date, iId});
		m_held.push_back(iId);
	}

	/**
	 * @brief
	 *  Start the counts again when the clock has moved.
	 * @param[in] iTime The rails clock, in seconds.
	 */
	void setClock(const double iTime) {
		if (iTime <= m_clock && iTime >= m_clock)
			return;
		m_clock = iTime;
		m_events = 0;
		m_searches = 0;
		for (const auto id: m_held) {
			const auto it = m_entries.find(id);
			if (it == m_entries.end() || !it->second.date)
				continue;
			it->second.repeats = 0;
			m_dates.emplace(*it->second.date, id);
		}
		m_held.clear();
	}

	/**
	 * @brief
	 *  Count a search of the present time.
	 * @return False when the time has none left.
	 */
	auto spendSearch() -> bool {
		if (m_searches >= maxSearches)
			return false;
		++m_searches;
		return true;
	}

	/**
	 * @brief
	 *  Count an event of the present time.
	 * @return False when the time has none left.
	 */
	auto spendEvent() -> bool {
		if (m_events >= maxEvents)
			return false;
		++m_events;
		return true;
	}

	/**
	 * @brief
	 *  The place of a ledger, created when missing.
	 * @param[in] iId The id of the record.
	 * @return The entry.
	 */
	[[nodiscard]] auto getEntry(const uint64_t iId) -> Entry& { return m_entries[iId]; }

	/**
	 * @brief
	 *  The ledgers changed since their date was worked out.
	 * @return The ids.
	 */
	[[nodiscard]] auto getChanged() const -> const std::set<uint64_t>& { return m_changed; }

	/**
	 * @brief
	 *  The dates, the next one first, then by id.
	 * @return The date and the id of each listed ledger.
	 */
	[[nodiscard]] auto getDates() const -> const std::set<std::pair<double, uint64_t>>& { return m_dates; }

private:
	/**
	 * @brief
	 *  Take a ledger out of the list, the result of its last search kept.
	 * @param[in] iId The id of the record.
	 * @param[in,out] ioEntry Its place.
	 */
	void unlist(const uint64_t iId, Entry& ioEntry) {
		if (ioEntry.date)
			m_dates.erase({*ioEntry.date, iId});
		ioEntry.date.reset();
		ioEntry.event.reset();
	}

	/// The ledgers, by id of their record.
	std::map<uint64_t, Entry> m_entries;
	/// The ordered list.
	std::set<std::pair<double, uint64_t>> m_dates;
	/// The ledgers whose next date is unknown.
	std::set<uint64_t> m_changed;
	/// The ledgers put aside until the clock moves.
	std::vector<uint64_t> m_held;
	/// The time the counts are for.
	double m_clock = 0.0;
	/// Events given at that time.
	uint32_t m_events = 0;
	/// Searches done at that time.
	uint32_t m_searches = 0;
};

}// namespace owl::scene
