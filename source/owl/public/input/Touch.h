/**
 * @file Touch.h
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <array>
#include <cstddef>

namespace owl::input {

/// Number of simultaneous touch points an input state carries.
inline constexpr std::size_t g_TouchCount = 10;

/**
 * @brief
 *  One finger on a touch screen: the slot is the pointer id of the device, stable while the finger stays down.
 */
struct OWL_API TouchPoint {
	/// Whether the finger is on the screen.
	bool active = false;
	/// Position in the window, in pixels.
	math::vec2 position{0.f, 0.f};
	/// Where the finger went down, in pixels: the centre of a virtual stick.
	math::vec2 origin{0.f, 0.f};

	/**
	 * @brief
	 *  Compare two touch points.
	 * @param[in] iOther The other point.
	 * @return True when both have the same state and position.
	 */
	auto operator==(const TouchPoint& iOther) const -> bool = default;
};

/// Touch points of one sample, indexed by slot.
using TouchArray = std::array<TouchPoint, g_TouchCount>;

/**
 * @brief
 *  Two-finger gesture between two samples, computed from the two lowest slots held in both.
 */
struct OWL_API GestureState {
	/// Whether two fingers were on the screen at both samples.
	bool active = false;
	/// Ratio of the distance between the fingers now over before (above 1 spreads, below 1 pinches); 1 when inactive.
	float pinch = 1.f;
	/// Motion of the middle of the two fingers, in pixels; zero when inactive.
	math::vec2 pan{0.f, 0.f};
	/// Middle of the two fingers now, in pixels; zero when inactive.
	math::vec2 center{0.f, 0.f};
};

/**
 * @brief
 *  Pinch and two-finger pan between two samples.
 * @param[in] iPrevious Touch points at the previous sample.
 * @param[in] iCurrent Touch points at the current sample.
 * @return The gesture; inactive unless two slots are held in both samples.
 */
OWL_API auto evaluateGesture(const TouchArray& iPrevious, const TouchArray& iCurrent) -> GestureState;

/**
 * @brief
 *  Number of fingers on the screen.
 * @param[in] iTouches The touch points.
 * @return The count of active points.
 */
OWL_API auto countTouches(const TouchArray& iTouches) -> std::size_t;

}// namespace owl::input
