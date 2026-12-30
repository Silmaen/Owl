/**
 * @file Residency.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/Residency.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace owl::renderer {

namespace {
// Size protecting a resource from the memory budget when no far size is set.
constexpr float g_budgetNearPixels = 16.f;

auto heldBytes(const uint64_t iFull, const uint64_t iFar, const Residency iResidency) -> uint64_t {
	return iResidency == Residency::Full ? iFull : std::min(iFar, iFull);
}
}// namespace

auto ResidencyPolicy::getNearPixels() const -> float {
	return farPixels > 0.f ? farPixels * std::max(nearFactor, 1.f) : g_budgetNearPixels;
}

void ResidencyManager::setPolicy(const ResidencyPolicy& iPolicy) {
	m_policy = iPolicy;
	if (m_policy.isEnabled())
		return;
	for (auto& [id, entry]: m_entries) {
		if (entry.residency == Residency::Far)
			++m_restores;
		entry.residency = Residency::Full;
	}
}

void ResidencyManager::report(const Id iId, const float iScreenPixels, const double iNow) {
	const auto [found, created] = m_entries.try_emplace(iId);
	auto& entry = found->second;
	if (created) {
		entry.lastAbove = iNow;
		// A body first seen tiny never loads what it does not show.
		if (m_policy.farPixels > 0.f && iScreenPixels < m_policy.farPixels) {
			entry.residency = Residency::Far;
			++m_releases;
		}
	}
	entry.pixels = std::max(entry.pixels, iScreenPixels);
	entry.lastReport = iNow;
}

void ResidencyManager::setBytes(const Id iId, const uint64_t iFullBytes, const uint64_t iFarBytes) {
	if (const auto found = m_entries.find(iId); found != m_entries.end()) {
		found->second.fullBytes = iFullBytes;
		found->second.farBytes = iFarBytes;
	}
}

void ResidencyManager::update(const double iNow) {
	std::erase_if(m_entries,
				  [iNow](const auto& iEntry) -> bool { return iNow - iEntry.second.lastReport > g_forgetSeconds; });
	if (!m_policy.isEnabled()) {
		for (auto& [id, entry]: m_entries) entry.pixels = 0.f;
		return;
	}
	const float nearPixels = m_policy.getNearPixels();
	std::vector<std::pair<float, Entry*>> returning;
	for (auto& [id, entry]: m_entries) {
		if (m_policy.farPixels <= 0.f || entry.pixels >= m_policy.farPixels)
			entry.lastAbove = iNow;
		if (entry.residency == Residency::Full) {
			if (m_policy.farPixels > 0.f && iNow - entry.lastAbove >= m_policy.farSeconds) {
				entry.residency = Residency::Far;
				++m_releases;
			}
		} else if (entry.pixels >= nearPixels) {
			returning.emplace_back(entry.pixels, &entry);
		}
	}
	// The largest on screen come back first, a few a frame.
	std::ranges::sort(returning, [](const auto& iA, const auto& iB) -> bool { return iA.first > iB.first; });
	for (size_t index = 0; index < std::min<size_t>(returning.size(), m_policy.loadsPerUpdate); ++index) {
		returning[index].second->residency = Residency::Full;
		++m_restores;
	}
	if (m_policy.budgetBytes > 0) {
		uint64_t held = 0;
		for (const auto& [id, entry]: m_entries) held += heldBytes(entry.fullBytes, entry.farBytes, entry.residency);
		// Over the budget, the least recently seen of those not near give their share back.
		while (held > m_policy.budgetBytes) {
			Entry* oldest = nullptr;
			for (auto& [id, entry]: m_entries) {
				if (entry.residency != Residency::Full || entry.pixels >= nearPixels ||
					entry.fullBytes <= entry.farBytes)
					continue;
				if (oldest == nullptr || entry.lastAbove < oldest->lastAbove)
					oldest = &entry;
			}
			if (oldest == nullptr)
				break;
			oldest->residency = Residency::Far;
			++m_releases;
			held -= oldest->fullBytes - oldest->farBytes;
		}
	}
	for (auto& [id, entry]: m_entries) entry.pixels = 0.f;
}

auto ResidencyManager::getResidency(const Id iId) const -> Residency {
	const auto found = m_entries.find(iId);
	return found != m_entries.end() ? found->second.residency : Residency::Full;
}

auto ResidencyManager::getStats() const -> ResidencyStats {
	ResidencyStats stats{.releases = m_releases, .restores = m_restores};
	for (const auto& [id, entry]: m_entries) {
		++stats.resources;
		++(entry.residency == Residency::Full ? stats.full : stats.far);
		stats.residentBytes += heldBytes(entry.fullBytes, entry.farBytes, entry.residency);
		if (entry.residency == Residency::Far && entry.fullBytes > entry.farBytes)
			stats.releasedBytes += entry.fullBytes - entry.farBytes;
	}
	return stats;
}

}// namespace owl::renderer
