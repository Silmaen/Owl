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
#include "physics/VectorPrecision.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/ID.h"
#include "scene/component/Orbit.h"
#include "scene/component/Planet.h"
#include "scene/component/Spin.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <utility>

namespace owl::physics {

namespace {

auto pullOf(const FieldSource& iSource, const math::vec3d& iPoint) -> math::vec3f {
	return iSource.field.getAcceleration(toFloat(iPoint - iSource.position));
}

// Whether an arc goes through its periapsis between two times since its epoch; true when that cannot be told.
auto passesPeriapsis(const math::OrbitElements& iElements, const double iGravitationalParameter, const double iFrom,
					 const double iTo) -> bool {
	// Near the parabola the mean anomaly does not tell where the periapsis is.
	constexpr double parabolicBand = 1e-6;
	const double motion = iElements.getMeanMotion(iGravitationalParameter);
	if (motion <= 0.0 || std::abs(iElements.eccentricity - 1.0) < parabolicBand)
		return true;
	const double from = iElements.meanAnomaly + motion * iFrom;
	const double to = iElements.meanAnomaly + motion * iTo;
	if (!iElements.isClosed())
		return from <= 0.0 && to >= 0.0;
	constexpr double turn = 2.0 * std::numbers::pi;
	return std::ceil(from / turn) * turn <= to;
}

}// namespace

auto isCentral(const FieldSource& iSource) -> bool {
	return iSource.field.type != scene::component::GravitySource::Type::Uniform &&
		   iSource.field.type != scene::component::GravitySource::Type::Axial;
}

auto railsParameterOf(const scene::Entity& iReference) -> double {
	if (!iReference || !iReference.hasComponent<scene::component::GravitySource>())
		return 0.0;
	const auto& source = iReference.getComponent<scene::component::GravitySource>();
	if (!source.enabled || source.type == scene::component::GravitySource::Type::Uniform ||
		source.type == scene::component::GravitySource::Type::Axial)
		return 0.0;
	return source.getGravitationalParameter();
}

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
		ioSources[index].parent.reset();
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
		source.parent = parent;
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

auto RailsGround::toLocal(const math::vec3d& iRelative, const double iBeforeEnd) const -> math::vec3d {
	math::vec3d world = iRelative;
	// Some time before the end the source had turned less: turn the offset forward to the frame of the end.
	if (const double rate = angularVelocity.norm(); rate > 0.0 && iBeforeEnd != 0.0) {
		const math::vec3d axis = angularVelocity / rate;
		const double angle = rate * iBeforeEnd;
		const double c = math::cos(angle);
		const double s = math::sin(angle);
		world = iRelative * c + (axis ^ iRelative) * s + axis * ((axis * iRelative) * (1.0 - c));
	}
	return {world * axisX, world * axisY, world * axisZ};
}

auto RailsGround::toWorld(const math::vec3d& iLocal) const -> math::vec3d {
	return axisX * iLocal.x() + axisY * iLocal.y() + axisZ * iLocal.z();
}

auto RailsGround::radiusAt(const math::vec3d& iLocal) const -> double {
	if (!surface)
		return lowest;
	const double norm = iLocal.norm();
	if (norm <= 0.0)
		return lowest;
	return surface->getSurfaceRadius(iLocal / norm);
}

void gatherRailsGrounds(const scene::Scene& iScene, const std::span<const FieldSource> iSources,
						std::vector<RailsGround>& oGrounds) {
	oGrounds.clear();
	auto& scene = const_cast<scene::Scene&>(iScene);
	for (const auto& source: iSources) {
		RailsGround ground;
		ground.lowest = static_cast<double>(std::max(source.field.radius, scene::component::GravitySource::minRadius));
		ground.highest = ground.lowest;
		if (const scene::Entity entity = scene.findEntityByUUID(source.owner); entity) {
			const auto frame = scene::component::getPlanetFrame(iScene, entity);
			ground.axisX = frame.axisX;
			ground.axisY = frame.axisY;
			ground.axisZ = frame.axisZ;
			if (entity.hasComponent<scene::component::Spin>())
				ground.angularVelocity = entity.getComponent<scene::component::Spin>().getAngularVelocity();
			if (entity.hasComponent<scene::component::Planet>()) {
				if (auto& planet = entity.getComponent<scene::component::Planet>(); planet.collision.enabled) {
					ground.surface = planet.getSurface();
					if (ground.surface) {
						ground.lowest = ground.surface->getMinSurfaceRadius();
						ground.highest = ground.surface->getMaxSurfaceRadius();
					}
				}
			}
		}
		oGrounds.push_back(std::move(ground));
	}
}

auto findLanding(const RailsArc& iArc, const math::OrbitState& iEpoch, const math::OrbitElements& iElements,
				 const RailsSpan& iSpan, const RailsGround& iGround, const double iLift) -> std::optional<double> {
	// Samples finding where the body goes under the top of the relief.
	constexpr uint32_t coarseSamples = 64;
	// Halvings of a bracketed crossing: well under a millimetre on any step.
	constexpr uint32_t halvings = 48;
	// Most march steps through the relief in one step on rails.
	constexpr double maxMarchSteps = 8192.0;
	const double from = iSpan.from;
	const double to = iSpan.to;
	if (!iArc.source || to <= from)
		return std::nullopt;
	const double mu = iArc.gravitationalParameter;
	const double top = iGround.highest + iLift;
	if (iElements.getPeriapsis() > top)
		return std::nullopt;
	const auto stateAt = [&](const double iTime) -> math::OrbitState {
		return math::propagateKepler(iEpoch, mu, iTime);
	};
	const auto under = [&](const double iTime) -> bool {
		const math::vec3d relative = stateAt(iTime).position;
		return relative.norm() <= iGround.radiusAt(iGround.toLocal(relative, to - iTime)) + iLift;
	};
	const auto bisect = [&](double ioAbove, double ioBelow, const auto& iIsBelow) -> double {
		for (uint32_t step = 0; step < halvings; ++step) {
			const double middle = 0.5 * (ioAbove + ioBelow);
			if (iIsBelow(middle))
				ioBelow = middle;
			else
				ioAbove = middle;
		}
		return ioBelow;
	};
	const auto underTop = [&](const double iTime) -> bool { return stateAt(iTime).position.norm() <= top; };
	double entry = from;
	const bool startsUnder = iSpan.fromDistance <= top;
	// Off the periapsis the distance is monotonic: a step that does not pass it is nearest the centre at an end.
	if (!startsUnder && iSpan.toDistance > top && !passesPeriapsis(iElements, mu, from, to))
		return std::nullopt;
	if (!startsUnder) {
		std::optional<double> found;
		double previous = from;
		for (uint32_t sample = 1; sample <= coarseSamples; ++sample) {
			const double time = from + (to - from) * static_cast<double>(sample) / coarseSamples;
			if (underTop(time)) {
				found = bisect(previous, time, underTop);
				break;
			}
			previous = time;
		}
		if (!found)
			return std::nullopt;
		entry = *found;
	}
	if (under(entry))
		return entry;
	// The march moves the body by a quarter of the relief at most per step.
	const double band = std::max(top - (iGround.lowest + iLift), 1.0);
	const double speed = std::max(stateAt(entry).velocity.norm(), 1e-3);
	const double step = std::max(band / (4.0 * speed), (to - entry) / maxMarchSteps);
	double before = entry;
	while (before < to) {
		const double time = std::min(before + step, to);
		if (under(time))
			return bisect(before, time, under);
		before = time;
	}
	return std::nullopt;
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

namespace {
auto airSourceOf(scene::Scene& ioScene, const entt::entity iHandle, const scene::component::Atmosphere& iAir,
				 const core::UUID iOwner) -> AirSource {
	const scene::Entity entity{iHandle, &ioScene};
	AirSource source{.owner = iOwner,
					 .position = ioScene.getEntityWorldPosition(entity),
					 .seconds = ioScene.getRuntimeSeconds(),
					 .air = iAir};
	if (entity.hasComponent<scene::component::GravitySource>()) {
		const auto& field = entity.getComponent<scene::component::GravitySource>();
		source.radius = static_cast<double>(field.radius);
		source.surfaceGravity = static_cast<double>(field.strength);
	}
	if (entity.hasComponent<scene::component::Orbit>())
		if (const auto& orbit = entity.getComponent<scene::component::Orbit>(); orbit.enabled && orbit.m_placed)
			source.velocity = orbit.m_velocity;
	if (entity.hasComponent<scene::component::Spin>())
		source.angularVelocity = entity.getComponent<scene::component::Spin>().getAngularVelocity();
	return source;
}
}// namespace

void gatherAirSources(const scene::Scene& iScene, std::vector<AirSource>& oAir) {
	oAir.clear();
	auto& scene = const_cast<scene::Scene&>(iScene);
	for (const auto [handle, air, id]: scene.view<scene::component::Atmosphere, scene::component::ID>().each()) {
		if (air.enabled)
			oAir.push_back(airSourceOf(scene, handle, air, id.id));
	}
	std::ranges::sort(oAir, {}, [](const AirSource& iAir) -> uint64_t { return static_cast<uint64_t>(iAir.owner); });
}

auto windAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> math::vec3d {
	auto& scene = const_cast<scene::Scene&>(iScene);
	std::optional<AirSource> best;
	double bestAltitude = 0.0;
	for (const auto [handle, air, id]: scene.view<scene::component::Atmosphere, scene::component::ID>().each()) {
		if (!air.enabled)
			continue;
		auto source = airSourceOf(scene, handle, air, id.id);
		const double altitude = (iPoint - source.position).norm() - source.radius;
		if (altitude > static_cast<double>(air.height))
			continue;
		// The lowest air wins, the smallest owner breaking a tie.
		if (!best || std::pair{altitude, static_cast<uint64_t>(source.owner)} <
							 std::pair{bestAltitude, static_cast<uint64_t>(best->owner)}) {
			bestAltitude = altitude;
			best = source;
		}
	}
	return best ? best->windAt(iPoint) : math::vec3d{0.0, 0.0, 0.0};
}

auto AirSource::windAt(const math::vec3d& iPoint) const -> math::vec3d {
	const math::vec3d offset = iPoint - position;
	math::vec3d result = velocity + (angularVelocity ^ offset);
	if (!air.hasWind())
		return result;
	const double distance = offset.norm();
	math::vec3d authored = air.getWind(distance - radius, offset, seconds);
	if (radius > 0.0 && distance > 0.0) {
		const math::vec3d up = offset / distance;
		authored -= up * (authored * up);
	}
	return result + authored;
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

auto sampleOrbit(const scene::Entity& iEntity, const PhysicCommand::OrbitInfo& iOrbit, const math::vec3d& iCentre,
				 const uint32_t iPoints) -> std::vector<math::vec3d> {
	std::vector<math::vec3d> points;
	if (iPoints == 0 || iOrbit.gravitationalParameter <= 0.0)
		return points;
	auto elements = iOrbit.elements;
	const double e = elements.eccentricity;
	const double a = elements.semiMajorAxis;
	const double start =
			elements.isClosed() ? std::remainder(elements.meanAnomaly, 2.0 * std::numbers::pi) : elements.meanAnomaly;
	double end = start + 2.0 * std::numbers::pi;
	const bool driven = iEntity.hasComponent<scene::component::Orbit>() &&
						iEntity.getComponent<scene::component::Orbit>().enabled &&
						iEntity.getComponent<scene::component::Orbit>().parent == iOrbit.source;
	double limit = driven ? std::numeric_limits<double>::infinity() : iOrbit.sphereOfInfluence;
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
