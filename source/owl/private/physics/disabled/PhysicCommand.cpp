/**
 * @file PhysicCommand.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "physics/PhysicCommand.h"

#include "physics/GravityField.h"
#include "scene/Entity.h"
#include "scene/component/PhysicBody.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// Built instead of the Jolt implementation when OWL_MODULE_PHYSICS is OFF: the API stays, nothing simulates.

namespace owl::physics {

void PhysicCommand::init([[maybe_unused]] scene::Scene& ioScene) {
	static bool sWarned = false;
	if (!sWarned) {
		OWL_CORE_WARN("Physics: Not built in (OWL_MODULE_PHYSICS=OFF), bodies stay where they are.")
		sWarned = true;
	}
}

void PhysicCommand::destroy([[maybe_unused]] scene::Scene& ioScene) {}

auto PhysicCommand::isInitialized([[maybe_unused]] const scene::Scene& iScene) -> bool { return false; }

void PhysicCommand::step([[maybe_unused]] scene::Scene& ioScene) {}

void PhysicCommand::stepSubspace([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint32_t iSubspace) {}

void PhysicCommand::writeFrameTransforms([[maybe_unused]] scene::Scene& ioScene) {}

void PhysicCommand::frame([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const core::Timestep& iTimestep) {}

auto PhysicCommand::getSettings([[maybe_unused]] const scene::Scene& iScene) -> PhysicsSettings {
	return PhysicsSettings{};
}

auto PhysicCommand::getWorkerCount([[maybe_unused]] const scene::Scene& iScene) -> uint32_t { return 0; }

auto PhysicCommand::getLastFrameStepCount([[maybe_unused]] const scene::Scene& iScene) -> uint32_t { return 0; }

auto PhysicCommand::getInterpolationAlpha([[maybe_unused]] const scene::Scene& iScene) -> float { return 1.f; }

void PhysicCommand::syncSimulatedTransforms([[maybe_unused]] scene::Scene& ioScene) {}

void PhysicCommand::shiftOrigin([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const math::vec3f& iShift) {}

auto PhysicCommand::getContacts([[maybe_unused]] const scene::Scene& iScene,
								[[maybe_unused]] const scene::Entity& iEntity) -> std::vector<Contact> {
	return {};
}

auto PhysicCommand::takeCollisionEvents([[maybe_unused]] scene::Scene& ioScene) -> std::vector<CollisionEvent> {
	return {};
}

void PhysicCommand::destroyBody([[maybe_unused]] const scene::Entity& iEntity) {}

auto PhysicCommand::setIslandTransform([[maybe_unused]] const scene::Entity& iEntity,
									   [[maybe_unused]] const math::vec3f& iPosition,
									   [[maybe_unused]] const math::vec3f& iRotation,
									   [[maybe_unused]] const math::vec3f& iVelocity) -> size_t {
	return 0;
}

void PhysicCommand::rebuildCollider([[maybe_unused]] const scene::Entity& iEntity) {}

void PhysicCommand::rebuildTilemapBody([[maybe_unused]] const scene::Entity& iEntity) {}

void PhysicCommand::impulse([[maybe_unused]] const scene::Entity& iEntity,
							[[maybe_unused]] const math::vec2f& iImpulse) {}

auto PhysicCommand::getVelocity([[maybe_unused]] const scene::Entity& iEntity) -> math::vec2f { return {0.f, 0.f}; }

void PhysicCommand::setTransform([[maybe_unused]] const scene::Entity& iEntity,
								 [[maybe_unused]] const math::vec2f& iPosition,
								 [[maybe_unused]] const float iRotation) {}

void PhysicCommand::setVelocity([[maybe_unused]] const scene::Entity& iEntity,
								[[maybe_unused]] const math::vec2f& iVelocity) {}

auto PhysicCommand::saveState([[maybe_unused]] const scene::Scene& iScene) -> std::vector<uint8_t> { return {}; }

auto PhysicCommand::restoreState([[maybe_unused]] scene::Scene& ioScene,
								 [[maybe_unused]] const std::span<const uint8_t> iState) -> bool {
	return false;
}

void PhysicCommand::impulse3D([[maybe_unused]] const scene::Entity& iEntity,
							  [[maybe_unused]] const math::vec3f& iImpulse) {}

auto PhysicCommand::getVelocity3D([[maybe_unused]] const scene::Entity& iEntity) -> math::vec3f {
	return {0.f, 0.f, 0.f};
}

void PhysicCommand::setVelocity3D([[maybe_unused]] const scene::Entity& iEntity,
								  [[maybe_unused]] const math::vec3f& iVelocity) {}

auto PhysicCommand::getAngularVelocity3D([[maybe_unused]] const scene::Entity& iEntity) -> math::vec3f {
	return {0.f, 0.f, 0.f};
}

void PhysicCommand::setAngularVelocity3D([[maybe_unused]] const scene::Entity& iEntity,
										 [[maybe_unused]] const math::vec3f& iVelocity) {}

void PhysicCommand::setTransform3D([[maybe_unused]] const scene::Entity& iEntity,
								   [[maybe_unused]] const math::vec3f& iPosition,
								   [[maybe_unused]] const math::vec3f& iRotation) {}

void PhysicCommand::setGravityScale([[maybe_unused]] const scene::Entity& iEntity,
									[[maybe_unused]] const float iScale) {}

auto PhysicCommand::getSnapshot([[maybe_unused]] const scene::Entity& iEntity) -> PhysicsSnapshot { return {}; }

void PhysicCommand::applySnapshot([[maybe_unused]] const scene::Entity& iEntity,
								  [[maybe_unused]] const PhysicsSnapshot& iSnapshot) {}

auto PhysicCommand::raycast([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const math::vec3f& iOrigin,
							[[maybe_unused]] const math::vec3f& iDirection, [[maybe_unused]] const float iDistance,
							[[maybe_unused]] const uint8_t iMask) -> std::optional<QueryHit> {
	return std::nullopt;
}

auto PhysicCommand::getPlanetPatches([[maybe_unused]] const scene::Scene& iScene,
									 [[maybe_unused]] const scene::Entity& iPlanet) -> std::vector<PlanetPatchKey> {
	return {};
}

auto PhysicCommand::shapeCast([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const QueryShape& iShape,
							  [[maybe_unused]] const math::vec3f& iOrigin,
							  [[maybe_unused]] const math::vec3f& iDirection, [[maybe_unused]] const float iDistance,
							  [[maybe_unused]] const uint8_t iMask) -> std::optional<QueryHit> {
	return std::nullopt;
}

auto PhysicCommand::overlap([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const QueryShape& iShape,
							[[maybe_unused]] const math::vec3f& iCentre, [[maybe_unused]] const uint8_t iMask)
		-> std::vector<core::UUID> {
	return {};
}

void PhysicCommand::setJointMotor([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const bool iEnabled,
								  [[maybe_unused]] const float iSpeed) {}

void PhysicCommand::setJointTarget([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const float iTarget,
								   [[maybe_unused]] const float iGain) {}

auto PhysicCommand::getJointPosition([[maybe_unused]] const scene::Entity& iEntity) -> float { return 0.f; }

auto PhysicCommand::getJointPose([[maybe_unused]] const scene::Entity& iEntity) -> std::array<float, 6> { return {}; }

auto PhysicCommand::getJointLoad([[maybe_unused]] const scene::Entity& iEntity) -> std::pair<float, float> {
	return {0.f, 0.f};
}

auto PhysicCommand::takeJointBreaks([[maybe_unused]] scene::Scene& ioScene) -> std::vector<JointBreak> { return {}; }

auto PhysicCommand::takeInvalidBodies([[maybe_unused]] scene::Scene& ioScene) -> std::vector<core::UUID> { return {}; }

void PhysicCommand::addForce([[maybe_unused]] const scene::Entity& iEntity,
							 [[maybe_unused]] const math::vec3f& iForce) {}

void PhysicCommand::addForceAtPoint([[maybe_unused]] const scene::Entity& iEntity,
									[[maybe_unused]] const math::vec3f& iForce,
									[[maybe_unused]] const math::vec3f& iPoint) {}

void PhysicCommand::addForceAtWorldPoint([[maybe_unused]] const scene::Entity& iEntity,
										 [[maybe_unused]] const math::vec3f& iForce,
										 [[maybe_unused]] const math::vec3d& iPoint) {}

void PhysicCommand::addTorque([[maybe_unused]] const scene::Entity& iEntity,
							  [[maybe_unused]] const math::vec3f& iTorque) {}

auto PhysicCommand::attach(const scene::Entity& iEntity) -> bool {
	if (iEntity && iEntity.hasComponent<scene::component::PhysicBody>())
		iEntity.getComponent<scene::component::PhysicBody>().body.part = true;
	return false;
}

void PhysicCommand::detach(const scene::Entity& iEntity) {
	if (iEntity && iEntity.hasComponent<scene::component::PhysicBody>())
		iEntity.getComponent<scene::component::PhysicBody>().body.part = false;
}

void PhysicCommand::detach(const scene::Entity& iEntity, [[maybe_unused]] const DetachOptions& iOptions) {
	detach(iEntity);
}

auto PhysicCommand::getAssemblyRoot([[maybe_unused]] const scene::Entity& iEntity) -> core::UUID {
	return core::UUID{0};
}

auto PhysicCommand::getMass([[maybe_unused]] const scene::Entity& iEntity) -> float { return 0.f; }

auto PhysicCommand::setPartMass([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const float iMass)
		-> bool {
	return false;
}

auto PhysicCommand::setOrbit([[maybe_unused]] const scene::Entity& iEntity,
							 [[maybe_unused]] const scene::RailsOrbit& iOrbit) -> bool {
	return false;
}

auto PhysicCommand::setRailsOrbit([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
								  [[maybe_unused]] const scene::RailsOrbit& iOrbit) -> bool {
	return false;
}

auto PhysicCommand::getRailsOrbit([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const uint64_t iId)
		-> std::optional<RailsState> {
	return std::nullopt;
}

void PhysicCommand::readRailsOrbits([[maybe_unused]] const scene::Scene& iScene,
									[[maybe_unused]] const std::span<const uint64_t> iIds,
									[[maybe_unused]] const std::optional<double> iTime,
									std::vector<std::optional<RailsState>>& oStates) {
	oStates.assign(iIds.size(), std::nullopt);
}

auto PhysicCommand::readRailsPath([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const uint64_t iId,
								  [[maybe_unused]] const std::span<const double> iTimes,
								  std::vector<math::OrbitState>& oStates) -> bool {
	oStates.assign(iTimes.size(), math::OrbitState{});
	return false;
}

auto PhysicCommand::setRailsThrust([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
								   [[maybe_unused]] const math::vec3d& iAcceleration,
								   [[maybe_unused]] const std::optional<double> iEnd) -> bool {
	return false;
}

auto PhysicCommand::solveTransferGrid([[maybe_unused]] const scene::Scene& iScene,
									  [[maybe_unused]] const uint64_t iFrom, [[maybe_unused]] const uint64_t iTo,
									  [[maybe_unused]] const std::span<const double> iDepartures,
									  [[maybe_unused]] const std::span<const double> iDurations)
		-> std::optional<TransferGrid> {
	return std::nullopt;
}

auto PhysicCommand::requestTrajectory([[maybe_unused]] scene::Scene& ioScene,
									  [[maybe_unused]] const scene::Entity& iEntity,
									  [[maybe_unused]] const TrajectorySettings& iSettings) -> uint64_t {
	return 0;
}

auto PhysicCommand::takeTrajectory([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iRequest,
								   [[maybe_unused]] Trajectory& oTrajectory) -> TrajectoryStatus {
	return TrajectoryStatus::Unknown;
}

auto PhysicCommand::cancelTrajectory([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iRequest)
		-> bool {
	return false;
}

auto PhysicCommand::setRailsResource([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
									 [[maybe_unused]] const std::string_view iName,
									 [[maybe_unused]] const scene::RailsResource& iResource) -> bool {
	return false;
}

auto PhysicCommand::setRailsResourceRate([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
										 [[maybe_unused]] const std::string_view iName,
										 [[maybe_unused]] const double iRate,
										 [[maybe_unused]] const std::optional<double> iTime) -> bool {
	return false;
}

auto PhysicCommand::removeRailsResource([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
										[[maybe_unused]] const std::string_view iName) -> bool {
	return false;
}

void PhysicCommand::readRailsResources([[maybe_unused]] const scene::Scene& iScene,
									   const std::span<const uint64_t> iIds,
									   [[maybe_unused]] const std::string_view iName,
									   [[maybe_unused]] const std::optional<double> iTime,
									   std::vector<std::optional<scene::RailsResource>>& oResources) {
	oResources.assign(iIds.size(), std::nullopt);
}

auto PhysicCommand::setRailsAlarm([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
								  [[maybe_unused]] const std::optional<double> iTime) -> bool {
	return false;
}

auto PhysicCommand::watchRailsShadow([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
									 [[maybe_unused]] const core::UUID iBody, [[maybe_unused]] const core::UUID iSun)
		-> bool {
	return false;
}

auto PhysicCommand::watchRailsInfluence([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId,
										[[maybe_unused]] const bool iWatched) -> bool {
	return false;
}

auto PhysicCommand::takeRailsEvent([[maybe_unused]] scene::Scene& ioScene) -> std::optional<scene::RailsEvent> {
	return std::nullopt;
}

auto PhysicCommand::getNextRailsEvent([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId)
		-> std::optional<scene::RailsEvent> {
	return std::nullopt;
}

auto PhysicCommand::removeRailsOrbit([[maybe_unused]] scene::Scene& ioScene, [[maybe_unused]] const uint64_t iId)
		-> bool {
	return false;
}

auto PhysicCommand::saveToRails([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const uint64_t iId)
		-> bool {
	return false;
}

auto PhysicCommand::spawnFromRails([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const uint64_t iId)
		-> bool {
	return false;
}

auto PhysicCommand::getCenterOfMass([[maybe_unused]] const scene::Entity& iEntity) -> math::vec3f {
	return {0.f, 0.f, 0.f};
}

auto PhysicCommand::getWorldCenterOfMass(const scene::Entity& iEntity) -> math::vec3d {
	return iEntity ? iEntity.getScene()->getEntityWorldPosition(iEntity) : math::vec3d{0.0, 0.0, 0.0};
}

auto PhysicCommand::getAssemblyParts([[maybe_unused]] const scene::Entity& iEntity) -> std::vector<scene::Entity> {
	return {};
}

void PhysicCommand::readAssembly([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const bool iAir,
								 std::vector<PartState>& oStates) {
	oStates.clear();
}

void PhysicCommand::addAssemblyForces([[maybe_unused]] const scene::Entity& iEntity,
									  [[maybe_unused]] const std::span<const math::vec3f> iForces,
									  [[maybe_unused]] const std::span<const math::vec3f> iTorques) {}

void PhysicCommand::readExposedAreas([[maybe_unused]] const scene::Entity& iEntity,
									 [[maybe_unused]] const math::vec3f& iDirection,
									 std::vector<PartExposure>& oAreas) {
	oAreas.clear();
}

auto PhysicCommand::readLoads([[maybe_unused]] const scene::Entity& iEntity, std::vector<PartLoad>& oLoads) -> bool {
	oLoads.clear();
	return false;
}

void PhysicCommand::readHeat([[maybe_unused]] const scene::Entity& iEntity, std::vector<PartHeat>& oHeats) {
	oHeats.clear();
}

void PhysicCommand::setTemperatures([[maybe_unused]] const scene::Entity& iEntity,
									[[maybe_unused]] const std::span<const double> iTemperatures) {}

void PhysicCommand::setHeatPowers([[maybe_unused]] const scene::Entity& iEntity,
								  [[maybe_unused]] const std::span<const double> iPowers) {}

void PhysicCommand::setPartLooks([[maybe_unused]] const scene::Entity& iEntity,
								 [[maybe_unused]] const std::span<const float> iGlows,
								 [[maybe_unused]] const std::span<const float> iSoots,
								 [[maybe_unused]] const std::span<const float> iFrosts) {}

auto PhysicCommand::getGravityAt(const scene::Scene& iScene, const math::vec3f& iPoint) -> math::vec3f {
	std::vector<FieldSource> sources;
	gatherFieldSources(iScene, {}, sources);
	const math::vec3d point =
			iScene.getWorldOrigin() + math::vec3d{static_cast<double>(iPoint.x()), static_cast<double>(iPoint.y()),
												  static_cast<double>(iPoint.z())};
	const auto settings = iScene.getPhysicsSettings().clamped();
	return settings.gravity + fieldAcceleration(sources, point, core::UUID{0},
												settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched);
}

auto PhysicCommand::getOrbit(const scene::Entity& iEntity) -> std::optional<OrbitInfo> {
	if (!iEntity)
		return std::nullopt;
	const auto& scene = *iEntity.getScene();
	std::vector<FieldSource> sources;
	gatherFieldSources(scene, {}, sources);
	const float scale = iEntity.hasComponent<scene::component::PhysicBody>()
								? iEntity.getComponent<scene::component::PhysicBody>().body.gravityScale
								: 1.f;
	return describeOrbit(iEntity, sources,
						 {.position = scene.getEntityWorldPosition(iEntity), .velocity = {0.0, 0.0, 0.0}}, scale);
}

auto PhysicCommand::getOrbitPath(const scene::Entity& iEntity, const uint32_t iPoints) -> std::vector<math::vec3d> {
	const auto orbit = getOrbit(iEntity);
	if (!orbit)
		return {};
	const auto& scene = *iEntity.getScene();
	const scene::Entity source = scene.findEntityByUUID(orbit->source);
	if (!source)
		return {};
	return sampleOrbit(iEntity, *orbit, scene.getEntityWorldPosition(source), std::min(iPoints, maxOrbitPathPoints));
}

auto PhysicCommand::getRegion([[maybe_unused]] const scene::Entity& iEntity) -> uint32_t { return 0; }

auto PhysicCommand::getRegionCount([[maybe_unused]] const scene::Scene& iScene) -> uint32_t { return 0; }

auto PhysicCommand::getRegionOrigin([[maybe_unused]] const scene::Scene& iScene,
									[[maybe_unused]] const uint32_t iRegion) -> std::optional<math::vec3d> {
	return std::nullopt;
}

auto PhysicCommand::getRegionAt([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const math::vec3d& iPoint)
		-> uint32_t {
	return 0;
}

auto PhysicCommand::raycastInRegion([[maybe_unused]] const scene::Scene& iScene,
									[[maybe_unused]] const uint32_t iRegion,
									[[maybe_unused]] const math::vec3d& iOrigin,
									[[maybe_unused]] const math::vec3f& iDirection,
									[[maybe_unused]] const float iDistance, [[maybe_unused]] const uint8_t iMask)
		-> std::optional<RegionHit> {
	return std::nullopt;
}

auto PhysicCommand::getFluidAt([[maybe_unused]] const scene::Scene& iScene, [[maybe_unused]] const math::vec3d& iPoint)
		-> std::optional<FluidSample> {
	return std::nullopt;
}

auto PhysicCommand::getAtmosphereAt(const scene::Scene& iScene, const math::vec3d& iPoint)
		-> std::optional<AtmosphereSample> {
	std::vector<AirSource> air;
	gatherAirSources(iScene, air);
	const auto found = airAt(air, iPoint);
	if (!found)
		return std::nullopt;
	const auto& source = air[found->first];
	return AtmosphereSample{.source = source.owner,
							.altitude = found->second,
							.density = source.air.getDensity(found->second),
							.pressure = source.air.getPressure(found->second, source.surfaceGravity)};
}

auto PhysicCommand::getWindAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> math::vec3d {
	return windAt(iScene, iPoint);
}

auto PhysicCommand::predictTrajectory(const scene::Entity& iEntity, const uint32_t iSteps) -> std::vector<math::vec3f> {
	if (!iEntity || !iEntity.hasComponent<scene::component::PhysicBody>())
		return {};
	const auto& sbody = iEntity.getComponent<scene::component::PhysicBody>().body;
	if (sbody.type != scene::SceneBody::BodyType::Dynamic)
		return {};
	const auto& scene = *iEntity.getScene();
	std::vector<FieldSource> sources;
	gatherFieldSources(scene, {}, sources);
	const auto settings = scene.getPhysicsSettings().clamped();
	const PathSettings path{.worldGravity = settings.gravity,
							.gravityScale = sbody.gravityScale,
							.fields = sbody.gravityFields,
							.plane = sbody.dimension == scene::SceneBody::Dimension::Plane,
							.stepSeconds = static_cast<float>(scene.getSimulationClock().getStepSeconds()),
							.subSteps = settings.solverSubSteps,
							.patched = settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched,
							.self = iEntity.getUUID(),
							.origin = scene.getWorldOrigin()};
	return predictPath(sources, path, scene.getWorldTransform(iEntity).translation(), {0.f, 0.f, 0.f},
					   std::min(iSteps, maxPredictionSteps));
}

auto PhysicCommand::isOnRails([[maybe_unused]] const scene::Scene& iScene) -> bool { return false; }

void PhysicCommand::setSimulated([[maybe_unused]] const scene::Entity& iEntity, [[maybe_unused]] const bool iSimulated,
								 [[maybe_unused]] const math::vec3f& iVelocity) {}

auto PhysicCommand::isSimulated([[maybe_unused]] const scene::Entity& iEntity) -> bool { return true; }

auto PhysicCommand::isFrozen([[maybe_unused]] const scene::Entity& iEntity) -> bool { return false; }

auto PhysicCommand::followRails([[maybe_unused]] const scene::Entity& iEntity, const math::vec3f& iVelocity,
								[[maybe_unused]] const float iSeconds) -> math::vec3f {
	return iVelocity;
}

auto PhysicCommand::isTouching([[maybe_unused]] const scene::Scene& iScene,
							   [[maybe_unused]] const scene::Entity& iFirst,
							   [[maybe_unused]] const scene::Entity& iSecond) -> bool {
	return false;
}

auto PhysicCommand::hasTriggerSensor([[maybe_unused]] const scene::Scene& iScene,
									 [[maybe_unused]] const scene::Entity& iEntity) -> bool {
	return false;
}

}// namespace owl::physics
