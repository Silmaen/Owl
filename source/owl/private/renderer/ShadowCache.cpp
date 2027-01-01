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
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace owl::renderer {

namespace {

// Updates a caster that moved stays drawn apart once it stands still.
constexpr uint32_t g_restFrames = 20;
// Updates after which a caster that arrived asks for its place in the maps.
constexpr uint32_t g_arrivalFrames = 2;
// Arrivals of a frame drawn apart; beyond, the maps they touch are drawn again at once.
constexpr size_t g_maxArrivalsApart = 64;
// Share of the drift allowed in the second cascade a caster goes in a frame before it counts as moving.
constexpr float g_movingShare = 0.125f;
// Drift, in times the one allowed, past which a map does not wait for its turn.
constexpr float g_urgentDrift = 4.f;
// Turn of the light, in times the one allowed, past which a map does not wait for its turn.
constexpr float g_urgentTurn = 1.5f;

constexpr float g_stale = std::numeric_limits<float>::infinity();

constexpr auto bitOf(const uint32_t iIndex) -> uint8_t { return static_cast<uint8_t>(1u << iIndex); }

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

// How far the slice of the camera went from a kept cascade.
auto distanceBetween(const ShadowCascade& iKept, const ShadowCascade& iFresh) -> double {
	return (toDouble(iFresh.center) - toDouble(iKept.center)).norm();
}

// How much farther the slice may go inside a kept cascade, negative once the map no longer covers it.
auto slackOf(const ShadowCascade& iKept, const ShadowCascade& iFresh, const double iTravelled) -> double {
	return static_cast<double>(iKept.coverRadius) * (1.0 + 1e-5) - static_cast<double>(iFresh.sliceRadius) - iTravelled;
}

// The volume of a light camera relative to an origin, for boxes relative to another one.
auto frustumFor(const ShadowCascade& iCascade, const math::vec3d& iOrigin, const math::vec3d& iBoxOrigin)
		-> math::Frustum {
	return math::Frustum::fromViewProjection(
			iCascade.camera.getViewProjection() *
			math::translate(math::identity<float, 4>(), toFloat(iBoxOrigin - iOrigin)));
}

auto hasAnimated(const std::span<const ShadowChange> iChanges, const math::Frustum& iFrustum) -> bool {
	return std::ranges::any_of(iChanges, [&iFrustum](const ShadowChange& iChange) -> bool {
		return iChange.kind == ShadowChangeKind::Animated && iFrustum.intersects(iChange.box);
	});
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
		return {.box = math::transformBox(iMove.after, iMove.local),
				.shift = -1.f,
				.caster = iMove.caster,
				.kind = iMove.kind};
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
	return {.box = math::box3f{toFloat(low), toFloat(high)},
			.shift = static_cast<float>(drift),
			.caster = iMove.caster,
			.kind = iMove.kind};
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
	if (iChanges.everything)
		return g_stale;
	if (iChanges.boxes.empty())
		return 0.f;
	const math::mat4 boxToLight =
			iViewProjection * math::translate(math::identity<float, 4>(), toFloat(iChanges.boxOrigin - iOrigin));
	const auto frustum = math::Frustum::fromViewProjection(boxToLight);
	float drift = 0.f;
	for (const auto& change: iChanges.boxes) {
		const float shift = change.shift < 0.f ? g_stale : change.shift;
		if (shift > drift && frustum.intersects(change.box))
			drift = shift;
		if (std::isinf(drift))
			break;
	}
	return drift;
}

struct ShadowCascadeCache::Frame {
	struct Verdict {
		ShadowRedraw reason = ShadowRedraw::Kept;
		// The map may stand until its turn.
		bool waits = false;
		// The casters at rest, the light and the fit alone would leave the map standing.
		bool restStands = false;
	};
	const ShadowCascades& fresh;
	const math::vec3& lightDirection;
	uint32_t resolution = 0;
	const math::vec3d& origin;
	const ShadowChanges& changes;
	const ShadowCachePolicy& policy;
	bool anchorChanged = false;
	// The casters that arrive are drawn apart.
	bool arrivalsApart = false;
	// Move in a frame from which a caster is drawn apart, in metres.
	float motion = 0.f;
	// The kept cascades carried to this frame, and their volumes for the boxes of the changes.
	std::array<ShadowCascade, g_maxShadowCascades> placed{};
	std::array<math::Frustum, g_maxShadowCascades> volumes{};
	std::array<Verdict, g_maxShadowCascades> verdicts{};
};

auto ShadowCascadeCache::update(const ShadowCascades& iFresh, const math::vec3& iLightDirection,
								const uint32_t iResolution, const math::vec3d& iOrigin, const ShadowChanges& iChanges,
								const ShadowCachePolicy& iPolicy) -> Decision {
	Frame frame{.fresh = iFresh,
				.lightDirection = iLightDirection,
				.resolution = iResolution,
				.origin = iOrigin,
				.changes = iChanges,
				.policy = iPolicy,
				.anchorChanged = m_anchor.id != iChanges.anchor.id};
	m_anchor = iChanges.anchor;
	if (!iPolicy.isEnabled() || iFresh.count < 2) {
		clearCasters();
	} else {
		frame.motion = g_movingShare * iPolicy.maxDriftTexels * iFresh.cascades[1].texelWorldSize;
		const auto arrivals = std::ranges::count(iChanges.boxes, ShadowChangeKind::Arrived, &ShadowChange::kind);
		frame.arrivalsApart = static_cast<size_t>(arrivals) <= g_maxArrivalsApart;
		addDrifts(frame);
		followCasters(frame);
	}
	for (uint32_t index = 0; index < iFresh.count; ++index) judge(frame, index);
	giveTurns(frame);
	m_overlays.fill(ShadowOverlay::None);
	Decision decision{};
	decision.fill(ShadowRedraw::Kept);
	for (uint32_t index = 0; index < iFresh.count; ++index) {
		if (const auto& verdict = frame.verdicts[index]; verdict.reason == ShadowRedraw::EveryFrame) {
			redraw(frame, index, true);
		} else if (verdict.reason != ShadowRedraw::Kept) {
			// A map that did not outlive a frame is drawn whole: a copy of it would serve once.
			const bool lasts = verdict.restStands || !m_kept[index].valid || m_kept[index].age > 0;
			redraw(frame, index, !lasts);
			compose(frame, index);
		} else {
			++m_kept[index].age;
			compose(frame, index);
		}
		decision[index] = frame.verdicts[index].reason;
	}
	std::erase_if(m_casters, [this](const Caster& iCaster) -> bool {
		const bool settled = !iCaster.moving && iCaster.apart == 0;
		if (settled)
			m_casterSlots[iCaster.id] = 0;
		return settled;
	});
	for (size_t position = 0; position < m_casters.size(); ++position)
		m_casterSlots[m_casters[position].id] = static_cast<uint32_t>(position + 1);
	for (uint32_t index = iFresh.count; index < g_maxShadowCascades; ++index) m_kept[index].valid = false;
	m_count = iFresh.count;
	return decision;
}

void ShadowCascadeCache::addDrifts(Frame& ioFrame) {
	for (uint32_t index = 1; index < ioFrame.fresh.count; ++index) {
		auto& kept = m_kept[index];
		if (!kept.valid)
			continue;
		ioFrame.placed[index] = place(kept, ioFrame.origin);
		auto& volume = ioFrame.volumes[index];
		volume = frustumFor(ioFrame.placed[index], ioFrame.origin, ioFrame.changes.boxOrigin);
		float drift = 0.f;
		float restDrift = 0.f;
		for (const auto& change: ioFrame.changes.boxes) {
			const bool named = change.caster != g_noShadowCaster;
			if (change.kind == ShadowChangeKind::Animated ||
				(named && change.kind == ShadowChangeKind::Arrived && ioFrame.arrivalsApart))
				continue;
			const auto* const caster = findCaster(change.caster);
			if (caster != nullptr && (caster->apart & bitOf(index)) != 0)
				continue;
			const float shift = change.shift < 0.f ? g_stale : change.shift;
			const bool leaves = named && change.kind == ShadowChangeKind::Changed &&
								(shift > ioFrame.motion || (caster != nullptr && caster->moving));
			if ((shift <= drift && (leaves || shift <= restDrift)) || !volume.intersects(change.box))
				continue;
			drift = std::max(drift, shift);
			if (!leaves)
				restDrift = std::max(restDrift, shift);
		}
		kept.drift += drift;
		kept.restDrift += restDrift;
	}
}

void ShadowCascadeCache::followCasters(const Frame& iFrame) {
	m_apartChanged = false;
	// How far a caster moved is measured in the frame ridden: another one tells anew which casters move.
	if (iFrame.anchorChanged)
		clearCasters();
	for (auto& caster: m_casters) {
		caster.changed = false;
		caster.fresh = false;
	}
	for (const auto& change: iFrame.changes.boxes) followChange(iFrame, change);
	// The boxes come next: a caster made of several parts is followed as soon as one of them moves.
	for (const auto& change: iFrame.changes.boxes) {
		if (change.kind == ShadowChangeKind::Animated || change.kind == ShadowChangeKind::Left ||
			findCaster(change.caster) == nullptr)
			continue;
		auto& caster = takeCaster(change.caster);
		// A map that does not reach the caster does not hold it.
		for (uint32_t index = 1; caster.fresh && index < iFrame.fresh.count; ++index)
			if (!m_kept[index].valid || iFrame.volumes[index].intersects(change.box))
				caster.apart = static_cast<uint8_t>(caster.apart & ~bitOf(index));
		if (caster.changed)
			caster.box.update(change.box);
		else
			caster.box = change.box;
		caster.changed = true;
	}
	m_apartChanged = m_apartChanged || std::ranges::any_of(m_casters, [](const Caster& iCaster) -> bool {
						 return iCaster.changed && iCaster.apart != 0;
					 });
	for (size_t position = m_casters.size(); position > 0; --position) {
		auto& caster = m_casters[position - 1];
		// The place of a caster the changes do not name is unknown: it goes back in the maps, all drawn again.
		if (iFrame.changes.everything && !caster.changed) {
			dropCaster(position - 1);
			continue;
		}
		++caster.still;
		caster.moving = caster.moving && caster.still <= g_restFrames;
	}
}

void ShadowCascadeCache::followChange(const Frame& iFrame, const ShadowChange& iChange) {
	if (iChange.caster == g_noShadowCaster || iChange.kind == ShadowChangeKind::Animated)
		return;
	const bool known = findCaster(iChange.caster) != nullptr;
	if (iChange.kind == ShadowChangeKind::Left) {
		if (known) {
			dropCaster(m_casterSlots[iChange.caster] - 1);
			m_apartChanged = true;
		}
		return;
	}
	const bool arrives = iChange.kind == ShadowChangeKind::Arrived && iFrame.arrivalsApart;
	const bool moves =
			iChange.kind == ShadowChangeKind::Changed && (iChange.shift < 0.f || iChange.shift > iFrame.motion);
	if (!arrives && !moves)
		return;
	auto& caster = takeCaster(iChange.caster);
	if (!known || arrives) {
		for (uint32_t index = 1; index < iFrame.fresh.count; ++index)
			caster.apart = static_cast<uint8_t>(caster.apart | bitOf(index));
		caster.fresh = !arrives;
	}
	caster.moving = moves;
	caster.still = 0;
}

void ShadowCascadeCache::judge(Frame& ioFrame, const uint32_t iIndex) {
	const auto& policy = ioFrame.policy;
	auto& kept = m_kept[iIndex];
	auto& verdict = ioFrame.verdicts[iIndex];
	if (!policy.isEnabled() || iIndex == 0)
		verdict.reason = ShadowRedraw::EveryFrame;
	else if (!kept.valid)
		verdict.reason = ShadowRedraw::Missing;
	else if (kept.resolution != ioFrame.resolution || m_count != ioFrame.fresh.count)
		verdict.reason = ShadowRedraw::Settings;
	else if (ioFrame.anchorChanged)
		verdict.reason = ShadowRedraw::FitMoved;
	if (verdict.reason != ShadowRedraw::Kept)
		return;

	const auto& placed = ioFrame.placed[iIndex];
	const auto& fresh = ioFrame.fresh.cascades[iIndex];
	const auto& changes = ioFrame.changes;
	const math::vec3 drawnLight = toFloat(kept.anchor.carryDirection(m_anchor.pose, toDouble(kept.lightDirection)));
	const double travelled = distanceBetween(placed, fresh);
	const double step = travelled - kept.travelled;
	kept.travelled = travelled;
	const double slack = slackOf(placed, fresh, travelled);
	auto restDrift = static_cast<double>(changes.everything ? g_stale : kept.restDrift);
	const auto view = math::Frustum::fromViewProjection(placed.camera.getViewProjection());
	const math::vec3d drawnCentre = toDouble(kept.cascade.center) + kept.origin;
	for (const auto& body: changes.bodies)
		if (meets(view, body, ioFrame.origin))
			restDrift = std::max(restDrift, bodyDrift(kept.bodies, body, kept.anchor, m_anchor.pose, drawnCentre,
													  static_cast<double>(kept.cascade.coverRadius)));
	const double drift = std::max(restDrift, static_cast<double>(kept.animated ? g_stale : kept.drift));
	const auto limit = static_cast<double>(policy.maxDriftTexels * placed.texelWorldSize);
	const bool turned = hasTurned(drawnLight, ioFrame.lightDirection, policy.maxLightTurn);
	verdict.restStands = !turned && slack >= 0.0 && restDrift <= limit;

	if (hasTurned(drawnLight, ioFrame.lightDirection, g_urgentTurn * policy.maxLightTurn))
		verdict.reason = ShadowRedraw::LightTurned;
	else if (slack < 0.0)
		verdict.reason = ShadowRedraw::FitMoved;
	else if (drift > static_cast<double>(g_urgentDrift) * limit)
		verdict.reason = ShadowRedraw::CastersChanged;
	if (verdict.reason != ShadowRedraw::Kept)
		return;

	// A caster at rest that the map does not hold asks for its place.
	const auto asks = [&](const Caster& iCaster) -> bool {
		return !iCaster.moving && iCaster.still >= g_arrivalFrames && (iCaster.apart & bitOf(iIndex)) != 0 &&
			   ioFrame.volumes[iIndex].intersects(iCaster.box);
	};
	if (turned)
		verdict.reason = ShadowRedraw::LightTurned;
	else if (drift > limit || std::ranges::any_of(m_casters, asks))
		verdict.reason = ShadowRedraw::CastersChanged;
	else if (step > 0.0 && slack < step)
		verdict.reason = ShadowRedraw::FitMoved;
	else if (kept.age + 1 >= policy.refreshFrames)
		verdict.reason = ShadowRedraw::Expired;
	verdict.waits = verdict.reason == ShadowRedraw::Expired ||
					(verdict.reason != ShadowRedraw::Kept && policy.refreshBudget > 0);
}

void ShadowCascadeCache::giveTurns(Frame& ioFrame) const {
	const auto verdicts = std::span{ioFrame.verdicts}.first(ioFrame.fresh.count);
	const auto isUrgent = [](const Frame::Verdict& iVerdict) -> bool {
		return !iVerdict.waits && iVerdict.reason != ShadowRedraw::Kept && iVerdict.reason != ShadowRedraw::EveryFrame;
	};
	const auto urgent = static_cast<uint32_t>(std::ranges::count_if(verdicts, isUrgent));
	for (uint32_t turn = 0; turn < std::min(ioFrame.policy.refreshBudget, g_maxShadowCascades); ++turn) {
		uint32_t oldest = g_maxShadowCascades;
		for (uint32_t index = 0; index < verdicts.size(); ++index)
			if (verdicts[index].waits && (oldest == g_maxShadowCascades || m_kept[index].age > m_kept[oldest].age))
				oldest = index;
		// The urgent maps take the turns, but from a map twice too old.
		if (oldest == g_maxShadowCascades ||
			(turn < urgent && m_kept[oldest].age + 1 < 2 * ioFrame.policy.refreshFrames))
			break;
		verdicts[oldest].waits = false;
	}
	for (auto& verdict: verdicts)
		if (verdict.waits)
			verdict.reason = ShadowRedraw::Kept;
}

void ShadowCascadeCache::redraw(Frame& ioFrame, const uint32_t iIndex, const bool iMerged) {
	const auto& changes = ioFrame.changes;
	auto& kept = m_kept[iIndex];
	kept.cascade = ioFrame.fresh.cascades[iIndex];
	kept.origin = ioFrame.origin;
	kept.lightDirection = ioFrame.lightDirection;
	kept.resolution = ioFrame.resolution;
	kept.age = 0;
	kept.drift = 0.f;
	kept.restDrift = 0.f;
	kept.travelled = 0.0;
	kept.bodies.assign(changes.bodies.begin(), changes.bodies.end());
	kept.anchor = m_anchor.pose;
	kept.valid = true;
	kept.composed = false;
	ioFrame.placed[iIndex] = kept.cascade;
	ioFrame.volumes[iIndex] = frustumFor(kept.cascade, ioFrame.origin, changes.boxOrigin);
	kept.animated = iMerged && hasAnimated(changes.boxes, ioFrame.volumes[iIndex]);
	if (iMerged)
		m_overlays[iIndex] = ShadowOverlay::Merged;
	const uint8_t bit = bitOf(iIndex);
	for (auto& caster: m_casters)
		caster.apart = static_cast<uint8_t>(caster.moving && !iMerged ? caster.apart | bit : caster.apart & ~bit);
}

void ShadowCascadeCache::compose(Frame& ioFrame, const uint32_t iIndex) {
	if (m_overlays[iIndex] == ShadowOverlay::Merged)
		return;
	auto& kept = m_kept[iIndex];
	auto& verdict = ioFrame.verdicts[iIndex];
	const auto& volume = ioFrame.volumes[iIndex];
	const bool animated = hasAnimated(ioFrame.changes.boxes, volume);
	const bool wasComposed = std::exchange(kept.composed, false);
	if (!animated && std::ranges::none_of(m_casters, [&volume, iIndex](const Caster& iCaster) -> bool {
			return (iCaster.apart & bitOf(iIndex)) != 0 && volume.intersects(iCaster.box);
		}))
		return;
	const auto casterCount = static_cast<size_t>(ioFrame.changes.casterCount);
	if (casterCount > 0 && static_cast<size_t>(std::ranges::count(m_casters, true, &Caster::moving)) >= casterCount) {
		// Nothing rests: one whole map costs less than a copy.
		if (verdict.reason == ShadowRedraw::Kept)
			verdict.reason = ShadowRedraw::CastersChanged;
		redraw(ioFrame, iIndex, true);
		return;
	}
	const bool stands = verdict.reason == ShadowRedraw::Kept && wasComposed && !animated && !m_apartChanged;
	m_overlays[iIndex] = stands ? ShadowOverlay::Kept : ShadowOverlay::Drawn;
	kept.composed = true;
}

auto ShadowCascadeCache::getOverlay(const uint32_t iIndex) const -> ShadowOverlay {
	return m_overlays[std::min(iIndex, g_maxShadowCascades - 1)];
}

auto ShadowCascadeCache::isDrawnOver(const uint32_t iCaster, const uint32_t iIndex) const -> bool {
	const auto* const caster = iIndex < g_maxShadowCascades ? findCaster(iCaster) : nullptr;
	return caster != nullptr && (caster->apart & bitOf(iIndex)) != 0;
}

auto ShadowCascadeCache::findCaster(const uint32_t iId) const -> const Caster* {
	if (iId >= m_casterSlots.size() || m_casterSlots[iId] == 0)
		return nullptr;
	return &m_casters[m_casterSlots[iId] - 1];
}

auto ShadowCascadeCache::takeCaster(const uint32_t iId) -> Caster& {
	if (iId >= m_casterSlots.size())
		m_casterSlots.resize(std::max<size_t>(static_cast<size_t>(iId) + 1, m_casterSlots.size() * 2), 0);
	if (m_casterSlots[iId] == 0) {
		m_casters.push_back({.id = iId, .box = {}});
		m_casterSlots[iId] = static_cast<uint32_t>(m_casters.size());
	}
	return m_casters[m_casterSlots[iId] - 1];
}

void ShadowCascadeCache::dropCaster(const size_t iPosition) {
	m_casterSlots[m_casters[iPosition].id] = 0;
	if (iPosition + 1 < m_casters.size()) {
		m_casters[iPosition] = m_casters.back();
		m_casterSlots[m_casters[iPosition].id] = static_cast<uint32_t>(iPosition + 1);
	}
	m_casters.pop_back();
}

void ShadowCascadeCache::clearCasters() {
	for (const auto& caster: m_casters) m_casterSlots[caster.id] = 0;
	m_casters.clear();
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
	clearCasters();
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
			const float shift = change.shift < 0.f ? g_stale : change.shift;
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
