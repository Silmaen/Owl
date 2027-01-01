/**
 * @file ShadowCache.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/ShadowCache.h"

#include "math/Frustum.h"
#include "math/linAlgebra.h"
#include "math/matrixCreation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace owl::renderer {

namespace {

auto toFloat(const math::vec3d& iVector) -> math::vec3 {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

auto toDouble(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto hasTurned(const math::vec3& iFrom, const math::vec3& iTo, const float iMaxAngle) -> bool {
	const float lengths = std::sqrt(iFrom.normSq() * iTo.normSq());
	if (lengths < 1e-12f)
		return true;
	return (iFrom * iTo) / lengths < std::cos(std::max(iMaxAngle, 0.f));
}

// The kept slice sphere grown by the margin holds the fresh one: the kept map still covers what the camera sees.
auto covers(const ShadowCascade& iKept, const ShadowCascade& iFresh) -> bool {
	const double shift = (toDouble(iFresh.center) - toDouble(iKept.center)).norm();
	const double slack = 1e-5 * static_cast<double>(iKept.coverRadius);
	return shift + static_cast<double>(iFresh.sliceRadius) <= static_cast<double>(iKept.coverRadius) + slack;
}

// Whether a sphere about the origin of a body meets the volume of a light camera relative to `iOrigin`.
auto meets(const math::Frustum& iFrustum, const ShadowBody& iBody, const math::vec3d& iOrigin) -> bool {
	const math::vec3 centre = toFloat(iBody.pose.centre - iOrigin);
	const auto radius = static_cast<float>(iBody.radius);
	const math::vec3 span{radius, radius, radius};
	return iFrustum.intersects(math::box3f{centre - span, centre + span});
}

// Drift of a body inside the sphere of a map since the map was drawn, infinite for one the map does not know.
auto bodyDrift(const std::vector<ShadowBody>& iDrawn, const ShadowBody& iNow, const ShadowPose& iAnchorDrawn,
			   const ShadowPose& iAnchorNow, const math::vec3d& iCentre, const double iRadius) -> double {
	const auto drawn = std::ranges::find(iDrawn, iNow.id, &ShadowBody::id);
	if (drawn == iDrawn.end())
		return std::numeric_limits<double>::infinity();
	return measureBodyDrift(drawn->pose, iNow.pose, iAnchorDrawn, iAnchorNow, iCentre, iRadius);
}

// Distance from a point to a box, zero inside.
auto distanceToBox(const math::vec3& iPoint, const math::box3f& iBox) -> float {
	float sum = 0.f;
	for (size_t axis = 0; axis < 3; ++axis) {
		const float below = iBox.min()[axis] - iPoint[axis];
		const float above = iPoint[axis] - iBox.max()[axis];
		const float out = std::max({below, above, 0.f});
		sum += out * out;
	}
	return std::sqrt(sum);
}

}// namespace

auto getShadowRedrawName(const ShadowRedraw iRedraw) -> const char* {
	static constexpr std::array<const char*, g_shadowRedrawCount> names{
			"kept", "every_frame", "missing", "settings", "light_turned", "fit_moved", "casters_changed", "expired"};
	return names[static_cast<size_t>(iRedraw)];
}

void ShadowCacheStats::count(const ShadowRedraw iRedraw, const bool iLocal, const uint32_t iCount) {
	const bool kept = iRedraw == ShadowRedraw::Kept;
	if (iLocal)
		(kept ? localReused : localDrawn) += iCount;
	else
		(kept ? cascadesReused : cascadesDrawn) += iCount;
	reasons[static_cast<size_t>(iRedraw)] += iCount;
}

auto ShadowPose::toLocal(const math::vec3d& iPoint) const -> math::vec3d {
	const math::vec3d offset = iPoint - centre;
	return {offset * axisX, offset * axisY, offset * axisZ};
}

auto ShadowPose::toWorld(const math::vec3d& iPoint) const -> math::vec3d {
	return centre + axisX * iPoint.x() + axisY * iPoint.y() + axisZ * iPoint.z();
}

auto ShadowPose::carry(const ShadowPose& iLater, const math::vec3d& iPoint) const -> math::vec3d {
	return iLater.toWorld(toLocal(iPoint));
}

auto ShadowPose::carryDirection(const ShadowPose& iLater, const math::vec3d& iDirection) const -> math::vec3d {
	return iLater.axisX * (iDirection * axisX) + iLater.axisY * (iDirection * axisY) +
		   iLater.axisZ * (iDirection * axisZ);
}

auto measureShadowMove(const ShadowMove& iMove, const math::vec3d& iBeforeOrigin, const math::vec3d& iAfterOrigin,
					   const ShadowPose& iAnchorBefore, const ShadowPose& iAnchorAfter) -> ShadowChange {
	if (!iMove.moved)
		return {.box = math::transformBox(iMove.after, iMove.local), .shift = -1.f};
	const math::vec3 half = (iMove.local.max() - iMove.local.min()) * 0.5f;
	const math::vec3 middle = (iMove.local.min() + iMove.local.max()) * 0.5f;
	const auto centreOf = [&middle](const math::mat4& iWorld) -> math::vec3d {
		const math::vec4 point = iWorld * math::vec4{middle.x(), middle.y(), middle.z(), 1.f};
		return toDouble(math::vec3{point.x(), point.y(), point.z()});
	};
	const auto axisOf = [&half](const math::mat4& iWorld, const size_t iColumn) -> math::vec3d {
		return toDouble(math::vec3{iWorld(0, iColumn), iWorld(1, iColumn), iWorld(2, iColumn)} * half[iColumn]);
	};
	const math::vec3d after = centreOf(iMove.after);
	const math::vec3d before = iAnchorBefore.carry(iAnchorAfter, centreOf(iMove.before) + iBeforeOrigin) - iAfterOrigin;
	// The corners are the centre plus or minus the half axes: their moves add up to the farthest corner at most.
	double drift = (after - before).norm();
	math::vec3d spanBefore{0.0, 0.0, 0.0};
	math::vec3d spanAfter{0.0, 0.0, 0.0};
	for (size_t column = 0; column < 3; ++column) {
		const math::vec3d axisBefore = iAnchorBefore.carryDirection(iAnchorAfter, axisOf(iMove.before, column));
		const math::vec3d axisAfter = axisOf(iMove.after, column);
		drift += (axisAfter - axisBefore).norm();
		for (size_t axis = 0; axis < 3; ++axis) {
			spanBefore[axis] += std::abs(axisBefore[axis]);
			spanAfter[axis] += std::abs(axisAfter[axis]);
		}
	}
	math::vec3d low;
	math::vec3d high;
	for (size_t axis = 0; axis < 3; ++axis) {
		low[axis] = std::min(before[axis] - spanBefore[axis], after[axis] - spanAfter[axis]);
		high[axis] = std::max(before[axis] + spanBefore[axis], after[axis] + spanAfter[axis]);
	}
	return {.box = math::box3f{toFloat(low), toFloat(high)}, .shift = static_cast<float>(drift)};
}

auto measureBodyDrift(const ShadowPose& iBodyDrawn, const ShadowPose& iBodyNow, const ShadowPose& iAnchorDrawn,
					  const ShadowPose& iAnchorNow, const math::vec3d& iCentre, const double iRadius) -> double {
	double drift = 0.0;
	for (const auto& offset: {math::vec3d{0.0, 0.0, 0.0}, math::vec3d{iRadius, 0.0, 0.0},
							  math::vec3d{0.0, iRadius, 0.0}, math::vec3d{0.0, 0.0, iRadius}}) {
		const math::vec3d point = iCentre + offset;
		drift = std::max(drift, (iBodyDrawn.carry(iBodyNow, point) - iAnchorDrawn.carry(iAnchorNow, point)).norm());
	}
	return drift;
}

auto getShadowDrift(const math::mat4& iViewProjection, const math::vec3d& iOrigin, const ShadowChanges& iChanges)
		-> float {
	constexpr float stale = std::numeric_limits<float>::infinity();
	if (iChanges.everything)
		return stale;
	if (iChanges.boxes.empty())
		return 0.f;
	const math::mat4 boxToLight =
			iViewProjection * math::translate(math::identity<float, 4>(), toFloat(iChanges.boxOrigin - iOrigin));
	const auto frustum = math::Frustum::fromViewProjection(boxToLight);
	float drift = 0.f;
	for (const auto& change: iChanges.boxes) {
		const float shift = change.shift < 0.f ? stale : change.shift;
		if (shift > drift && frustum.intersects(change.box))
			drift = shift;
		if (std::isinf(drift))
			break;
	}
	return drift;
}

auto ShadowCascadeCache::update(const ShadowCascades& iFresh, const math::vec3& iLightDirection,
								const uint32_t iResolution, const math::vec3d& iOrigin, const ShadowChanges& iChanges,
								const ShadowCachePolicy& iPolicy) -> Decision {
	Decision decision{};
	decision.fill(ShadowRedraw::Kept);
	uint32_t budget = iPolicy.refreshBudget;
	const bool anchorChanged = m_anchor.id != iChanges.anchor.id;
	m_anchor = iChanges.anchor;
	for (uint32_t index = 0; index < iFresh.count; ++index) {
		auto& kept = m_kept[index];
		const auto& fresh = iFresh.cascades[index];
		ShadowRedraw reason = ShadowRedraw::Kept;
		if (!iPolicy.isEnabled() || index == 0)
			reason = ShadowRedraw::EveryFrame;
		else if (!kept.valid)
			reason = ShadowRedraw::Missing;
		else if (kept.resolution != iResolution || m_count != iFresh.count)
			reason = ShadowRedraw::Settings;
		else if (anchorChanged)
			reason = ShadowRedraw::FitMoved;// NOLINT(bugprone-branch-clone): the tests go from cheap to costly.
		else if (hasTurned(toFloat(kept.anchor.carryDirection(m_anchor.pose, toDouble(kept.lightDirection))),
						   iLightDirection, iPolicy.maxLightTurn))
			reason = ShadowRedraw::LightTurned;
		else if (const auto placed = place(kept, iOrigin); !covers(placed, fresh))
			reason = ShadowRedraw::FitMoved;
		else if (hasDrifted(kept, placed, iOrigin, iChanges, iPolicy))
			reason = ShadowRedraw::CastersChanged;
		else if (kept.age + 1 >= iPolicy.refreshFrames && budget > 0) {
			--budget;
			reason = ShadowRedraw::Expired;
		}
		decision[index] = reason;
		if (reason == ShadowRedraw::Kept) {
			++kept.age;
			continue;
		}
		kept = {.cascade = fresh,
				.origin = iOrigin,
				.lightDirection = iLightDirection,
				.resolution = iResolution,
				.age = 0,
				.drift = 0.f,
				.bodies = {iChanges.bodies.begin(), iChanges.bodies.end()},
				.anchor = m_anchor.pose,
				.valid = true};
	}
	for (uint32_t index = iFresh.count; index < g_maxShadowCascades; ++index) m_kept[index].valid = false;
	m_count = iFresh.count;
	return decision;
}

auto ShadowCascadeCache::hasDrifted(Kept& ioKept, const ShadowCascade& iPlaced, const math::vec3d& iOrigin,
									const ShadowChanges& iChanges, const ShadowCachePolicy& iPolicy) const -> bool {
	const math::mat4 viewProjection = iPlaced.camera.getViewProjection();
	const float limit = iPolicy.maxDriftTexels * iPlaced.texelWorldSize;
	ioKept.drift += getShadowDrift(viewProjection, iOrigin, iChanges);
	if (ioKept.drift > limit)
		return true;
	const auto frustum = math::Frustum::fromViewProjection(viewProjection);
	const math::vec3d drawnCentre = toDouble(ioKept.cascade.center) + ioKept.origin;
	return std::ranges::any_of(iChanges.bodies, [&](const ShadowBody& iBody) -> bool {
		return meets(frustum, iBody, iOrigin) &&
			   bodyDrift(ioKept.bodies, iBody, ioKept.anchor, m_anchor.pose, drawnCentre,
						 static_cast<double>(ioKept.cascade.coverRadius)) > static_cast<double>(limit);
	});
}

auto ShadowCascadeCache::place(const Kept& iKept, const math::vec3d& iOrigin) const -> ShadowCascade {
	ShadowCascade cascade = iKept.cascade;
	if (m_anchor.id == 0) {
		if (iKept.origin == iOrigin)
			return cascade;
		const math::vec3 offset = toFloat(iKept.origin - iOrigin);
		math::mat4 world = inverse(cascade.camera.getView());
		for (size_t row = 0; row < 3; ++row) world(row, 3) += offset[row];
		cascade.camera.setTransform(world);
		cascade.center += offset;
		return cascade;
	}
	const auto carried = [this, &iKept, &iOrigin](const math::vec3& iPoint) -> math::vec3 {
		return toFloat(iKept.anchor.carry(m_anchor.pose, toDouble(iPoint) + iKept.origin) - iOrigin);
	};
	math::mat4 world = inverse(cascade.camera.getView());
	for (size_t column = 0; column < 3; ++column) {
		const math::vec3 axis = toFloat(iKept.anchor.carryDirection(
				m_anchor.pose, toDouble(math::vec3{world(0, column), world(1, column), world(2, column)})));
		for (size_t row = 0; row < 3; ++row) world(row, column) = axis[row];
	}
	const math::vec3 position = carried({world(0, 3), world(1, 3), world(2, 3)});
	for (size_t row = 0; row < 3; ++row) world(row, 3) = position[row];
	cascade.camera.setTransform(world);
	cascade.center = carried(cascade.center);
	return cascade;
}

auto ShadowCascadeCache::getCascade(const uint32_t iIndex, const math::vec3d& iOrigin) const -> ShadowCascade {
	return place(m_kept[std::min(iIndex, g_maxShadowCascades - 1)], iOrigin);
}

void ShadowCascadeCache::clear() {
	for (auto& kept: m_kept) kept.valid = false;
	m_count = 0;
}

auto LocalShadowView::matches(const LocalShadowView& iOther) const -> bool {
	return (position - iOther.position).norm() < 1e-3 && !hasTurned(direction, iOther.direction, 1e-3f) &&
		   std::abs(outerAngle - iOther.outerAngle) < 1e-3f && std::abs(range - iOther.range) < 1e-3f &&
		   resolution == iOther.resolution && point == iOther.point;
}

auto LocalShadowCache::update(const LocalShadowView& iView, const ShadowChanges& iChanges,
							  const ShadowCachePolicy& iPolicy, uint32_t& ioBudget) -> ShadowRedraw {
	ShadowRedraw reason = ShadowRedraw::Kept;
	if (!iPolicy.isEnabled())
		reason = ShadowRedraw::EveryFrame;
	else if (!m_valid)
		reason = ShadowRedraw::Missing;
	else if (!m_view.matches(iView))
		reason = ShadowRedraw::Settings;
	else if (iChanges.everything)
		reason = ShadowRedraw::CastersChanged;
	else {
		const math::vec3 centre = toFloat(iView.position - iChanges.boxOrigin);
		// Half a cube face, or the tangent of the cone, at the range of the light.
		const float spread = iView.point ? 1.f : std::tan(std::clamp(iView.outerAngle, 0.0175f, 1.48f));
		const float texel = 2.f * iView.range * spread / static_cast<float>(std::max(iView.resolution, 1u));
		const float limit = iPolicy.maxDriftTexels * texel;
		float drift = 0.f;
		for (const auto& change: iChanges.boxes) {
			const float shift = change.shift < 0.f ? std::numeric_limits<float>::infinity() : change.shift;
			if (shift > drift && distanceToBox(centre, change.box) <= iView.range)
				drift = shift;
		}
		m_drift += drift;
		const auto range = static_cast<double>(iView.range);
		if (m_drift > limit || std::ranges::any_of(iChanges.bodies, [&](const ShadowBody& iBody) -> bool {
				return (iBody.pose.centre - iView.position).norm() <= range + iBody.radius &&
					   bodyDrift(m_bodies, iBody, {}, {}, iView.position, range) > static_cast<double>(limit);
			}))
			reason = ShadowRedraw::CastersChanged;
		else if (m_age + 1 >= iPolicy.refreshFrames && ioBudget > 0) {
			--ioBudget;
			reason = ShadowRedraw::Expired;
		}
	}
	if (reason == ShadowRedraw::Kept) {
		++m_age;
		return reason;
	}
	m_view = iView;
	m_bodies.assign(iChanges.bodies.begin(), iChanges.bodies.end());
	m_drift = 0.f;
	m_age = 0;
	m_valid = true;
	return reason;
}

}// namespace owl::renderer
