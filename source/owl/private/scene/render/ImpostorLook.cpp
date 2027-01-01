/**
 * @file ImpostorLook.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "ImpostorLook.h"

#include "renderer/MeshMerge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace owl::scene::render {

namespace {
// The glow, the soot and the frost of a packed look, from 0 to 1.
auto unpackLook(const uint32_t iLook) -> math::vec3 {
	constexpr uint32_t mask = 1023U;
	constexpr float levels = 1023.f;
	return {static_cast<float>(iLook & mask) / levels, static_cast<float>((iLook >> 10U) & mask) / levels,
			static_cast<float>((iLook >> 20U) & mask) / levels};
}
}// namespace

auto boundingArea(const math::vec3& iMin, const math::vec3& iMax, const math::mat4& iTransform) -> float {
	std::array<math::vec3, 3> edges{};
	for (size_t axis = 0; axis < 3; ++axis)
		edges[axis] =
				math::vec3{iTransform(0, axis), iTransform(1, axis), iTransform(2, axis)} * (iMax[axis] - iMin[axis]);
	return (edges[0] ^ edges[1]).norm() + (edges[1] ^ edges[2]).norm() + (edges[2] ^ edges[0]).norm();
}

void ImpostorLook::setAreas(std::vector<float> iAreas) {
	m_areas = std::move(iAreas);
	m_looks.clear();
	m_look = 0;
}

auto ImpostorLook::update(const std::span<const uint32_t> iLooks) -> bool {
	if (std::ranges::equal(iLooks, m_looks))
		return false;
	m_looks.assign(iLooks.begin(), iLooks.end());
	math::vec3 sum{0.f, 0.f, 0.f};
	float total = 0.f;
	for (size_t index = 0; index < std::min(m_looks.size(), m_areas.size()); ++index) {
		const float area = m_areas[index];
		const auto look = unpackLook(m_looks[index]);
		sum += math::vec3{look.x() * look.x(), look.y(), look.z()} * area;
		total += area;
	}
	m_look = total > 0.f ? renderer::packPartLook({std::sqrt(sum.x() / total), sum.y() / total, sum.z() / total}) : 0U;
	return true;
}

}// namespace owl::scene::render
