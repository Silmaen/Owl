/**
 * @file MotionTable.cpp
 * @author Silmaen
 * @date 02/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/MotionTable.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace owl::renderer {

namespace {

constexpr uint32_t g_hashFactor = 0x9E3779B1u;
constexpr uint32_t g_minSlots = 8;
// Rounding of a world position in double, relative to its distance to the origin, and its floor in metres.
constexpr double g_roundingShare = 1e-15;
constexpr double g_roundingFloor = 1e-9;
// Volume of the axes of a body over the product of their lengths, under which the body is flat.
constexpr double g_flatVolume = 1e-9;

auto hashSlot(const int32_t iEntity, const uint32_t iShift) -> uint32_t {
	return (static_cast<uint32_t>(iEntity) * g_hashFactor) >> iShift;
}

}// namespace

auto MotionTable::toPose(const math::mat4& iModel, const math::vec3d& iEye) -> Pose {
	const auto column = [&iModel](const size_t iColumn) -> math::vec3d {
		return {static_cast<double>(iModel(0, iColumn)), static_cast<double>(iModel(1, iColumn)),
				static_cast<double>(iModel(2, iColumn))};
	};
	return {.axisX = column(0), .axisY = column(1), .axisZ = column(2), .position = column(3) - iEye};
}

auto MotionTable::getMotion(const Pose& iPrevious, const Pose& iCurrent) -> std::optional<math::mat4> {
	// The rows of the inverse of the axes are the cross products of its columns over their volume.
	const math::vec3d crossX = iCurrent.axisY ^ iCurrent.axisZ;
	const math::vec3d crossY = iCurrent.axisZ ^ iCurrent.axisX;
	const math::vec3d crossZ = iCurrent.axisX ^ iCurrent.axisY;
	const double volume = iCurrent.axisX * crossX;
	const double reach = iCurrent.axisX.norm() * iCurrent.axisY.norm() * iCurrent.axisZ.norm();
	if (reach <= 0.0 || std::abs(volume) <= g_flatVolume * reach)
		return std::nullopt;
	math::mat4 motion = math::identity<float, 4>();
	for (size_t row = 0; row < 3; ++row) {
		double offset = iPrevious.position[row];
		for (size_t column = 0; column < 3; ++column) {
			const double value = (iPrevious.axisX[row] * crossX[column] + iPrevious.axisY[row] * crossY[column] +
								  iPrevious.axisZ[row] * crossZ[column]) /
								 volume;
			offset -= value * iCurrent.position[column];
			motion(row, column) = static_cast<float>(value);
		}
		motion(row, 3) = static_cast<float>(offset);
	}
	return motion;
}

void MotionTable::beginFrame(const math::vec3d& iEye) {
	++m_frame;
	m_previousEye = m_eye;
	m_eye = iEye;
	m_keys.clear();
	m_motions.clear();
	m_words.clear();
}

auto MotionTable::hasMoved(const Pose& iPrevious, const Pose& iCurrent) const -> bool {
	if (iPrevious.axisX != iCurrent.axisX || iPrevious.axisY != iCurrent.axisY || iPrevious.axisZ != iCurrent.axisZ)
		return true;
	const math::vec3d move = (iCurrent.position - iPrevious.position) + (m_eye - m_previousEye);
	const double rounding = g_roundingFloor + g_roundingShare * (m_eye.norm() + iCurrent.position.norm());
	return move.norm() > rounding;
}

auto MotionTable::record(const int32_t iEntity, const Pose& iPose, const bool iSeeThrough) -> bool {
	if (iEntity == -1 || m_frame == 0)
		return false;
	const size_t slot = static_cast<uint32_t>(iEntity) & g_slotMask;
	if (slot >= m_entries.size())
		m_entries.resize(slot + 1);
	auto& [entity, frame, pose] = m_entries[slot];
	const bool known = entity == iEntity;
	if (known && frame == m_frame)
		return false;
	const bool moved = known && frame + 1 == m_frame && hasMoved(pose, iPose);
	const auto motion = moved ? getMotion(pose, iPose) : std::nullopt;
	entity = iEntity;
	frame = m_frame;
	pose = iPose;
	if (!motion)
		return false;
	m_keys.push_back({.entity = iEntity,
					  .motion = static_cast<int32_t>(m_motions.size()) | (iSeeThrough ? g_seeThroughBit : 0)});
	m_motions.push_back(*motion);
	return true;
}

void MotionTable::share(const int32_t iEntity) {
	if (iEntity != -1 && !m_keys.empty())
		m_keys.push_back({.entity = iEntity, .motion = m_keys.back().motion});
}

auto MotionTable::fillTable(const uint32_t iSlots) -> bool {
	m_words.assign(iSlots / 2, math::vec4i{-1, -1, -1, -1});
	m_hashShift = 32u - static_cast<uint32_t>(std::countr_zero(iSlots));
	for (const auto& [entity, motion]: m_keys) {
		bool placed = false;
		for (uint32_t probe = 0; probe < g_maxProbes && !placed; ++probe) {
			const uint32_t slot = (hashSlot(entity, m_hashShift) + probe) & (iSlots - 1);
			auto& word = m_words[slot / 2];
			const size_t pair = size_t{slot % 2} * 2;
			// The first motion of an id stays.
			placed = word[pair + 1] < 0 || word[pair] == entity;
			if (word[pair + 1] < 0) {
				word[pair] = entity;
				word[pair + 1] = motion;
			}
		}
		if (!placed)
			return false;
	}
	return true;
}

auto MotionTable::build() -> std::span<const math::vec4i> {
	OWL_PROFILE_FUNCTION()

	m_words.clear();
	m_firstMotionWord = 0;
	if (m_motions.empty())
		return m_words;
	// Two thirds full at most: an id is found within a few probes.
	auto slots = std::bit_ceil(std::max(g_minSlots, static_cast<uint32_t>(m_keys.size() + m_keys.size() / 2)));
	while (!fillTable(slots)) slots *= 2;
	m_firstMotionWord = slots / 2;
	m_words.reserve(m_words.size() + m_motions.size() * g_motionWords);
	for (const auto& motion: m_motions) {
		for (size_t row = 0; row < g_motionWords; ++row)
			m_words.emplace_back(std::bit_cast<int32_t>(motion(row, 0)), std::bit_cast<int32_t>(motion(row, 1)),
								 std::bit_cast<int32_t>(motion(row, 2)), std::bit_cast<int32_t>(motion(row, 3)));
	}
	return m_words;
}

auto MotionTable::find(const int32_t iEntity) const -> std::optional<Motion> {
	if (m_firstMotionWord == 0 || m_words.empty())
		return std::nullopt;
	const uint32_t slots = m_firstMotionWord * 2;
	for (uint32_t probe = 0; probe < g_maxProbes; ++probe) {
		const uint32_t slot = (hashSlot(iEntity, m_hashShift) + probe) & (slots - 1);
		const auto& word = m_words[slot / 2];
		const size_t pair = size_t{slot % 2} * 2;
		const int32_t index = word[pair + 1];
		if (index < 0)
			return std::nullopt;
		if (word[pair] != iEntity)
			continue;
		Motion motion{.toPrevious = math::identity<float, 4>(), .seeThrough = (index & g_seeThroughBit) != 0};
		const size_t first = m_firstMotionWord + static_cast<size_t>(index & ~g_seeThroughBit) * g_motionWords;
		for (size_t row = 0; row < g_motionWords; ++row)
			for (size_t column = 0; column < 4; ++column)
				motion.toPrevious(row, column) = std::bit_cast<float>(m_words[first + row][column]);
		return motion;
	}
	return std::nullopt;
}

void MotionTable::clear() {
	if (m_frame == 0)
		return;
	*this = MotionTable{};
}

}// namespace owl::renderer
