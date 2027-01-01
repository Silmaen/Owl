/**
 * @file GravityField.h
 * @author Silmaen
 * @date 06/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "math/Orbit.h"
#include "physics/PhysicCommand.h"
#include "renderer/PlanetTerrain.h"
#include "scene/component/Atmosphere.h"
#include "scene/component/GravitySource.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::physics {

/**
 * @brief
 *  A `GravitySource` of a scene, where it stands at the start of a step.
 */
struct FieldSource {
	/// UUID of the entity of the source.
	core::UUID owner;
	/// World position of the entity, in double (`Scene::getEntityWorldPosition`).
	math::vec3d position{0.0, 0.0, 0.0};
	/// Velocity of the entity: its `Orbit`'s, else its body's, zero without either.
	math::vec3d velocity{0.0, 0.0, 0.0};
	/// World position at the start of the tick: before its `Orbit` moved it, else `position`.
	math::vec3d previousPosition{0.0, 0.0, 0.0};
	/// Velocity at the start of the tick: before its `Orbit` moved it, else `velocity`.
	math::vec3d previousVelocity{0.0, 0.0, 0.0};
	/// The field.
	scene::component::GravitySource field;
	/**
	 * Radius of the sphere of influence of a point or spherical source: infinite for the heaviest, Laplace's radius
	 * around its parent for the others, bounded by `range`; 0 for a uniform field.
	 */
	double influence = 0.0;
	/// Index, among the gathered sources, of the heavier one `influence` is measured around; none for the heaviest.
	std::optional<size_t> parent{};// NOLINT(readability-redundant-member-init): designated inits omit it
};

/**
 * @brief
 *  Whether a source pulls toward its centre: a point or a ball, which can be orbited.
 * @param[in] iSource The source.
 * @return False for a uniform or an axial field.
 */
[[nodiscard]] auto isCentral(const FieldSource& iSource) -> bool;

/**
 * @brief
 *  Gravitational parameter of the central field of an entity, which the orbits on rails follow.
 * @param[in] iReference The entity.
 * @return The parameter; 0 without an enabled point or ball source.
 */
[[nodiscard]] auto railsParameterOf(const scene::Entity& iReference) -> double;

/**
 * @brief
 *  The enabled gravity sources of a scene, in UUID order so every sum runs in the same order, their spheres of
 *  influence computed.
 * @param[in] iScene The scene.
 * @param[in] iVelocityOf Velocity of the body of an entity, for the sources that move; empty for none.
 * @param[out] oSources The sources, cleared first.
 */
void gatherFieldSources(const scene::Scene& iScene, const std::function<math::vec3f(core::UUID)>& iVelocityOf,
						std::vector<FieldSource>& oSources);

/**
 * @brief
 *  Spheres of influence of the sources: the heaviest point or spherical source reaches everywhere (or its `range`);
 *  each lighter one orbits the heavier source with the smallest sphere of influence around it, and gets Laplace's
 *  radius around that parent.
 * @param[in,out] ioSources The sources; their positions and fields are read, `influence` written.
 */
void computeInfluences(std::span<FieldSource> ioSources);

/**
 * @brief
 *  The point or spherical source a point falls toward: the smallest sphere of influence holding it.
 * @param[in] iSources The sources, influences computed.
 * @param[in] iPoint The point, in world coordinates.
 * @param[in] iExclude Entity whose own field is left out.
 * @return Index of the source; none when no sphere of influence holds the point.
 */
[[nodiscard]] auto dominantSource(std::span<const FieldSource> iSources, const math::vec3d& iPoint, core::UUID iExclude)
		-> std::optional<size_t>;

/**
 * @brief
 *  Sum of the fields at a point.
 * @param[in] iSources The sources.
 * @param[in] iPoint The point, in world coordinates.
 * @param[in] iExclude Entity whose own field is left out (a planet does not pull itself).
 * @param[in] iPatched Only the uniform fields and the source whose sphere of influence holds the point
 *  (`PhysicsSettings::GravityModel::Patched`).
 * @return The acceleration, in world units per second squared.
 */
[[nodiscard]] auto fieldAcceleration(std::span<const FieldSource> iSources, const math::vec3d& iPoint,
									 core::UUID iExclude, bool iPatched = false) -> math::vec3f;

/**
 * @brief
 *  How a body moves on rails during a time warp: around the source whose sphere of influence holds it, or under the
 *  uniform pull.
 */
struct RailsArc {
	/// Index of the source the body orbits; none for the uniform pull.
	std::optional<size_t> source;
	/// Uniform pull without a source: the world gravity and the uniform fields, scaled.
	math::vec3d acceleration{0.0, 0.0, 0.0};
	/// Gravitational parameter of the orbited source, scaled.
	double gravitationalParameter = 0.0;
};

/**
 * @brief
 *  What a body follows on rails: the source whose sphere of influence holds it (`dominantSource`), or the uniform
 *  pull when that pull is stronger.
 * @param[in] iSources The sources, influences computed.
 * @param[in] iWorldGravity The world gravity of the scene.
 * @param[in] iPoint Where the body is, in world coordinates.
 * @param[in] iExclude The entity of the body.
 * @param[in] iScale Gravity factor of the body.
 * @param[in] iFields The body feels the fields.
 * @return The arc.
 */
[[nodiscard]] auto railsArc(std::span<const FieldSource> iSources, const math::vec3f& iWorldGravity,
							const math::vec3d& iPoint, core::UUID iExclude, float iScale, bool iFields) -> RailsArc;

/**
 * @brief
 *  The ground of a gravity source as the rails see it: the terrain of its `Planet` when it collides, else the sphere of
 *  its `radius`; turned by its rotation, which goes on at its angular velocity.
 */
struct RailsGround {
	/// Terrain of the planet; none for the sphere of `lowest`.
	shared<const renderer::PlanetSurface> surface;
	/// Lowest ground radius: the sea surface, or the sphere.
	double lowest = 0.0;
	/// Highest ground radius: the top of the relief.
	double highest = 0.0;
	/// World directions of the source axes at the end of the step.
	math::vec3d axisX{1.0, 0.0, 0.0};
	/// World direction of the source's Y axis at the end of the step.
	math::vec3d axisY{0.0, 1.0, 0.0};
	/// World direction of the source's Z axis at the end of the step.
	math::vec3d axisZ{0.0, 0.0, 1.0};
	/// Angular velocity of the source, in radians per second.
	math::vec3d angularVelocity{0.0, 0.0, 0.0};

	/**
	 * @brief
	 *  A world offset from the centre seen in the source frame some time before the end of the step.
	 * @param[in] iRelative The world offset from the centre.
	 * @param[in] iBeforeEnd Time before the end of the step, in seconds.
	 * @return The offset in the source frame.
	 */
	[[nodiscard]] auto toLocal(const math::vec3d& iRelative, double iBeforeEnd) const -> math::vec3d;

	/**
	 * @brief
	 *  An offset of the source frame seen in the world at the end of the step.
	 * @param[in] iLocal The offset in the source frame.
	 * @return The world offset from the centre.
	 */
	[[nodiscard]] auto toWorld(const math::vec3d& iLocal) const -> math::vec3d;

	/**
	 * @brief
	 *  Radius of the ground under a direction of the source frame.
	 * @param[in] iLocal A direction of the source frame (any length).
	 * @return The ground radius.
	 */
	[[nodiscard]] auto radiusAt(const math::vec3d& iLocal) const -> double;
};

/**
 * @brief
 *  The ground of each source of a scene, in the order of the sources.
 * @param[in] iScene The scene.
 * @param[in] iSources The gathered sources.
 * @param[out] oGrounds The grounds, cleared first.
 */
void gatherRailsGrounds(const scene::Scene& iScene, std::span<const FieldSource> iSources,
						std::vector<RailsGround>& oGrounds);

/**
 * @brief
 *  A span of time along an arc, with how far its ends are from the centre of the source.
 */
struct RailsSpan {
	/// Start of the span, in seconds since the epoch.
	double from = 0.0;
	/// End of the span (the end of the step), in seconds since the epoch.
	double to = 0.0;
	/// Distance from the centre at the start.
	double fromDistance = 0.0;
	/// Distance from the centre at the end; 0 when the arc goes under the sphere of the source.
	double toDistance = 0.0;
};

/**
 * @brief
 *  The first time an arc around a source meets its ground, within a span of time: the coarse samples find where the
 *  body goes under the top of the relief, then a march finer than the relief finds the ground.
 * @param[in] iArc The arc, around a source.
 * @param[in] iEpoch The state at the epoch of the arc, relative to the source.
 * @param[in] iElements The orbit elements of the epoch state.
 * @param[in] iSpan The span searched.
 * @param[in] iGround The ground of the source.
 * @param[in] iLift Height of the body's centre over the ground when it rests, in metres.
 * @return The time since the epoch when the body touches the ground; none when it does not in the span.
 */
[[nodiscard]] auto findLanding(const RailsArc& iArc, const math::OrbitState& iEpoch,
							   const math::OrbitElements& iElements, const RailsSpan& iSpan, const RailsGround& iGround,
							   double iLift) -> std::optional<double>;

/**
 * @brief
 *  Carry a state relative to the orbited source along an arc; a body reaching the surface of the source stops on it.
 * @param[in] iArc The arc.
 * @param[in] iSources The sources of the arc.
 * @param[in] iRelative The state, relative to the source for an orbit, absolute for the uniform pull.
 * @param[in] iSeconds Duration.
 * @return The state after the duration, in the same frame.
 */
[[nodiscard]] auto followArc(const RailsArc& iArc, std::span<const FieldSource> iSources,
							 const math::OrbitState& iRelative, double iSeconds) -> math::OrbitState;

/**
 * @brief
 *  What a trajectory prediction integrates.
 */
struct PathSettings {
	/// The world gravity of the scene.
	math::vec3f worldGravity{0.f, -9.81f, 0.f};
	/// Gravity factor of the body.
	float gravityScale = 1.f;
	/// The body feels the fields.
	bool fields = true;
	/// A 2D body: the motion stays in its XY plane.
	bool plane = false;
	/// Duration of a fixed step.
	float stepSeconds = 1.f / 60.f;
	/// Collision steps inside a fixed step, as the solver integrates them.
	uint32_t subSteps = 1;
	/// The patched gravity model (`fieldAcceleration`).
	bool patched = false;
	/// Entity of the body, its own field left out.
	core::UUID self;
	/// World position of the scene origin: the positions integrated are relative to it.
	math::vec3d origin{0.0, 0.0, 0.0};
};

/**
 * @brief
 *  Future positions of a body under the fields, integrated like the solver does, collisions ignored.
 * @param[in] iSources The sources, considered still.
 * @param[in] iSettings What is integrated.
 * @param[in] iPosition Start position, relative to the scene origin.
 * @param[in] iVelocity Start velocity.
 * @param[in] iSteps Number of fixed steps.
 * @return The position after each step, relative to the scene origin.
 */
[[nodiscard]] auto predictPath(std::span<const FieldSource> iSources, const PathSettings& iSettings,
							   const math::vec3f& iPosition, const math::vec3f& iVelocity, uint32_t iSteps)
		-> std::vector<math::vec3f>;

/**
 * @brief
 *  An `Atmosphere` of a scene, where its entity stands.
 */
struct AirSource {
	/**
	 * @brief
	 *  Velocity of the air at a point: the entity's plus its turn plus the authored wind (`Atmosphere::getWind`),
	 *  kept along the surface over a `GravitySource`.
	 * @param[in] iPoint The world point.
	 * @return The world velocity of the air there.
	 */
	[[nodiscard]] auto windAt(const math::vec3d& iPoint) const -> math::vec3d;

	/// UUID of the entity of the atmosphere.
	core::UUID owner;
	/// World position of the entity.
	math::vec3d position{0.0, 0.0, 0.0};
	/// Velocity of the entity: its `Orbit`'s, zero otherwise.
	math::vec3d velocity{0.0, 0.0, 0.0};
	/// Angular velocity of the entity, its `Spin`'s: the air turns with it.
	math::vec3d angularVelocity{0.0, 0.0, 0.0};
	/// Radius of the surface: the `radius` of the `GravitySource` of the entity, 0 without one.
	double radius = 0.0;
	/// Pull at the surface: the `strength` of the `GravitySource` of the entity, 0 without one.
	double surfaceGravity = 0.0;
	/// Time of the scene the gusts are drawn at, in seconds.
	double seconds = 0.0;
	/// The air.
	scene::component::Atmosphere air;
};

/**
 * @brief
 *  The enabled atmospheres of a scene, in UUID order.
 * @param[in] iScene The scene.
 * @param[out] oAir The atmospheres, cleared first.
 */
void gatherAirSources(const scene::Scene& iScene, std::vector<AirSource>& oAir);

/**
 * @brief
 *  Velocity of the air at a point (`AirSource::windAt` of the atmosphere `airAt` picks), without gathering a list.
 * @param[in] iScene The scene.
 * @param[in] iPoint The point, in world coordinates.
 * @return The world velocity of the air; zero outside every atmosphere.
 */
[[nodiscard]] auto windAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> math::vec3d;

/**
 * @brief
 *  The air at a point: the atmosphere of lowest altitude whose top is above the point.
 * @param[in] iAir The atmospheres.
 * @param[in] iPoint The point, in world coordinates.
 * @return Index of the atmosphere and the altitude of the point over its surface; none outside every atmosphere.
 */
[[nodiscard]] auto airAt(std::span<const AirSource> iAir, const math::vec3d& iPoint)
		-> std::optional<std::pair<size_t, double>>;

/**
 * @brief
 *  The orbit of an entity: around the parent of its `Orbit`, else around the source whose sphere of influence holds
 *  its world state.
 * @param[in] iEntity The entity.
 * @param[in] iSources The sources, influences computed.
 * @param[in] iWorldState World state of the entity, for an entity without `Orbit`.
 * @param[in] iScale Gravity factor of the body.
 * @return The orbit; none without a source.
 */
[[nodiscard]] auto describeOrbit(const scene::Entity& iEntity, std::span<const FieldSource> iSources,
								 const math::OrbitState& iWorldState, float iScale)
		-> std::optional<PhysicCommand::OrbitInfo>;

/**
 * @brief
 *  Points along an orbit from where the body is: the whole ellipse, or the arc up to where it leaves a sphere of
 *  influence (a hyperbola without one stops at twenty periapsis distances). An entity moved by its `Orbit` goes round
 *  its ellipse whatever the reach of its parent.
 * @param[in] iEntity The entity on the orbit.
 * @param[in] iOrbit The orbit.
 * @param[in] iCentre World position of the source.
 * @param[in] iPoints Number of points.
 * @return World positions.
 */
[[nodiscard]] auto sampleOrbit(const scene::Entity& iEntity, const PhysicCommand::OrbitInfo& iOrbit,
							   const math::vec3d& iCentre, uint32_t iPoints) -> std::vector<math::vec3d>;

}// namespace owl::physics
