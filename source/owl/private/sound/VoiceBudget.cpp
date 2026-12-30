/**
 * @file VoiceBudget.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "sound/VoiceBudget.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <vector>

namespace owl::sound {

auto voiceAudibility(const VoiceState& iSound, const math::vec3f& iListener) -> float {
	if (iSound.paused)
		return 0.f;
	const float gain = std::max(iSound.gain, 0.f);
	if (!iSound.spatial)
		return gain;
	constexpr float reference = 1.f;
	const math::vec3f offset = iSound.position - iListener;
	const float distance = std::clamp(offset.norm(), reference, std::max(iSound.maxDistance, reference));
	return gain * reference / (reference + std::max(iSound.rolloff, 0.f) * (distance - reference));
}

auto chooseRealVoices(const std::span<const VoiceState> iSounds, const math::vec3f& iListener, const uint32_t iMaxReal)
		-> std::vector<bool> {
	std::vector<bool> real(iSounds.size(), false);
	std::vector<float> audibility(iSounds.size());
	std::vector<size_t> order(iSounds.size());
	std::iota(order.begin(), order.end(), size_t{0});
	for (size_t index = 0; index < iSounds.size(); ++index)
		audibility[index] = voiceAudibility(iSounds[index], iListener);
	std::ranges::stable_sort(order, [&](const size_t iLeft, const size_t iRight) -> bool {
		if (iSounds[iLeft].streamed != iSounds[iRight].streamed)
			return iSounds[iLeft].streamed;
		if (iSounds[iLeft].priority != iSounds[iRight].priority)
			return iSounds[iLeft].priority > iSounds[iRight].priority;
		return audibility[iLeft] > audibility[iRight];
	});
	uint32_t left = iMaxReal;
	for (const size_t index: order) {
		// A stream cannot resume at a place: it keeps its source, over the budget if it must.
		if (iSounds[index].streamed) {
			real[index] = true;
			left = left > 0 ? left - 1 : 0;
			continue;
		}
		if (left == 0)
			break;
		if (audibility[index] < g_inaudibleGain)
			continue;
		real[index] = true;
		--left;
	}
	return real;
}

}// namespace owl::sound
