/**
 * @file VoiceBudget.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"

#include <cstdint>
#include <span>
#include <vector>

namespace owl::sound {

/// Default most sounds a backend plays through a real source at once; the others are virtual.
inline constexpr uint32_t g_defaultMaxVoices = 32;

/// Audibility below which a sound is virtual even when sources are left.
inline constexpr float g_inaudibleGain = 1e-3f;

/**
 * @brief
 *  What the voice budget reads of a playing sound.
 */
struct VoiceState {
	/// Priority of the sound: a higher one keeps its source first.
	int32_t priority = 0;
	/// Gain of the sound.
	float gain = 1.f;
	/// Whether it is placed in the world (else it plays at the listener).
	bool spatial = false;
	/// Position in the world, when spatial.
	math::vec3f position{0.f, 0.f, 0.f};
	/// Distance beyond which the attenuation stops.
	float maxDistance = 50.f;
	/// Rolloff of the attenuation.
	float rolloff = 1.f;
	/// Whether it streams from its file: a stream keeps its source, it cannot be resumed at a place.
	bool streamed = false;
	/// Whether it is paused (a paused sound is heard at no gain).
	bool paused = false;
};

/**
 * @brief
 *  Gain a sound reaches the listener with: its gain by the clamped inverse distance attenuation of OpenAL (reference
 *  distance 1), 0 when paused.
 * @param[in] iSound The sound.
 * @param[in] iListener Position of the listener.
 * @return The gain.
 */
[[nodiscard]] OWL_API auto voiceAudibility(const VoiceState& iSound, const math::vec3f& iListener) -> float;

/**
 * @brief
 *  Choose the sounds that play through a real source: every stream, then the others by priority then audibility
 *  while the @p iMaxReal sources last (the streams count first); a sound below `g_inaudibleGain` is virtual.
 * @param[in] iSounds The playing sounds.
 * @param[in] iListener Position of the listener.
 * @param[in] iMaxReal Most real sources.
 * @return For each sound, whether it gets a real source.
 */
[[nodiscard]] OWL_API auto chooseRealVoices(std::span<const VoiceState> iSounds, const math::vec3f& iListener,
											uint32_t iMaxReal) -> std::vector<bool>;

}// namespace owl::sound
