/**
 * @file DynamicResolution.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>

namespace owl::renderer {

/**
 * @brief
 *  The render scale of the 3D layers held to a GPU frame time: it steps down when the frames run over the target, back
 *  up when they run well under it for a while, between `g_floor` and 1. The band between the two thresholds and the
 *  frames each needs keep it from swinging; after a step the next frames settle before they count.
 */
class OWL_API DynamicResolution final {
public:
	/// Change of the render scale at each step.
	static constexpr float g_step = 0.05f;
	/// Smallest render scale.
	static constexpr float g_floor = 0.5f;
	/// Frames in a row over the target before the scale steps down.
	static constexpr uint32_t g_downFrames = 6;
	/// Frames in a row under `g_upShare` of the target before the scale steps up.
	static constexpr uint32_t g_upFrames = 30;
	/// Share of the target under which a frame counts toward a step up (a step up draws about 10 % more pixels).
	static constexpr float g_upShare = 0.8f;
	/// Frames after a step whose times are not counted: they may still have been drawn at the scale before.
	static constexpr uint32_t g_settleFrames = 3;

	/**
	 * @brief
	 *  Count the GPU time of a frame and step the render scale when it is due.
	 * @param[in] iGpuMs GPU time of a frame, in milliseconds.
	 * @param[in] iTargetMs Frame time to hold, in milliseconds (none at or below 0).
	 * @return True when the render scale changed.
	 */
	auto update(double iGpuMs, float iTargetMs) -> bool;

	/**
	 * @brief
	 *  Get the render scale.
	 * @return The scale, from `g_floor` to 1.
	 */
	[[nodiscard]] auto getScale() const -> float { return m_scale; }

	/**
	 * @brief
	 *  Start over from a render scale, the counts forgotten.
	 * @param[in] iScale The scale, clamped to `g_floor` and 1.
	 */
	void reset(float iScale = 1.f);

private:
	/// The render scale.
	float m_scale = 1.f;
	/// Frames over the target in a row.
	uint32_t m_overFrames = 0;
	/// Frames well under the target in a row.
	uint32_t m_underFrames = 0;
	/// Frames still to skip after a step.
	uint32_t m_settleFrames = 0;
};

}// namespace owl::renderer
