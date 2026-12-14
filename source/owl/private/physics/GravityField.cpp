/**
 * @file GravityField.cpp
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "GravityField.h"

#include "math/elementaryFunctions.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/ID.h"
#include "scene/component/Orbit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>

namespace owl::physics {

namespace {

auto toDouble(const math::vec3f& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto toFloat(const math::vec3d& iVector) -> math::vec3f {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

auto isCentral(const FieldSource& iSource) -> bool {
	return iSource.field.type != scene::component::GravitySource::Type::Uniform;
}

auto pullOf(const FieldSource& iSource, const math::vec3d& iPoint) -> math::vec3f {
	return iSource.field.getAcceleration(toFloat(iPoint - iSource.position));
}

}// namespace

void gatherFieldSources(const scene::Scene& iScene, const std::function<math::vec3f(core::UUID)>& iVelocityOf,
						std::vector<FieldSource>& oSources) {
	oSources.clear();
	// The world positions read the parents through the scene; nothing is written.
	auto& scene = const_cast<scene::Scene&>(iScene);
	for (const auto [handle, source, id]: scene.view<scene::component::GravitySource, scene::component::ID>().each()) {
		if (!source.enabled)
			continue;
		const scene::Entity entity{handle, &scene};
		const math::vec3d position = scene.getEntityWorldPosition(entity);
		math::vec3d velocity = iVelocityOf ? toDouble(iVelocityOf(id.id)) : math::vec3d{0.0, 0.0, 0.0};
		math::vec3d previousPosition = position;
		math::vec3d previousVelocity = velocity;
		if (entity.hasComponent<scene::component::Orbit>()) {
			// An orbiting source moved before the physics: where it was is the start of the tick.
			if (const auto& orbit = entity.getComponent<scene::component::Orbit>(); orbit.enabled && orbit.m_placed) {
				velocity = orbit.m_velocity;
				previousPosition = orbit.m_previousPosition;
				previousVelocity = orbit.m_previousVelocity;
			}
		}
		oSources.push_back({.owner = id.id,
							.position = position,
							.velocity = velocity,
							.previousPosition = previousPosition,
							.previousVelocity = previousVelocity,
							.field = source,
							.influence = 0.0});
	}
	std::ranges::sort(oSources, {},
					  [](const FieldSource& iSource) -> uint64_t { return static_cast<uint64_t>(iSource.owner); });
	computeInfluences(oSources);
}

void computeInfluences(const std::span<FieldSource> ioSources) {
	// Heaviest first, then by UUID: a source only orbits one that comes before it.
	std::vector<size_t> order;
	order.reserve(ioSources.size());
	for (size_t index = 0; index < ioSources.size(); ++index) {
		ioSources[index].influence = 0.0;
		if (isCentral(ioSources[index]))
			order.push_back(index);
	}
	std::ranges::stable_sort(order, [&ioSources](const size_t iA, const size_t iB) -> bool {
		return ioSources[iA].field.getGravitationalParameter() > ioSources[iB].field.getGravitationalParameter();
	});
	for (size_t rank = 0; rank < order.size(); ++rank) {
		auto& source = ioSources[order[rank]];
		std::optional<size_t> parent;
		for (size_t heavier = 0; heavier < rank; ++heavier) {
			const auto& candidate = ioSources[order[heavier]];
			if ((source.position - candidate.position).norm() < candidate.influence &&
				(!parent || candidate.influence < ioSources[*parent].influence))
				parent = order[heavier];
		}
		double influence = std::numeric_limits<double>::infinity();
		if (parent) {
			const auto& orbited = ioSources[*parent];
			influence = math::sphereOfInfluence((source.position - orbited.position).norm(),
												source.field.getGravitationalParameter(),
												orbited.field.getGravitationalParameter());
		}
		if (source.field.range > 0.f)
			influence = std::min(influence, static_cast<double>(source.field.range));
		source.influence = influence;
	}
}

auto dominantSource(const std::span<const FieldSource> iSources, const math::vec3d& iPoint, const core::UUID iExclude)
		-> std::optional<size_t> {
	std::optional<size_t> dominant;
	for (size_t index = 0; index < iSources.size(); ++index) {
		const auto& source = iSources[index];
		if (source.owner == iExclude || !isCentral(source) || (iPoint - source.position).norm() >= source.influence)
			continue;
		if (!dominant || source.influence < iSources[*dominant].influence)
			dominant = index;
	}
	return dominant;
}

auto fieldAcceleration(const std::span<const FieldSource> iSources, const math::vec3d& iPoint,
					   const core::UUID iExclude, const bool iPatched) -> math::vec3f {
	math::vec3f total{0.f, 0.f, 0.f};
	const auto dominant = iPatched ? dominantSource(iSources, iPoint, iExclude) : std::nullopt;
	for (size_t index = 0; index < iSources.size(); ++index) {
		const auto& source = iSources[index];
		if (source.owner == iExclude || (iPatched && isCentral(source) && dominant != index))
			continue;
		total += pullOf(source, iPoint);
	}
	return total;
}

auto railsArc(const std::span<const FieldSource> iSources, const math::vec3f& iWorldGravity, const math::vec3d& iPoint,
			  const core::UUID iExclude, const float iScale, const bool iFields) -> RailsArc {
	math::vec3f uniform = iWorldGravity;
	std::optional<size_t> dominant;
	if (iFields) {
		for (const auto& source: iSources)
			if (source.owner != iExclude && !isCentral(source))
				uniform += pullOf(source, iPoint);
		dominant = dominantSource(iSources, iPoint, iExclude);
	}
	const auto scale = static_cast<double>(iScale);
	if (dominant && pullOf(iSources[*dominant], iPoint).normSq() > uniform.normSq())
		return {.source = dominant,
				.acceleration = {0.0, 0.0, 0.0},
				.gravitationalParameter = iSources[*dominant].field.getGravitationalParameter() * scale};
	return {.source = std::nullopt, .acceleration = toDouble(uniform) * scale, .gravitationalParameter = 0.0};
}

auto followArc(const RailsArc& iArc, const std::span<const FieldSource> iSources, const math::OrbitState& iRelative,
			   const double iSeconds) -> math::OrbitState {
	if (!iArc.source)
		return math::propagateUniform(iRelative, iArc.acceleration, iSeconds);
	const auto surface = static_cast<double>(
			std::max(iSources[*iArc.source].field.radius, scene::component::GravitySource::minRadius));
	// Under the surface the conic means nothing: the body rests where it is.
	if (iRelative.position.normSq() < surface * surface)
		return {.position = iRelative.position, .velocity = {0.0, 0.0, 0.0}};
	auto moved = math::propagateKepler(iRelative, iArc.gravitationalParameter, iSeconds);
	if (const double distance = moved.position.norm(); distance < surface && distance > 0.0)
		moved = {.position = moved.position * (surface / distance), .velocity = {0.0, 0.0, 0.0}};
	return moved;
}

auto predictPath(const std::span<const FieldSource> iSources, const PathSettings& iSettings,
				 const math::vec3f& iPosition, const math::vec3f& iVelocity, const uint32_t iSteps)
		-> std::vector<math::vec3f> {
	std::vector<math::vec3f> path;
	path.reserve(iSteps);
	const uint32_t subSteps = std::max(iSettings.subSteps, 1u);
	const float subSeconds = iSettings.stepSeconds / static_cast<float>(subSteps);
	math::vec3f position = iPosition;
	math::vec3f velocity = iVelocity;
	const auto flatten = [&iSettings](math::vec3f& ioVector) -> void {
		if (iSettings.plane)
			ioVector.z() = 0.f;
	};
	flatten(velocity);
	for (uint32_t step = 0; step < iSteps; ++step) {
		// The solver reads the fields once per step and keeps the force over its collision steps.
		math::vec3f acceleration = iSettings.worldGravity;
		if (iSettings.fields)
			acceleration += fieldAcceleration(iSources, iSettings.origin + toDouble(position), iSettings.self,
											  iSettings.patched);
		acceleration *= iSettings.gravityScale;
		flatten(acceleration);
		for (uint32_t sub = 0; sub < subSteps; ++sub) {
			velocity += acceleration * subSeconds;
			position += velocity * subSeconds;
		}
		path.push_back(position);
	}
	return path;
}

void gatherAirSources(const scene::Scene& iScene, std::vector<AirSource>& oAir) {
	oAir.clear();
	auto& scene = const_cast<scene::Scene&>(iScene);
	for (const auto [handle, air, id]: scene.view<scene::component::Atmosphere, scene::component::ID>().each()) {
		if (!air.enabled)
			continue;
		const scene::Entity entity{handle, &scene};
		AirSource source{.owner = id.id, .position = scene.getEntityWorldPosition(entity), .air = air};
		if (entity.hasComponent<scene::component::GravitySource>()) {
			const auto& field = entity.getComponent<scene::component::GravitySource>();
			source.radius = static_cast<double>(field.radius);
			source.surfaceGravity = static_cast<double>(field.strength);
		}
		if (entity.hasComponent<scene::component::Orbit>())
			if (const auto& orbit = entity.getComponent<scene::component::Orbit>(); orbit.enabled && orbit.m_placed)
				source.velocity = orbit.m_velocity;
		oAir.push_back(source);
	}
	std::ranges::sort(oAir, {}, [](const AirSource& iAir) -> uint64_t { return static_cast<uint64_t>(iAir.owner); });
}

auto airAt(const std::span<const AirSource> iAir, const math::vec3d& iPoint)
		-> std::optional<std::pair<size_t, double>> {
	std::optional<std::pair<size_t, double>> found;
	for (size_t index = 0; index < iAir.size(); ++index) {
		const double altitude = (iPoint - iAir[index].position).norm() - iAir[index].radius;
		if (altitude <= static_cast<double>(iAir[index].air.height) && (!found || altitude < found->second))
			found = std::pair{index, altitude};
	}
	return found;
}

auto describeOrbit(const scene::Entity& iEntity, const std::span<const FieldSource> iSources,
				   const math::OrbitState& iWorldState, const float iScale) -> std::optional<PhysicCommand::OrbitInfo> {
	const auto indexOf = [&iSources](const core::UUID iOwner) -> std::optional<size_t> {
		for (size_t index = 0; index < iSources.size(); ++index)
			if (iSources[index].owner == iOwner)
				return index;
		return std::nullopt;
	};
	if (iEntity.hasComponent<scene::component::Orbit>()) {
		const auto& orbit = iEntity.getComponent<scene::component::Orbit>();
		if (const auto source = indexOf(orbit.parent); orbit.enabled && source && isCentral(iSources[*source])) {
			const double mu = iSources[*source].field.getGravitationalParameter();
			const auto elements = orbit.getElements();
			return PhysicCommand::OrbitInfo{.source = orbit.parent,
											.elements = elements,
											.gravitationalParameter = mu,
											.sphereOfInfluence = iSources[*source].influence,
											.state = math::toOrbitState(elements, mu)};
		}
	}
	const auto source = dominantSource(iSources, iWorldState.position, iEntity.getUUID());
	if (!source)
		return std::nullopt;
	const auto& field = iSources[*source];
	const double mu = field.field.getGravitationalParameter() * static_cast<double>(iScale);
	if (mu <= 0.0)
		return std::nullopt;
	const math::OrbitState relative{.position = iWorldState.position - field.position,
									.velocity = iWorldState.velocity - field.velocity};
	return PhysicCommand::OrbitInfo{.source = field.owner,
									.elements = math::toOrbitElements(relative, mu),
									.gravitationalParameter = mu,
									.sphereOfInfluence = field.influence,
									.state = relative};
}

auto sampleOrbit(const PhysicCommand::OrbitInfo& iOrbit, const math::vec3d& iCentre, const uint32_t iPoints)
		-> std::vector<math::vec3d> {
	std::vector<math::vec3d> points;
	if (iPoints == 0 || iOrbit.gravitationalParameter <= 0.0)
		return points;
	auto elements = iOrbit.elements;
	const double e = elements.eccentricity;
	const double a = elements.semiMajorAxis;
	const double start =
			elements.isClosed() ? std::remainder(elements.meanAnomaly, 2.0 * std::numbers::pi) : elements.meanAnomaly;
	double end = start + 2.0 * std::numbers::pi;
	double limit = iOrbit.sphereOfInfluence;
	if (!elements.isClosed() && !std::isfinite(limit))
		limit = 20.0 * elements.getPeriapsis();
	if (std::isfinite(limit) && (!elements.isClosed() || elements.getApoapsis() > limit) && e > 0.0) {
		// Mean anomaly where the distance reaches the limit, on the way out.
		const double ratio = (1.0 - limit / a) / e;
		if (elements.isClosed()) {
			const double eccentric = math::acos(std::clamp(ratio, -1.0, 1.0));
			end = eccentric - e * math::sin(eccentric);
		} else {
			const double x = std::max(ratio, 1.0);
			const double hyperbolic = math::log(x + std::sqrt(x * x - 1.0));
			const double grow = math::exp(hyperbolic);
			end = e * 0.5 * (grow - 1.0 / grow) - hyperbolic;
		}
		end = std::max(end, start);
	}
	points.reserve(iPoints);
	const double span = end - start;
	for (uint32_t index = 0; index < iPoints; ++index) {
		const double t = iPoints > 1 ? static_cast<double>(index) / static_cast<double>(iPoints - 1) : 0.0;
		elements.meanAnomaly = start + span * t;
		points.push_back(iCentre + math::toOrbitState(elements, iOrbit.gravitationalParameter).position);
	}
	return points;
}

}// namespace owl::physics
