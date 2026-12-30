/**
 * @file FramePacer.h
 * @author Silmaen
 * @date 24/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Core.h"

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace owl::core {

/**
 * @brief
 *  Spaces loop iterations by a fixed period: each call schedules the next deadline one period after the previous one.
 *
 * A late iteration restarts the schedule from now instead of letting the next ones run back to back to catch up.
 */
class OWL_API FramePacer {
public:
	/// The clock of the deadlines.
	using clock = std::chrono::steady_clock;

	/**
	 * @brief
	 *  Set the period between two iterations and restart the schedule.
	 * @param[in] iPeriod The period, zero or negative for no pacing.
	 * @param[in] iNow The current time.
	 */
	void setPeriod(clock::duration iPeriod, clock::time_point iNow);

	/**
	 * @brief
	 *  Set the period from a number of iterations per second and restart the schedule.
	 * @param[in] iPerSecond Iterations per second, 0 for no pacing.
	 * @param[in] iNow The current time.
	 */
	void setRate(uint32_t iPerSecond, clock::time_point iNow);

	/**
	 * @brief
	 *  Get the period between two iterations.
	 * @return The period, zero without pacing.
	 */
	[[nodiscard]] auto getPeriod() const -> clock::duration { return m_period; }

	/**
	 * @brief
	 *  Check if the iterations are paced.
	 * @return True when a period is set.
	 */
	[[nodiscard]] auto isActive() const -> bool { return m_period > clock::duration::zero(); }

	/**
	 * @brief
	 *  Schedule the next iteration.
	 * @param[in] iNow The end of the current iteration.
	 * @return When the next iteration may start: @p iNow when it is late or without pacing.
	 */
	auto next(clock::time_point iNow) -> clock::time_point;

	/**
	 * @brief
	 *  Schedule the next iteration and sleep until it may start.
	 * @details On the Web it returns at once: the browser paces the frames to the display.
	 */
	void wait();

private:
	/// Period between two iterations, zero for none.
	clock::duration m_period{};
	/// Deadline of the next iteration.
	clock::time_point m_deadline;
};

/// Pace of a minimized window without a background limit: it draws nothing, the loop only keeps the sound going.
inline constexpr uint32_t g_minimizedFrameRate = 15;

/**
 * @brief
 *  The rate the main loop runs at: the frame rate limit, capped by the background limit while the window is out of
 *  focus or minimized (a minimized window at `g_minimizedFrameRate` when there is no background limit).
 * @param[in] iLimit Frame rate limit, 0 for none.
 * @param[in] iBackgroundLimit Frame rate limit out of focus, 0 for none.
 * @param[in] iFocused Whether the window has the input focus.
 * @param[in] iMinimized Whether the window is minimized.
 * @return Iterations per second, 0 for no pacing.
 */
[[nodiscard]] constexpr auto pacedFrameRate(const uint32_t iLimit, const uint32_t iBackgroundLimit, const bool iFocused,
											const bool iMinimized) -> uint32_t {
	if (iFocused && !iMinimized)
		return iLimit;
	const uint32_t fallback = iMinimized ? g_minimizedFrameRate : 0;
	const uint32_t cap = iBackgroundLimit > 0 ? iBackgroundLimit : fallback;
	if (cap == 0)
		return iLimit;
	return iLimit == 0 ? cap : std::min(iLimit, cap);
}

}// namespace owl::core
