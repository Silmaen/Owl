/**
 * @file Touch.cpp
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "input/Touch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace owl::input {

auto countTouches(const TouchArray& iTouches) -> std::size_t {
	return static_cast<std::size_t>(
			std::ranges::count_if(iTouches, [](const TouchPoint& iPoint) -> bool { return iPoint.active; }));
}

auto evaluateGesture(const TouchArray& iPrevious, const TouchArray& iCurrent) -> GestureState {
	std::array<std::size_t, 2> slots{};
	std::size_t found = 0;
	for (std::size_t slot = 0; slot < g_TouchCount && found < slots.size(); ++slot)
		if (iPrevious[slot].active && iCurrent[slot].active)
			slots[found++] = slot;
	if (found < slots.size())
		return {};
	const auto& beforeA = iPrevious[slots[0]].position;
	const auto& beforeB = iPrevious[slots[1]].position;
	const auto& nowA = iCurrent[slots[0]].position;
	const auto& nowB = iCurrent[slots[1]].position;
	const auto distance = [](const math::vec2& iFirst, const math::vec2& iSecond) -> float {
		const auto delta = iSecond - iFirst;
		return std::sqrt(delta.x() * delta.x() + delta.y() * delta.y());
	};
	GestureState gesture;
	gesture.active = true;
	if (const float before = distance(beforeA, beforeB); before > 1e-3f)
		gesture.pinch = distance(nowA, nowB) / before;
	gesture.center = (nowA + nowB) * 0.5f;
	gesture.pan = gesture.center - (beforeA + beforeB) * 0.5f;
	return gesture;
}

}// namespace owl::input
