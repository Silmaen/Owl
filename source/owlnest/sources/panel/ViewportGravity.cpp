/**
 * @file ViewportGravity.cpp
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AppContext.h"
#include "EditorLayer.h"
#include "Viewport.h"

#include <math/Orbit.h>
#include <physics/PhysicCommand.h>
#include <renderer/Renderer2D.h>
#include <scene/component/GravitySource.h>
#include <scene/component/Orbit.h>
#include <scene/component/PhysicBody.h>
#include <scene/component/SimulationLod.h>

#include <cmath>
#include <cstdint>
#include <numbers>

namespace owl::nest::panel {

namespace {

// Ticks of the predicted path drawn for the selected body.
constexpr uint32_t g_PathSteps = 600;
// Segments of a drawn circle.
constexpr uint32_t g_RingSegments = 64;

// A circle in the XY plane, around the entity.
void drawRing(const math::vec3& iCentre, const float iRadius, const math::vec4& iColor, const int iEntityId) {
	if (iRadius <= 0.f)
		return;
	math::vec3 previous{iCentre.x() + iRadius, iCentre.y(), iCentre.z()};
	for (uint32_t segment = 1; segment <= g_RingSegments; ++segment) {
		const float angle =
				2.f * std::numbers::pi_v<float> * static_cast<float>(segment) / static_cast<float>(g_RingSegments);
		const math::vec3 next{iCentre.x() + iRadius * std::cos(angle), iCentre.y() + iRadius * std::sin(angle),
							  iCentre.z()};
		appRenderer().get2D().drawLine({.point1 = previous, .point2 = next, .color = iColor, .entityId = iEntityId});
		previous = next;
	}
}

// Segments of a drawn orbit.
constexpr uint32_t g_OrbitSegments = 128;
// Mean anomaly reached on each side of the periapsis by a drawn hyperbola.
constexpr double g_OpenOrbitReach = 6.0;

auto toFloat(const math::vec3d& iVector) -> math::vec3 {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

// The orbit of an entity around its parent, and where the entity starts on it.
void drawOrbit(const scene::Scene& iScene, const scene::Entity& iEntity, const math::vec4& iColor, const int iId) {
	const auto& orbit = iEntity.getComponent<scene::component::Orbit>();
	const scene::Entity parent = iScene.findEntityByUUID(orbit.parent);
	if (!parent || !parent.hasComponent<scene::component::GravitySource>())
		return;
	const double mu = parent.getComponent<scene::component::GravitySource>().getGravitationalParameter();
	if (mu <= 0.0)
		return;
	const math::vec3 centre = iScene.getWorldTransform(parent).translation();
	auto elements = orbit.getElements();
	const bool closed = elements.isClosed();
	const double first = closed ? 0.0 : -g_OpenOrbitReach;
	const double span = closed ? 2.0 * std::numbers::pi : 2.0 * g_OpenOrbitReach;
	const auto pointAt = [&](const double iMean) -> math::vec3 {
		elements.meanAnomaly = iMean;
		return centre + toFloat(math::toOrbitState(elements, mu).position);
	};
	math::vec3 previous = pointAt(first);
	for (uint32_t segment = 1; segment <= g_OrbitSegments; ++segment) {
		const math::vec3 next =
				pointAt(first + span * static_cast<double>(segment) / static_cast<double>(g_OrbitSegments));
		appRenderer().get2D().drawLine({.point1 = previous, .point2 = next, .color = iColor, .entityId = iId});
		previous = next;
	}
	const math::vec3 start = pointAt(orbit.getElements().meanAnomaly);
	appRenderer().get2D().drawLine({.point1 = centre, .point2 = start, .color = iColor * 0.6f, .entityId = iId});
}

}// namespace

void Viewport::renderGravityOverlay(const shared<scene::Scene>& iScene) const {
	if (m_parent == nullptr)
		return;
	const scene::Entity selected = m_parent->getSelectedEntity();
	if (!selected)
		return;
	const auto id = static_cast<int>(static_cast<uint32_t>(selected));
	const math::vec3 centre = iScene->getWorldTransform(selected).translation();
	constexpr math::vec4 surfaceColor{0.55f, 0.4f, 1.f, 1.f};
	constexpr math::vec4 reachColor{0.55f, 0.4f, 1.f, 0.45f};
	constexpr math::vec4 pathColor{1.f, 0.85f, 0.3f, 1.f};
	constexpr math::vec4 lodColor{0.3f, 0.9f, 0.6f, 0.8f};
	if (selected.hasComponent<scene::component::GravitySource>()) {
		const auto& source = selected.getComponent<scene::component::GravitySource>();
		if (source.type == scene::component::GravitySource::Type::Uniform) {
			const float length = source.direction.norm();
			if (length > 0.f)
				appRenderer().get2D().drawLine({.point1 = centre,
												.point2 = centre + source.direction * (2.f / length),
												.color = surfaceColor,
												.entityId = id});
		} else if (source.type == scene::component::GravitySource::Type::Axial) {
			const float length = source.direction.norm();
			if (length > 0.f) {
				const math::vec3 axis = source.direction * (source.radius / length);
				appRenderer().get2D().drawLine(
						{.point1 = centre - axis, .point2 = centre + axis, .color = surfaceColor, .entityId = id});
			}
			drawRing(centre, source.radius, surfaceColor, id);
		} else
			drawRing(centre, source.radius, surfaceColor, id);
		drawRing(centre, source.range, reachColor, id);
	}
	if (selected.hasComponent<scene::component::Orbit>())
		drawOrbit(*iScene, selected, {0.4f, 0.75f, 1.f, 1.f}, id);
	if (selected.hasComponent<scene::component::SimulationLod>()) {
		const auto& lod = selected.getComponent<scene::component::SimulationLod>();
		drawRing(centre, lod.radius, lodColor, id);
		drawRing(centre, lod.radius + lod.hysteresis, lodColor * 0.6f, id);
	}
	if (!selected.hasComponent<scene::component::PhysicBody>())
		return;
	const auto path = physics::PhysicCommand::predictTrajectory(selected, g_PathSteps);
	math::vec3 previous = centre;
	for (const auto& point: path) {
		appRenderer().get2D().drawLine({.point1 = previous, .point2 = point, .color = pathColor, .entityId = id});
		previous = point;
	}
}

}// namespace owl::nest::panel
