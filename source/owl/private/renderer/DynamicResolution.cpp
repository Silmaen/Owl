/**
 * @file DynamicResolution.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/DynamicResolution.h"

#include <algorithm>
#include <cmath>

namespace owl::renderer {

namespace {
// The scale on the grid of steps, within its bounds (no drift from repeated sums).
auto onGrid(const float iScale) -> float {
	const float steps = std::round(iScale / DynamicResolution::g_step);
	return std::clamp(steps * DynamicResolution::g_step, DynamicResolution::g_floor, 1.f);
}
}// namespace

auto DynamicResolution::update(const double iGpuMs, const float iTargetMs) -> bool {
	if (iTargetMs <= 0.f || !std::isfinite(iGpuMs) || iGpuMs <= 0.0)
		return false;
	if (m_settleFrames > 0) {
		--m_settleFrames;
		return false;
	}
	const auto target = static_cast<double>(iTargetMs);
	m_overFrames = iGpuMs > target ? m_overFrames + 1 : 0;
	m_underFrames = iGpuMs < target * static_cast<double>(g_upShare) ? m_underFrames + 1 : 0;
	float next = m_scale;
	if (m_overFrames >= g_downFrames)
		next = onGrid(m_scale - g_step);
	else if (m_underFrames >= g_upFrames)
		next = onGrid(m_scale + g_step);
	if (m_overFrames >= g_downFrames || m_underFrames >= g_upFrames) {
		m_overFrames = 0;
		m_underFrames = 0;
	}
	const bool changed = std::abs(next - m_scale) > 1e-6f;
	if (changed) {
		m_scale = next;
		m_settleFrames = g_settleFrames;
	}
	return changed;
}

void DynamicResolution::reset(const float iScale) {
	m_scale = onGrid(iScale);
	m_overFrames = 0;
	m_underFrames = 0;
	m_settleFrames = 0;
}

}// namespace owl::renderer
