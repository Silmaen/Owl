/**
 * @file AssemblyFlex.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "AssemblyFlex.h"

#include "math/quaternion.h"
#include "math/trigonometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::scene::render {

namespace {

// The spring of every link: its swings per second and its damping (1 comes back without a swing).
constexpr double g_frequency = 1.5;
constexpr double g_damping = 0.4;
// A load that moves the target by less, in radians, is noise: the link stays at rest.
constexpr float g_deadBand = 2e-4f;
// Below these, in radians and radians per second, a link has reached its target.
constexpr float g_restAngle = 1e-5f;
constexpr float g_restSpeed = 1e-4f;
// Thickness of a link between two parts without a shape, and the least one, in metres.
constexpr float g_defaultSize = 1.f;
constexpr float g_minSize = 0.01f;

// The exact motion of the spring over a step: its angle and speed are a linear combination of those before.
struct SpringStep {
	float angleToAngle = 1.f;
	float speedToAngle = 0.f;
	float angleToSpeed = 0.f;
	float speedToSpeed = 1.f;
};

auto springOver(const double iSeconds) -> SpringStep {
	const double pulse = 2.0 * std::numbers::pi * g_frequency;
	const double swing = pulse * std::sqrt(1.0 - g_damping * g_damping);
	const double decay = std::exp(-g_damping * pulse * iSeconds);
	const double cosine = decay * std::cos(swing * iSeconds);
	const double sine = decay * std::sin(swing * iSeconds) / swing;
	return {.angleToAngle = static_cast<float>(cosine + g_damping * pulse * sine),
			.speedToAngle = static_cast<float>(sine),
			.angleToSpeed = static_cast<float>(-pulse * pulse * sine),
			.speedToSpeed = static_cast<float>(cosine - g_damping * pulse * sine)};
}

auto limited(const math::vec3& iTurn, const float iLimit) -> math::vec3 {
	const float angle = iTurn.norm();
	return angle > iLimit ? iTurn * (iLimit / angle) : iTurn;
}

auto toQuaternion(const math::vec3& iTurn) -> math::quat {
	const float angle = iTurn.norm();
	// Half the turn is the limit of sin(angle / 2) / angle at 0.
	const float share = angle > 1e-6f ? std::sin(angle * 0.5f) / angle : 0.5f;
	return {std::cos(angle * 0.5f), iTurn.x() * share, iTurn.y() * share, iTurn.z() * share};
}

auto thicknessOf(const FlexLink& iLink, const FlexLink& iParent) -> float {
	if (iLink.size > 0.f && iParent.size > 0.f)
		return std::max(std::min(iLink.size, iParent.size), g_minSize);
	const float known = std::max(iLink.size, iParent.size);
	return known > 0.f ? std::max(known, g_minSize) : g_defaultSize;
}

// Moves the angle of a link toward its target over a step; true when it moved.
auto swingToward(const SpringStep& iSpring, const math::vec3& iTarget, math::vec3& ioAngle, math::vec3& ioSpeed)
		-> bool {
	const math::vec3 before = ioAngle;
	const math::vec3 away = ioAngle - iTarget;
	math::vec3 left = away * iSpring.angleToAngle + ioSpeed * iSpring.speedToAngle;
	ioSpeed = away * iSpring.angleToSpeed + ioSpeed * iSpring.speedToSpeed;
	if (left.norm() < g_restAngle && ioSpeed.norm() < g_restSpeed) {
		left = {0.f, 0.f, 0.f};
		ioSpeed = {0.f, 0.f, 0.f};
	}
	ioAngle = iTarget + left;
	return ioAngle != before;
}
}// namespace

void AssemblyFlex::setLinks(const std::span<const FlexLink> iLinks) {
	const bool same = std::ranges::equal(iLinks, m_links, {}, &FlexLink::id, &FlexLink::id);
	if (!same) {
		std::unordered_map<uint64_t, size_t> places;
		for (size_t index = 0; index < m_links.size(); ++index) places.emplace(m_links[index].id, index);
		std::vector<State> states(iLinks.size());
		for (size_t index = 1; index < iLinks.size(); ++index)
			if (const auto found = places.find(iLinks[index].id); found != places.end())
				states[index] = m_states[found->second];
		m_states = std::move(states);
		m_turns.assign(iLinks.size(), {0.f, 0.f, 0.f});
		m_bends.assign(iLinks.size(), {});
	}
	m_links.assign(iLinks.begin(), iLinks.end());
}

void AssemblyFlex::setLoad(const size_t iIndex, const math::vec3& iForce, const math::vec3& iTorque) {
	if (iIndex == 0 || iIndex >= m_states.size())
		return;
	m_states[iIndex].force = iForce;
	m_states[iIndex].torque = iTorque;
}

void AssemblyFlex::clearLoads() {
	for (auto& state: m_states) {
		state.force = {0.f, 0.f, 0.f};
		state.torque = {0.f, 0.f, 0.f};
	}
}

auto AssemblyFlex::step(const FlexSettings& iSettings, const double iSeconds) -> bool {
	const SpringStep spring = springOver(std::max(iSeconds, 0.0));
	const float limit = math::radians(std::max(iSettings.maxBend, 0.f));
	const float compliance = math::radians(std::max(iSettings.flexibility, 0.f)) * 1e-3f;
	bool moved = false;
	m_reach = 0.f;
	for (size_t index = 1; index < m_links.size(); ++index) {
		const auto& link = m_links[index];
		const auto& parent = m_links[link.parent];
		auto& state = m_states[index];
		const math::vec3 arm = (link.place - parent.place) * 0.5f;
		const float size = thicknessOf(link, parent);
		// The part gives way against what holds it: the torque of its parent, taken at the hinge.
		math::vec3 target = limited((state.torque + (arm ^ state.force)) * (-compliance / (size * size * size)), limit);
		if (target.norm() < g_deadBand)
			target = {0.f, 0.f, 0.f};
		if ((target - state.target).norm() >= g_deadBand || target.norm() < g_deadBand)
			state.target = target;
		if (iSeconds > 0.0)
			moved = swingToward(spring, state.target, state.angle, state.speed) || moved;
		const auto& above = m_bends[link.parent];
		m_turns[index] = limited(m_turns[link.parent] + state.angle, limit);
		if (m_turns[index] == m_turns[link.parent]) {
			m_bends[index] = above;
		} else {
			const math::quat held{above.rotation.w(), above.rotation.x(), above.rotation.y(), above.rotation.z()};
			const math::quat turned = toQuaternion(m_turns[index]);
			const math::vec3 hinge = parent.place + arm;
			const math::vec3 offset = math::rotate(held, hinge) - math::rotate(turned, hinge);
			m_bends[index] = {.rotation = {turned.x(), turned.y(), turned.z(), turned.w()},
							  .offset = {above.offset.x() + offset.x(), above.offset.y() + offset.y(),
										 above.offset.z() + offset.z(), 0.f}};
		}
		const auto& bend = m_bends[index];
		const math::quat rotation{bend.rotation.w(), bend.rotation.x(), bend.rotation.y(), bend.rotation.z()};
		const math::vec3 shift = math::rotate(rotation, link.place) - link.place +
								 math::vec3{bend.offset.x(), bend.offset.y(), bend.offset.z()};
		m_reach = std::max(m_reach, shift.norm() + m_turns[index].norm() * link.radius);
	}
	return moved;
}

}// namespace owl::scene::render
