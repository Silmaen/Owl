/**
 * @file Residency.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstdint>
#include <unordered_map>

namespace owl::renderer {

/**
 * @brief
 *  When a heavy streamed resource (the maps and caches of a planet) is released to what its far drawing needs, and
 *  when it comes back.
 *
 * A resource reports each frame the size it covers on the screen of every view that draws it. Under `farPixels` for
 * every view during `farSeconds` (or not drawn at all), it is released; above `farPixels × nearFactor` it comes back,
 * at most `loadsPerUpdate` a frame, the largest first. Over `budgetBytes`, the resources least recently seen above
 * `farPixels` are released first, those above the near size never.
 */
struct OWL_API ResidencyPolicy {
	/// Size on screen, in pixels, under which a resource is far for a view; 0 releases nothing by its size.
	float farPixels = 0.f;
	/// Factor of `farPixels` above which a far resource comes back (the hysteresis).
	float nearFactor = 1.5f;
	/// Seconds a resource stays under `farPixels` for every view before it is released.
	double farSeconds = 3.0;
	/// Bytes the resources may hold together; 0 for no budget.
	uint64_t budgetBytes = 0;
	/// Resources brought back in one update at most.
	uint32_t loadsPerUpdate = 1;

	/**
	 * @brief
	 *  Whether resources may be released.
	 * @return True with a far size or a budget.
	 */
	[[nodiscard]] auto isEnabled() const -> bool { return farPixels > 0.f || budgetBytes > 0; }

	/**
	 * @brief
	 *  Size above which a far resource comes back, and which protects a resource from the budget.
	 * @return The size, in pixels.
	 */
	[[nodiscard]] auto getNearPixels() const -> float;

	/**
	 * @brief
	 *  Compare two policies.
	 * @param[in] iOther The other policy.
	 * @return True when every field is equal.
	 */
	auto operator==(const ResidencyPolicy& iOther) const -> bool = default;
};

/**
 * @brief
 *  What a resource keeps.
 */
enum struct Residency : uint8_t {
	Full,///< Everything, as without a policy.
	Far///< What its far drawing needs.
};

/**
 * @brief
 *  Counters of the resources of a residency manager.
 */
struct OWL_API ResidencyStats {
	/// Resources known.
	uint32_t resources = 0;
	/// Resources kept whole.
	uint32_t full = 0;
	/// Resources released to their far share.
	uint32_t far = 0;
	/// Bytes the resources hold.
	uint64_t residentBytes = 0;
	/// Bytes the far resources gave back (their full share minus their far one).
	uint64_t releasedBytes = 0;
	/// Releases since the manager was made.
	uint64_t releases = 0;
	/// Returns to the full share since the manager was made.
	uint64_t restores = 0;
};

/**
 * @brief
 *  Bytes a planet holds.
 */
struct OWL_API PlanetMemory {
	/// Relief map, on the GPU.
	uint64_t relief = 0;
	/// Chunk meshes (on the GPU once drawn, on the CPU on the Null backend).
	uint64_t chunks = 0;
	/// Layer atlases, on the GPU.
	uint64_t atlases = 0;
	/// Height map, on the CPU, kept far too: the ground queries and the collision read it.
	uint64_t heights = 0;
	/// Scattered objects placed, on the CPU.
	uint64_t scatter = 0;
	/// Whether the planet keeps only what its far drawing needs.
	bool far = false;

	/**
	 * @brief
	 *  Every byte.
	 * @return The sum.
	 */
	[[nodiscard]] auto total() const -> uint64_t { return relief + chunks + atlases + heights + scatter; }
};

/**
 * @brief
 *  Residency of the heavy streamed resources of a scene (`ResidencyPolicy`): each reports its size on screen and its
 *  bytes, the manager decides which ones are released.
 *
 * A resource is keyed by an id its owner chooses (the entity of a planet); one not reported for
 * `g_forgetSeconds` is forgotten. Any heavy resource with a far stand-in (voxel chunk meshes, mesh levels of detail)
 * can report to the same manager to share its budget.
 */
class OWL_API ResidencyManager {
public:
	/// Key of a resource.
	using Id = uint64_t;
	/// Seconds without a report after which a resource is forgotten.
	static constexpr double g_forgetSeconds = 30.0;

	/**
	 * @brief
	 *  Set the policy the next reports and updates follow; a disabled policy brings every resource back at once.
	 * @param[in] iPolicy The policy.
	 */
	void setPolicy(const ResidencyPolicy& iPolicy);

	/**
	 * @brief
	 *  Get the policy.
	 * @return The policy.
	 */
	[[nodiscard]] auto getPolicy() const -> const ResidencyPolicy& { return m_policy; }

	/**
	 * @brief
	 *  Report a resource drawn by a view this frame; a resource first seen under the far size starts far.
	 * @param[in] iId The resource.
	 * @param[in] iScreenPixels Size it covers on the screen of the view, in pixels.
	 * @param[in] iNow Time of the frame, in seconds.
	 */
	void report(Id iId, float iScreenPixels, double iNow);

	/**
	 * @brief
	 *  Give the bytes a resource holds whole and released.
	 * @param[in] iId The resource.
	 * @param[in] iFullBytes Bytes it holds whole.
	 * @param[in] iFarBytes Bytes it holds released.
	 */
	void setBytes(Id iId, uint64_t iFullBytes, uint64_t iFarBytes);

	/**
	 * @brief
	 *  Decide the residencies at the end of a frame: release, bring back within the per-update budget, keep within
	 *  the memory budget; the sizes reported are then cleared.
	 * @param[in] iNow Time of the frame, in seconds.
	 */
	void update(double iNow);

	/**
	 * @brief
	 *  What a resource keeps.
	 * @param[in] iId The resource.
	 * @return Its residency, `Full` for an unknown one.
	 */
	[[nodiscard]] auto getResidency(Id iId) const -> Residency;

	/**
	 * @brief
	 *  Forget a resource (its owner is gone).
	 * @param[in] iId The resource.
	 */
	void forget(Id iId) { m_entries.erase(iId); }

	/**
	 * @brief
	 *  Get the counters.
	 * @return The counters of the resources known.
	 */
	[[nodiscard]] auto getStats() const -> ResidencyStats;

private:
	/// What the manager knows of a resource.
	struct Entry {
		/// What it keeps.
		Residency residency = Residency::Full;
		/// Largest size reported this frame, in pixels.
		float pixels = 0.f;
		/// Last time it covered the far size or more.
		double lastAbove = 0.0;
		/// Last time it was reported.
		double lastReport = 0.0;
		/// Bytes whole.
		uint64_t fullBytes = 0;
		/// Bytes released.
		uint64_t farBytes = 0;
	};
	/// The resources.
	std::unordered_map<Id, Entry> m_entries;
	/// The policy.
	ResidencyPolicy m_policy;
	/// Releases so far.
	uint64_t m_releases = 0;
	/// Returns so far.
	uint64_t m_restores = 0;
};

}// namespace owl::renderer
