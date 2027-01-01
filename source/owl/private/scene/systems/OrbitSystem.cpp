/**
 * @file OrbitSystem.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "EngineSystems.h"

#include "math/Orbit.h"
#include "physics/PhysicCommand.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/GravitySource.h"
#include "scene/component/ID.h"
#include "scene/component/Orbit.h"
#include "scene/component/Spin.h"
#include "scene/component/Subspace.h"
#include "scene/component/Transform.h"
#include "scene/component/WorldPosition.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <ranges>
#include <unordered_map>
#include <vector>

namespace owl::scene::systems {

namespace {

// Deeper chains of parents are cut: a moon of a moon of a planet of a star is four.
constexpr uint32_t g_MaxOrbitDepth = 16;
constexpr double g_RadiansToDegrees = 180.0 / std::numbers::pi;

struct OrbitEntry {
	Entity entity;
	uint32_t depth = 0;
	uint64_t uuid = 0;
};

// Gravitational parameter of the source of an orbited entity; 0 without an enabled central field.
auto parameterOf(const Entity& iParent) -> double {
	if (!iParent.hasComponent<component::GravitySource>())
		return 0.0;
	const auto& source = iParent.getComponent<component::GravitySource>();
	if (!source.enabled || source.type == component::GravitySource::Type::Uniform)
		return 0.0;
	return source.getGravitationalParameter();
}

// Turns the spinning entities by the tick and writes their rotation.
void tickSpins(Scene& ioScene, const double iSeconds, const uint32_t iSubspace) {
	const bool split = ioScene.usesSubspaces();
	for (const auto [handle, spin, transform]: ioScene.view<component::Spin, component::Transform>().each()) {
		if (!spin.enabled || (split && ioScene.getSubspaceOf(Entity{handle, &ioScene}) != iSubspace))
			continue;
		const double turn = iSeconds / spin.period * 360.0;
		spin.m_previousAngle = spin.angle;
		// The angle stays within one turn: its double keeps the same precision on every day.
		spin.angle = std::fmod(spin.angle + turn, 360.0);
		spin.m_angle = spin.angle;
		spin.m_ticked = true;
		transform.transform.rotation() = spin.getEulerAngles();
	}
}

// Carries the rails orbits with a burning engine to the last step of their burn before the present time.
void tickRailsThrust(Scene& ioScene) {
	for (auto& record: ioScene.getRailsOrbits() | std::views::values) {
		if (!record.isThrusting())
			continue;
		if (const Entity reference = ioScene.findEntityByUUID(record.reference); reference)
			record.advanceThrust(parameterOf(reference), ioScene.getRailsTime());
	}
}

}// namespace

void advanceEntityOrbit(Scene& ioScene, const Entity& iTarget, const double iSeconds) {
	Entity iEntity = iTarget;
	if (!iEntity.hasComponent<component::Orbit>())
		return;
	auto& orbit = iEntity.getComponent<component::Orbit>();
	const Entity parent = ioScene.findEntityByUUID(orbit.parent);
	const double mu = parent ? parameterOf(parent) : 0.0;
	if (!orbit.enabled || mu <= 0.0)
		return;
	auto elements = math::advanceOrbit(orbit.getElements(), mu, iSeconds);
	orbit.meanAnomaly = elements.meanAnomaly * g_RadiansToDegrees;
	if (!orbit.m_placed)
		return;
	const math::vec3d parentPosition = ioScene.getEntityWorldPosition(parent);
	const math::vec3d parentVelocity = parent.hasComponent<component::Orbit>()
											   ? parent.getComponent<component::Orbit>().m_velocity
											   : math::vec3d{0.0, 0.0, 0.0};
	const auto state = math::toOrbitState(elements, mu);
	orbit.m_velocity = parentVelocity + state.velocity;
	orbit.m_position = parentPosition + state.position;
	orbit.m_previousPosition = orbit.m_position;
	orbit.m_previousVelocity = orbit.m_velocity;
	if (!iEntity.hasComponent<component::WorldPosition>())
		iEntity.addComponent<component::WorldPosition>();
	iEntity.getComponent<component::WorldPosition>().position = orbit.m_position;
	ioScene.syncWorldPositions();
}

void tickOrbits(Scene& ioScene, const SystemContext& iContext) {
	const uint32_t subspace = iContext.subspace;
	const bool split = ioScene.usesSubspaces();
	// The duration of the tick, warped or not, in double: each subspace has its own rails factor.
	const double seconds = ioScene.getSimulationClock().getStepSeconds() * ioScene.getSubspaceRailsFactor(subspace);
	if (subspace == 0) {
		ioScene.setRailsTime(ioScene.getRailsTime() + seconds);
		tickRailsThrust(ioScene);
	}
	tickSpins(ioScene, seconds, subspace);
	std::vector<OrbitEntry> entries;
	std::unordered_map<uint64_t, uint64_t> parents;
	for (const auto [handle, orbit, id]: ioScene.view<component::Orbit, component::ID>().each()) {
		if (!orbit.enabled || orbit.parent == core::UUID{0} ||
			(split && ioScene.getSubspaceOf(Entity{handle, &ioScene}) != subspace))
			continue;
		entries.push_back({.entity = Entity{handle, &ioScene}, .depth = 0, .uuid = static_cast<uint64_t>(id.id)});
		parents[static_cast<uint64_t>(id.id)] = static_cast<uint64_t>(orbit.parent);
	}
	if (entries.empty())
		return;
	// Parents first: an entity is as deep as its chain of orbiting parents.
	for (auto& entry: entries) {
		uint64_t current = entry.uuid;
		while (entry.depth < g_MaxOrbitDepth) {
			const auto found = parents.find(current);
			if (found == parents.end())
				break;
			current = found->second;
			++entry.depth;
		}
	}
	std::ranges::sort(entries, [](const OrbitEntry& iA, const OrbitEntry& iB) -> bool {
		return iA.depth != iB.depth ? iA.depth < iB.depth : iA.uuid < iB.uuid;
	});
	for (auto& entry: entries) {
		auto& orbit = entry.entity.getComponent<component::Orbit>();
		const Entity parent = ioScene.findEntityByUUID(orbit.parent);
		const double mu = parent ? parameterOf(parent) : 0.0;
		if (mu <= 0.0)
			continue;
		const math::vec3d parentPosition = ioScene.getEntityWorldPosition(parent);
		const math::vec3d parentVelocity = parent.hasComponent<component::Orbit>()
												   ? parent.getComponent<component::Orbit>().m_velocity
												   : math::vec3d{0.0, 0.0, 0.0};
		if (orbit.m_placed) {
			orbit.m_previousPosition = ioScene.getEntityWorldPosition(entry.entity);
			orbit.m_previousVelocity = orbit.m_velocity;
		}
		auto elements = orbit.getElements();
		if (!orbit.m_placed) {
			// The authored anomaly is where the tick starts.
			const auto start = math::toOrbitState(elements, mu);
			orbit.m_previousPosition = parentPosition + start.position;
			orbit.m_previousVelocity = parentVelocity + start.velocity;
			orbit.m_placed = true;
		}
		elements = math::advanceOrbit(elements, mu, seconds);
		orbit.meanAnomaly = elements.meanAnomaly * g_RadiansToDegrees;
		const auto state = math::toOrbitState(elements, mu);
		orbit.m_velocity = parentVelocity + state.velocity;
		if (!entry.entity.hasComponent<component::WorldPosition>())
			entry.entity.addComponent<component::WorldPosition>();
		orbit.m_position = parentPosition + state.position;
		entry.entity.getComponent<component::WorldPosition>().position = orbit.m_position;
	}
	ioScene.syncWorldPositions();
}

void restoreOrbitPoses(Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) {
	bool moved = false;
	for (const auto [handle, orbit, world]: ioScene.view<component::Orbit, component::WorldPosition>().each()) {
		if (!orbit.enabled || !orbit.m_placed)
			continue;
		world.position = orbit.m_position;
		moved = true;
	}
	for (const auto [handle, spin, transform]: ioScene.view<component::Spin, component::Transform>().each()) {
		if (!spin.enabled || !spin.m_ticked)
			continue;
		spin.angle = spin.m_angle;
		transform.transform.rotation() = spin.getEulerAngles();
	}
	if (moved)
		ioScene.syncWorldPositions();
}

void blendOrbitPoses(Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) {
	const auto alpha = static_cast<double>(physics::PhysicCommand::getInterpolationAlpha(ioScene));
	if (alpha >= 1.0)
		return;
	bool moved = false;
	for (const auto [handle, orbit, world]: ioScene.view<component::Orbit, component::WorldPosition>().each()) {
		if (!orbit.enabled || !orbit.m_placed)
			continue;
		world.position = orbit.m_previousPosition + (orbit.m_position - orbit.m_previousPosition) * alpha;
		moved = true;
	}
	for (const auto [handle, spin, transform]: ioScene.view<component::Spin, component::Transform>().each()) {
		if (!spin.enabled || !spin.m_ticked)
			continue;
		double turn = spin.m_angle - spin.m_previousAngle;
		if (turn > 180.0)
			turn -= 360.0;
		else if (turn < -180.0)
			turn += 360.0;
		spin.angle = spin.m_previousAngle + turn * alpha;
		transform.transform.rotation() = spin.getEulerAngles();
	}
	if (moved)
		ioScene.syncWorldPositions();
}

}// namespace owl::scene::systems
