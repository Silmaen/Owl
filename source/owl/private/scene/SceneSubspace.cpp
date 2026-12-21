/**
 * @file SceneSubspace.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/Entity.h"
#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/component/Subspace.h"
#include "systems/EngineSystems.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <ranges>
#include <vector>

namespace owl::scene {

namespace {

// Highest rate of a subspace: its ticks of a frame stay within the bound of the clock.
constexpr double g_MaxSubspaceRate = 64.0;

}// namespace

void Scene::setSubspaceRate(const uint32_t iSubspace, const double iRate) {
	if (iSubspace == 0 || iSubspace > component::Subspace::maxId || !std::isfinite(iRate))
		return;
	m_subspaceRates[iSubspace] = std::clamp(iRate, 0.0, g_MaxSubspaceRate);
}

auto Scene::getSubspaceRate(const uint32_t iSubspace) const -> double {
	const auto found = m_subspaceRates.find(iSubspace);
	return found != m_subspaceRates.end() ? found->second : 1.0;
}

auto Scene::removeSubspaceRate(const uint32_t iSubspace) -> bool { return m_subspaceRates.erase(iSubspace) > 0; }

auto Scene::getSubspaceClock(const uint32_t iSubspace) -> SimulationClock& {
	if (iSubspace == 0)
		return m_simulationClock;
	const auto [found, created] = m_subspaceClocks.try_emplace(iSubspace);
	if (created)
		found->second.setSettings(m_simulationClock.getSettings());
	return found->second;
}

auto Scene::findSubspaceClock(const uint32_t iSubspace) const -> const SimulationClock* {
	if (iSubspace == 0)
		return &m_simulationClock;
	const auto found = m_subspaceClocks.find(iSubspace);
	return found != m_subspaceClocks.end() ? &found->second : nullptr;
}

auto Scene::getSubspaceIds() const -> std::vector<uint32_t> {
	std::vector<uint32_t> ids;
	ids.reserve(m_subspaceClocks.size());
	for (const auto id: m_subspaceClocks | std::views::keys) ids.push_back(id);
	return ids;
}

auto Scene::usesSubspaces() const -> bool {
	return !m_subspaceRates.empty() || !m_subspaceClocks.empty() ||
		   !RegistryAccess::get(*this).view<component::Subspace>().empty();
}

auto Scene::getSubspaceOf(const Entity& iEntity) const -> uint32_t {
	return iEntity.hasComponent<component::Subspace>() ? iEntity.getComponent<component::Subspace>().id : 0;
}

auto Scene::beginSubspaceTransit(const uint32_t iSubspace, const uint32_t iPlayer) -> size_t {
	size_t moved = 0;
	for (auto&& [handle, subspace]: m_registry.view<component::Subspace>().each()) {
		if (subspace.id != iSubspace || subspace.player != iPlayer)
			continue;
		subspace.id = component::Subspace::transit;
		++moved;
	}
	return moved;
}

auto Scene::endSubspaceTransit(const uint32_t iPlayer, const uint32_t iSubspace, const double iSeconds) -> size_t {
	std::vector<Entity> arriving;
	for (auto&& [handle, subspace]: m_registry.view<component::Subspace>().each())
		if (subspace.id == component::Subspace::transit && subspace.player == iPlayer)
			arriving.emplace_back(handle, this);
	for (const auto& entity: arriving) {
		systems::advanceEntityOrbit(*this, entity, iSeconds);
		entity.getComponent<component::Subspace>().id = iSubspace;
	}
	return arriving.size();
}

void Scene::advanceSubspaces(const core::Timestep& iFrameStep) {
	if (m_subspaceRates.empty() && m_subspaceClocks.empty() && m_registry.view<component::Subspace>().empty())
		return;
	for (const auto rate: m_subspaceRates | std::views::keys) std::ignore = getSubspaceClock(rate);
	for (const auto&& [handle, subspace]: m_registry.view<component::Subspace>().each())
		if (subspace.id > 0 && subspace.id <= component::Subspace::maxId)
			std::ignore = getSubspaceClock(subspace.id);
	core::Timestep scaled = iFrameStep;
	for (auto& [id, clock]: m_subspaceClocks) {
		scaled = iFrameStep;
		scaled.forceUpdate(std::chrono::duration_cast<core::Timestep::duration>(
				std::chrono::duration<double>(static_cast<double>(iFrameStep.getSeconds()) * getSubspaceRate(id))));
		clock.advance(scaled);
	}
}

void Scene::runSubspaceTicks(const SystemContext& iFrame, const bool iFreshInput) {
	bool any = false;
	for (const auto& clock: m_subspaceClocks | std::views::values) any = any || clock.getFrameTickCount() > 0;
	if (!any)
		return;
	if (iFreshInput) {
		m_tickInput.advance(m_inputSampler.take());
		m_tickActions.update(getActionMap(), m_tickInput);
	}
	m_inTick = true;
	bool fresh = iFreshInput;
	for (auto& [id, clock]: m_subspaceClocks) {
		const uint32_t count = clock.getFrameTickCount();
		if (count == 0)
			continue;
		m_tickContext.timeStep = clock.getStepTimestep();
		m_tickContext.render = iFrame.render;
		m_tickContext.tickCount = count;
		m_tickContext.alpha = clock.getAlpha();
		m_tickContext.subspace = id;
		const uint64_t firstTick = clock.getTotalTickCount() - count;
		for (uint32_t index = 0; index < count; ++index) {
			m_tickContext.tickIndex = index;
			if (m_networkHook != nullptr)
				m_networkHook->onSubspaceTick(*this, id, firstTick + index, fresh);
			fresh = false;
			for (const auto phase:
				 {SystemPhase::Scripts, SystemPhase::PrePhysics, SystemPhase::Physics, SystemPhase::PostPhysics})
				m_systems.runTick(phase, *this, m_tickContext);
		}
	}
	m_tickContext.subspace = 0;
	m_inTick = false;
}

}// namespace owl::scene
