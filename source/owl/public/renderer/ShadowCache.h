/**
 * @file ShadowCache.h
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ShadowCascades.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "math/box.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer {

/**
 * @brief
 *  When a shadow map drawn in an earlier frame is drawn again.
 *
 * A far cascade of a directional light, or the map of a spot or point light, is kept while its light, its fit and the
 * casters it covers stay; it is drawn again when it is older than `refreshFrames`, at most `refreshBudget` maps a
 * frame for their age so the redraws spread over the frames. The first cascade is drawn every frame.
 */
struct OWL_API ShadowCachePolicy {
	/// Frames a kept map lives before it is drawn again; 1 or less draws every map every frame (no cache).
	uint32_t refreshFrames = 1;
	/// Angle the direction of a light may turn before its kept maps are drawn again, in radians.
	float maxLightTurn = 0.005f;
	/// Share the far cascades grow by, so a kept one still covers the slice of a camera that moved a little.
	float coverageMargin = 0.1f;
	/// Maps drawn again for their age in one frame at most, per view.
	uint32_t refreshBudget = 1;
	/// Texels of a map its casters may drift, added over the frames it is kept, before it is drawn again.
	float maxDriftTexels = 0.5f;

	/**
	 * @brief
	 *  Whether maps are kept from frame to frame.
	 * @return True when `refreshFrames` is above 1.
	 */
	[[nodiscard]] auto isEnabled() const -> bool { return refreshFrames > 1; }
};

/**
 * @brief
 *  Why a shadow map is drawn in a frame, or `Kept` when the map of an earlier frame stands.
 */
enum struct ShadowRedraw : uint8_t {
	Kept,///< The kept map stands.
	EveryFrame,///< Drawn every frame (the first cascade, or no cache).
	Missing,///< No map was kept yet.
	Settings,///< Its size, its cascade count or its light changed.
	LightTurned,///< The light direction turned more than `maxLightTurn`.
	FitMoved,///< The kept map no longer covers the slice of the camera.
	CastersChanged,///< A caster it covers moved, appeared or went away.
	Expired///< Older than `refreshFrames`.
};

/// Number of values of `ShadowRedraw`.
constexpr size_t g_shadowRedrawCount = 8;

/**
 * @brief
 *  Get the name of a reason to draw a shadow map, as the scripts and the Stats panel show it.
 * @param[in] iRedraw The reason.
 * @return The name, in snake case.
 */
[[nodiscard]] OWL_API auto getShadowRedrawName(ShadowRedraw iRedraw) -> const char*;

/**
 * @brief
 *  A rigid frame in the world, in double.
 */
struct OWL_API ShadowPose {
	/// Its origin in the world.
	math::vec3d centre{0.0, 0.0, 0.0};
	/// World direction of its X axis.
	math::vec3d axisX{1.0, 0.0, 0.0};
	/// World direction of its Y axis.
	math::vec3d axisY{0.0, 1.0, 0.0};
	/// World direction of its Z axis.
	math::vec3d axisZ{0.0, 0.0, 1.0};

	/**
	 * @brief
	 *  A world point seen in the frame.
	 * @param[in] iPoint The world point.
	 * @return The point in the frame.
	 */
	[[nodiscard]] auto toLocal(const math::vec3d& iPoint) const -> math::vec3d;

	/**
	 * @brief
	 *  A point of the frame seen in the world.
	 * @param[in] iPoint The point in the frame.
	 * @return The world point.
	 */
	[[nodiscard]] auto toWorld(const math::vec3d& iPoint) const -> math::vec3d;

	/**
	 * @brief
	 *  Where a world point fixed in this frame lies once the frame moved.
	 * @param[in] iLater The frame later.
	 * @param[in] iPoint The world point, with the frame here.
	 * @return The world point, with the frame there.
	 */
	[[nodiscard]] auto carry(const ShadowPose& iLater, const math::vec3d& iPoint) const -> math::vec3d;

	/**
	 * @brief
	 *  Turn a world direction as this frame turns.
	 * @param[in] iLater The frame later.
	 * @param[in] iDirection The world direction, with the frame here.
	 * @return The world direction, with the frame there.
	 */
	[[nodiscard]] auto carryDirection(const ShadowPose& iLater, const math::vec3d& iDirection) const -> math::vec3d;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Compare two frames.
	 * @param[in] iOther The other frame.
	 * @return True when they are the same.
	 */
	auto operator==(const ShadowPose& iOther) const -> bool = default;
	OWL_DIAG_POP
};

/**
 * @brief
 *  A caster moving as one rigid body outside the boxes of the changes: the ground and the objects of a planet, a voxel
 *  world.
 */
struct ShadowBody {
	/// Key of the body, the same from frame to frame.
	uint64_t id = 0;
	/// Its frame this frame.
	ShadowPose pose{};
	/// Radius of the sphere about its origin that holds it.
	double radius = 0.0;
};

/**
 * @brief
 *  The frame the kept cascades ride: the world, a planet that turns under the eye, a craft in orbit.
 */
struct ShadowAnchor {
	/// Key of the frame, 0 for the world.
	uint64_t id = 0;
	/// The frame this frame.
	ShadowPose pose{};
};

/**
 * @brief
 *  How far a rigid body drifted, inside a sphere, from the frame a map rides since the map was drawn.
 * @param[in] iBodyDrawn The body when the map was drawn.
 * @param[in] iBodyNow The body now.
 * @param[in] iAnchorDrawn The frame the map rides when it was drawn.
 * @param[in] iAnchorNow The frame the map rides now.
 * @param[in] iCentre World centre of the sphere when the map was drawn.
 * @param[in] iRadius Radius of the sphere.
 * @return The largest drift found at its centre and about it, in metres.
 */
[[nodiscard]] OWL_API auto measureBodyDrift(const ShadowPose& iBodyDrawn, const ShadowPose& iBodyNow,
											const ShadowPose& iAnchorDrawn, const ShadowPose& iAnchorNow,
											const math::vec3d& iCentre, double iRadius) -> double;

/**
 * @brief
 *  A caster that changed in a frame: the box of its old and new places, and how far it moved.
 */
struct ShadowChange {
	/// World box holding the old and the new places, relative to `ShadowChanges::boxOrigin`.
	math::box3f box;
	/// Drift from the anchor this frame (`measureShadowMove`), or -1 when it appeared, went away or changed in place.
	float shift = -1.f;
};

/**
 * @brief
 *  A caster of the spatial index that changed in a frame: its world matrices before and after.
 */
struct ShadowMove {
	/// Its world matrix at the last frame.
	math::mat4 before = math::identity<float, 4>();
	/// Its world matrix this frame.
	math::mat4 after = math::identity<float, 4>();
	/// Its box in its own space.
	math::box3f local;
	/// Whether only its matrix changed; false when it appeared, went away or changed in place.
	bool moved = false;
};

/**
 * @brief
 *  The box a moved caster sweeps in a map, and how far its corners drifted at most from the frame the map rides.
 * @param[in] iMove The caster.
 * @param[in] iBeforeOrigin Origin `ShadowMove::before` is relative to.
 * @param[in] iAfterOrigin Origin `ShadowMove::after` is relative to.
 * @param[in] iAnchorBefore The frame the map rides, at the last frame.
 * @param[in] iAnchorAfter The frame the map rides, this frame.
 * @return The change, its box relative to `iAfterOrigin`.
 */
[[nodiscard]] OWL_API auto measureShadowMove(const ShadowMove& iMove, const math::vec3d& iBeforeOrigin,
											 const math::vec3d& iAfterOrigin, const ShadowPose& iAnchorBefore,
											 const ShadowPose& iAnchorAfter) -> ShadowChange;

/**
 * @brief
 *  The casters that changed since the last frame drawn: boxes, or a change no box tells.
 *
 * The drifts of the casters a kept map covers add up from frame to frame, and a rigid body is compared to where it was
 * when the map was drawn: past `ShadowCachePolicy::maxDriftTexels` the map is drawn again.
 */
struct ShadowChanges {
	/// The casters moved, added or removed.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::span<const ShadowChange> boxes{};
	/// Origin the boxes are relative to (the floating origin of the scene).
	math::vec3d boxOrigin{0.0, 0.0, 0.0};
	/// The rigid bodies that cast this frame.
	// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
	std::span<const ShadowBody> bodies{};
	/// The frame the cascades ride this frame (the maps of local lights stay in the world).
	ShadowAnchor anchor{};
	/// A caster changed where no box tells (animated particles or volumes, voxel meshes): every kept map is stale.
	bool everything = false;
};

/**
 * @brief
 *  Shadow maps drawn and kept in a frame.
 */
struct OWL_API ShadowCacheStats {
	/// Cascades of directional lights drawn.
	uint32_t cascadesDrawn = 0;
	/// Cascades of directional lights kept from an earlier frame.
	uint32_t cascadesReused = 0;
	/// Spot maps and point cubes drawn.
	uint32_t localDrawn = 0;
	/// Spot maps and point cubes kept from an earlier frame.
	uint32_t localReused = 0;
	/// Maps of every kind by reason, indexed by `ShadowRedraw`.
	std::array<uint32_t, g_shadowRedrawCount> reasons{};

	/**
	 * @brief
	 *  Count a map of a cascade or of a local light.
	 * @param[in] iRedraw Why it is drawn, or `Kept`.
	 * @param[in] iLocal Whether it is the map of a spot or point light.
	 * @param[in] iCount Maps to count.
	 */
	void count(ShadowRedraw iRedraw, bool iLocal, uint32_t iCount = 1);

	/**
	 * @brief
	 *  Compare two counters.
	 * @param[in] iOther The other counters.
	 * @return True when every counter is equal.
	 */
	auto operator==(const ShadowCacheStats& iOther) const -> bool = default;
};

/**
 * @brief
 *  The largest drift of the changed casters that meet the volume a light camera draws.
 * @param[in] iViewProjection View-projection of the light camera, relative to `iOrigin`.
 * @param[in] iOrigin Origin the camera is relative to.
 * @param[in] iChanges The changes.
 * @return The drift, in metres: 0 when none meets it, infinite when one appeared, went away or changed in place.
 */
[[nodiscard]] OWL_API auto getShadowDrift(const math::mat4& iViewProjection, const math::vec3d& iOrigin,
										  const ShadowChanges& iChanges) -> float;

/**
 * @brief
 *  The cascades of one view kept from frame to frame: which ones a frame draws again, and the light cameras of the
 *  kept ones.
 */
class OWL_API ShadowCascadeCache {
public:
	/// Why each cascade is drawn this frame, `Kept` when its earlier map stands.
	using Decision = std::array<ShadowRedraw, g_maxShadowCascades>;

	/**
	 * @brief
	 *  Decide the cascades of a frame and keep the light cameras of those drawn.
	 * @param[in] iFresh The cascades fitted to the camera this frame (`computeShadowCascades`).
	 * @param[in] iLightDirection Direction the light travels.
	 * @param[in] iResolution Size of the maps, in texels.
	 * @param[in] iOrigin Origin the camera and the fresh cascades are relative to.
	 * @param[in] iChanges The casters changed since the last frame.
	 * @param[in] iPolicy When a kept map is drawn again.
	 * @return Why each of the first `iFresh.count` cascades is drawn, or `Kept`.
	 */
	auto update(const ShadowCascades& iFresh, const math::vec3& iLightDirection, uint32_t iResolution,
				const math::vec3d& iOrigin, const ShadowChanges& iChanges, const ShadowCachePolicy& iPolicy)
			-> Decision;

	/**
	 * @brief
	 *  The cascade a map of the last `update` was drawn with, carried by its anchor, its camera moved to another origin.
	 * @param[in] iIndex The cascade.
	 * @param[in] iOrigin Origin to express the camera in.
	 * @return The cascade.
	 */
	[[nodiscard]] auto getCascade(uint32_t iIndex, const math::vec3d& iOrigin) const -> ShadowCascade;

	/**
	 * @brief
	 *  Forget every kept cascade: the next update draws them all.
	 */
	void clear();

private:
	/// A cascade drawn in an earlier frame.
	struct Kept {
		/// The cascade it was drawn with.
		ShadowCascade cascade{};
		/// Origin the cascade is relative to.
		math::vec3d origin{0.0, 0.0, 0.0};
		/// Direction of the light it was drawn with.
		math::vec3 lightDirection{0.f, -1.f, 0.f};
		/// Size of its map.
		uint32_t resolution = 0;
		/// Frames since it was drawn.
		uint32_t age = 0;
		/// Drift of its casters since it was drawn, added up, in metres.
		float drift = 0.f;
		/// The rigid bodies when it was drawn.
		std::vector<ShadowBody> bodies;
		/// The frame it rides, when it was drawn.
		ShadowPose anchor{};
		/// Whether a map was drawn.
		bool valid = false;
	};

	/**
	 * @brief
	 *  A kept cascade where its anchor carried it.
	 * @param[in] iKept The cascade.
	 * @param[in] iOrigin Origin to express it in.
	 * @return The cascade.
	 */
	[[nodiscard]] auto place(const Kept& iKept, const math::vec3d& iOrigin) const -> ShadowCascade;

	/**
	 * @brief
	 *  Add the drift of the frame to a kept cascade, and compare the bodies to where they were when it was drawn.
	 * @param[in,out] ioKept The cascade.
	 * @param[in] iPlaced The cascade where its anchor carried it.
	 * @param[in] iOrigin Origin `iPlaced` is relative to.
	 * @param[in] iChanges The casters changed since the last frame.
	 * @param[in] iPolicy The drift allowed.
	 * @return True when the map no longer shows its casters within the drift allowed.
	 */
	[[nodiscard]] auto hasDrifted(Kept& ioKept, const ShadowCascade& iPlaced, const math::vec3d& iOrigin,
								  const ShadowChanges& iChanges, const ShadowCachePolicy& iPolicy) const -> bool;

	/// The kept cascades, nearest first.
	std::array<Kept, g_maxShadowCascades> m_kept{};
	/// The frame the cascades ride, at the last update.
	ShadowAnchor m_anchor{};
	/// Cascade count of the last update.
	uint32_t m_count = 0;
};

/**
 * @brief
 *  What a spot or point light map is drawn from.
 */
struct OWL_API LocalShadowView {
	/// World position of the light (with the origin of the view).
	math::vec3d position{0.0, 0.0, 0.0};
	/// Direction the light shines (spot).
	math::vec3 direction{0.f, 0.f, -1.f};
	/// Half angle of the outer cone (spot), in radians.
	float outerAngle = 0.f;
	/// Range of the light.
	float range = 10.f;
	/// Size of the map, or of a cube face, in texels.
	uint32_t resolution = 0;
	/// Whether the light casts through a cube.
	bool point = false;

	/**
	 * @brief
	 *  Whether two views draw the same map, within a millimetre and a thousandth of a radian.
	 * @param[in] iOther The other view.
	 * @return True when they match.
	 */
	[[nodiscard]] auto matches(const LocalShadowView& iOther) const -> bool;
};

/**
 * @brief
 *  The map of one spot or point light kept from frame to frame.
 */
class OWL_API LocalShadowCache {
public:
	/**
	 * @brief
	 *  Decide whether the light draws its map this frame.
	 * @param[in] iView What the map is drawn from this frame.
	 * @param[in] iChanges The casters changed since the last frame.
	 * @param[in] iPolicy When a kept map is drawn again.
	 * @param[in,out] ioBudget Maps still allowed to be drawn again for their age this frame.
	 * @return Why the map is drawn, or `Kept`.
	 */
	auto update(const LocalShadowView& iView, const ShadowChanges& iChanges, const ShadowCachePolicy& iPolicy,
				uint32_t& ioBudget) -> ShadowRedraw;

	/**
	 * @brief
	 *  Forget the kept map: the next update draws it.
	 */
	void clear() { m_valid = false; }

private:
	/// The view the kept map was drawn from.
	LocalShadowView m_view{};
	/// The rigid bodies when it was drawn.
	std::vector<ShadowBody> m_bodies;
	/// Frames since it was drawn.
	uint32_t m_age = 0;
	/// Drift of its casters since it was drawn, added up, in metres.
	float m_drift = 0.f;
	/// Whether a map was drawn.
	bool m_valid = false;
};

}// namespace owl::renderer
