/**
 * @file PhysicCommand.h
 * @author Silmaen
 * @date 12/27/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/Orbit.h"
#include "math/quaternion.h"
#include "math/vectors.h"
#include "physics/OrbitPlanning.h"
#include "physics/PhysicsSettings.h"
#include "physics/PlanetCollision.h"
#include "scene/Entity.h"
#include "scene/PhysicsSnapshot.h"
#include "scene/RailsLedger.h"
#include "scene/Scene.h"
#include "scene/SceneBody.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @brief
 *  Namespace for phyisics management.
 */
namespace owl::physics {
/**
 * @brief
 *  How `PhysicCommand::detach` takes a part out of its assembly.
 */
struct DetachOptions {
	bool subtree = false;///< The parts of the same assembly below the part in the hierarchy leave with it as one body.
};

/**
 * @brief
 *  One part of a `PhysicCommand::detach` of several parts, and how it leaves.
 */
struct DetachRequest {
	scene::Entity part;///< The part.
	DetachOptions options;///< How it leaves its assembly.
};

/**
 * @brief
 *  Physics of the scenes: each scene owns its Jolt world (2D bodies locked to the XY plane), created by `init()` and reached through the
 *  scene (scene-level calls) or the entity (body calls).
 */
class OWL_API PhysicCommand final {
public:
	PhysicCommand() = delete;

	~PhysicCommand() = delete;

	PhysicCommand(const PhysicCommand&) = delete;

	PhysicCommand(PhysicCommand&&) = delete;

	auto operator=(const PhysicCommand&) -> PhysicCommand& = delete;

	auto operator=(PhysicCommand&&) -> PhysicCommand& = delete;

	/**
	 * @brief
	 *  Create the physical world of a scene, replacing the one it already has.
	 *
	 * The world belongs to the scene: several scenes simulate side by side, and the scene destructor
	 * destroys it. From then on the bodies follow their components: a `PhysicBody` added while running gets
	 * its body at the next `step()`, and removing a `PhysicBody`, `Tilemap`, raycast door or pushwall
	 * component (or its entity) destroys the matching body.
	 * @param[in,out] ioScene The scene whose world is created.
	 */
	static void init(scene::Scene& ioScene);

	/**
	 * @brief
	 *  Destroy the world of a scene. Does nothing when the scene has none.
	 * @param[in,out] ioScene The scene whose world is destroyed.
	 */
	static void destroy(scene::Scene& ioScene);

	/**
	 * @brief
	 *  Check if a scene has a physical world.
	 * @param[in] iScene The scene to check.
	 * @return True if its world exists.
	 */
	[[nodiscard]] static auto isInitialized(const scene::Scene& iScene) -> bool;

	/**
	 * @brief
	 *  Run one fixed step of a scene's world, of the tick duration of its simulation clock.
	 *
	 * Bodies of the `PhysicBody` components added since the last step are created first. The begun contacts are
	 * gathered for `takeCollisionEvents()`; the entity transforms are left as they are (`writeFrameTransforms()`,
	 * `syncSimulatedTransforms()`). The `owl.physics` system calls it once per tick of `Scene::onUpdateRuntime()`.
	 * @param[in,out] ioScene The scene whose world is stepped.
	 */
	static void step(scene::Scene& ioScene);

	/**
	 * @brief
	 *  Run one fixed step of a subspace: the physics region holding the bodies with its `Subspace` component, apart
	 *  from the base world, which `step` runs. The poses of its bodies are written to the entities at once.
	 * @param[in,out] ioScene The scene whose world is stepped.
	 * @param[in] iSubspace The subspace, above 0 (the base subspace is `step`).
	 */
	static void stepSubspace(scene::Scene& ioScene, uint32_t iSubspace);

	/**
	 * @brief
	 *  Write the bodies' poses into the entity transforms for drawing.
	 *
	 * With interpolation on, the poses are blended between the last two steps by the alpha of the scene's simulation
	 * clock, so a frame without a step still moves them; without it, the poses of the last step are written when a
	 * step ran since the previous call. Also sets `getLastFrameStepCount()` and `getInterpolationAlpha()`.
	 * @param[in,out] ioScene The scene whose transforms are written.
	 */
	static void writeFrameTransforms(scene::Scene& ioScene);

	/**
	 * @brief
	 *  Advance the world of a scene by one rendered frame, outside of the scene's systems.
	 *
	 * The frame duration is given to the scene's simulation clock (`Scene::getSimulationClock()`), which runs as
	 * many fixed steps as it holds, at most `maxTicksPerFrame` (the excess time is dropped); then
	 * `writeFrameTransforms()`. The contact events of all the steps are gathered, a pair being reported at most once
	 * per frame. `Scene::onUpdateRuntime()` does not use it: it advances the clock itself and steps per tick.
	 * @param[in,out] ioScene The scene whose world is stepped.
	 * @param[in] iTimestep The duration of the rendered frame.
	 */
	static void frame(scene::Scene& ioScene, const core::Timestep& iTimestep);

	/**
	 * @brief
	 *  Settings of the running world of a scene.
	 * @param[in] iScene The scene.
	 * @return The clamped settings read from the scene at `init()`, or the defaults when it has no world.
	 */
	[[nodiscard]] static auto getSettings(const scene::Scene& iScene) -> PhysicsSettings;

	/**
	 * @brief
	 *  Number of threads running the physics solver of a scene.
	 * @param[in] iScene The scene.
	 * @return 1 for the single-threaded solver, the task pool size when multi-threaded, 0 without a world.
	 */
	[[nodiscard]] static auto getWorkerCount(const scene::Scene& iScene) -> uint32_t;

	/**
	 * @brief
	 *  Number of fixed steps run before the last `writeFrameTransforms()` (or `frame()`) call on a scene.
	 * @param[in] iScene The scene.
	 * @return The step count, 0 without a world.
	 */
	[[nodiscard]] static auto getLastFrameStepCount(const scene::Scene& iScene) -> uint32_t;

	/**
	 * @brief
	 *  Blend factor used for the transforms written by the last `writeFrameTransforms()` call on a scene.
	 * @param[in] iScene The scene.
	 * @return The alpha of the scene's simulation clock, in [0, 1); 1 when interpolation is off.
	 */
	[[nodiscard]] static auto getInterpolationAlpha(const scene::Scene& iScene) -> float;

	/**
	 * @brief
	 *  Write the state of the last fixed step, not the interpolated one, into the entity transforms.
	 *
	 * Used before serialising a running scene (save game) so the saved positions match the saved
	 * velocities. The next `writeFrameTransforms()` writes interpolated transforms again.
	 * @param[in,out] ioScene The scene whose transforms are written.
	 */
	static void syncSimulatedTransforms(scene::Scene& ioScene);

	/**
	 * @brief
	 *  Move every body of the scene's world back by a shift of the world origin.
	 *
	 * Velocities, contacts and sleep are kept, and the two poses the interpolation blends move too, so the next frame
	 * draws the bodies where they were. A body in space moves by the whole shift, a body of the plane in (x, y) only.
	 * `Scene::shiftWorldOrigin()` calls it.
	 * @param[in,out] ioScene The scene whose bodies move.
	 * @param[in] iShift Displacement of the world origin, in world units.
	 */
	static void shiftOrigin(scene::Scene& ioScene, const math::vec3f& iShift);

	/**
	 * @brief
	 *  Two entities whose bodies started or stopped touching during a physics step.
	 */
	struct CollisionEvent {
		/// UUID of the first entity of the pair.
		core::UUID entityA;
		/// UUID of the second entity of the pair.
		core::UUID entityB;
		/// True when the bodies stopped touching (`on_collision_exit`, `on_trigger_exit`).
		bool ended = false;
		/// True when one of the bodies is a sensor (`on_trigger_enter`, `on_trigger_exit`).
		bool sensor = false;
	};

	/**
	 * @brief
	 *  A contact that began between two colliders: which part touched what, where and how hard.
	 */
	struct Contact {
		/// The part of the entity asked for that touched: the entity itself, or a part of its assembly.
		scene::Entity part;
		/// What it touched: an entity, or the part of another assembly.
		scene::Entity other;
		/// First point of the contact, in the world.
		math::vec3f point{0.f, 0.f, 0.f};
		/// Normal of the contact, from `part` toward `other`.
		math::vec3f normal{0.f, 0.f, 0.f};
		/// Speed at which the two closed along the normal, in metres per second.
		float speed = 0.f;
		/// Impulse that stops that approach for the two masses, rotation aside, in newton seconds.
		float impulse = 0.f;
	};

	/**
	 * @brief
	 *  The contacts an entity or a part of its assembly began during the steps of the last frame, sensors aside.
	 * @param[in] iScene The scene.
	 * @param[in] iEntity The entity: the root of an assembly lists the contacts of all its parts.
	 * @return The contacts, in the order of the steps; empty without a world or a frame with no step.
	 */
	[[nodiscard]] static auto getContacts(const scene::Scene& iScene, const scene::Entity& iEntity)
			-> std::vector<Contact>;

	/**
	 * @brief
	 *  Hand over the collisions that began or ended during the steps since the last call on a scene, and clear them.
	 *
	 * Built from the contacts Jolt adds and removes. A pair begins once when its first contact begins and ends when
	 * its last one ends: contacts between further shapes of the same two entities (tilemap cells) report nothing more.
	 * A pair that ends and begins again within one frame reports nothing; a body destroyed while touching ends its
	 * pairs.
	 * @param[in,out] ioScene The scene.
	 * @return The events in the order they happened, sorted by body within a step: the same order on every run and
	 *  worker count.
	 */
	[[nodiscard]] static auto takeCollisionEvents(scene::Scene& ioScene) -> std::vector<CollisionEvent>;

	/**
	 * @brief
	 *  Whether the bodies of two entities touch now, a sensor and the body inside it included.
	 * @param[in] iScene The scene.
	 * @param[in] iFirst One entity.
	 * @param[in] iSecond The other.
	 * @return True while at least one contact between them lasts; false without a world.
	 */
	[[nodiscard]] static auto isTouching(const scene::Scene& iScene, const scene::Entity& iFirst,
										 const scene::Entity& iSecond) -> bool;

	/**
	 * @brief
	 *  Whether the `Trigger` of an entity is a sensor of the world.
	 *
	 * `init()` gives a kinematic sensor, in the dimension of the primary player's body, to every `Trigger` that has no
	 * `PhysicBody` and is not a timer, when that player has a body: the trigger then reads its overlap with the
	 * player from the contacts. The sensor follows its entity; its contacts are no `CollisionEvent`, the trigger calls
	 * its scripts itself.
	 * @param[in] iScene The scene.
	 * @param[in] iEntity The entity of the trigger.
	 * @return True when it has a sensor.
	 */
	[[nodiscard]] static auto hasTriggerSensor(const scene::Scene& iScene, const scene::Entity& iEntity) -> bool;

	/**
	 * @brief
	 *  What a ray or a moving shape met first.
	 */
	struct QueryHit {
		/// UUID of the entity of the body met.
		core::UUID entity;
		/// Contact point, in the world.
		math::vec3f point{0.f, 0.f, 0.f};
		/// Surface normal at the point, out of the body met.
		math::vec3f normal{0.f, 0.f, 0.f};
		/// Distance travelled to the hit.
		float distance = 0.f;
	};

	/**
	 * @brief
	 *  The terrain patches a planet has in a scene's world: the static colliders streamed around the dynamic bodies
	 *  near its ground (`Planet::collision`).
	 * @param[in] iScene The scene.
	 * @param[in] iPlanet The planet entity.
	 * @return The patch keys in order, none without a world or without collision.
	 */
	[[nodiscard]] static auto getPlanetPatches(const scene::Scene& iScene, const scene::Entity& iPlanet)
			-> std::vector<PlanetPatchKey>;

	/**
	 * @brief
	 *  A sphere (a disc in the XY plane) or a box, for the shape casts and overlap queries.
	 */
	struct QueryShape {
		/// A sphere of radius `halfExtents.x`, or a box of `halfExtents` (a 2D box is one unit deep).
		bool sphere = true;
		/// Radius of the sphere, half size of the box.
		math::vec3f halfExtents{0.5f, 0.5f, 0.5f};
		/// Euler angles of the box, in radians (only Z for a 2D query).
		math::vec3f rotation{0.f, 0.f, 0.f};
	};

	/**
	 * @brief
	 *  The first body a ray meets in a scene's world, sensors ignored.
	 *
	 * A 2D query is a 3D one in the plane z = 0: it meets the 2D bodies and the 3D ones crossing the plane. With layer
	 * 0 in the mask, the ground of the planets with collision stops the ray too, wherever it is (the hit names the
	 * planet entity).
	 * @param[in] iScene The scene.
	 * @param[in] iOrigin Start of the ray.
	 * @param[in] iDirection Direction of the ray (normalized here).
	 * @param[in] iDistance Length of the ray.
	 * @param[in] iMask Collision layers looked at, one bit per layer.
	 * @return The hit, none when nothing is met or the scene has no world.
	 */
	[[nodiscard]] static auto raycast(const scene::Scene& iScene, const math::vec3f& iOrigin,
									  const math::vec3f& iDirection, float iDistance,
									  uint8_t iMask = scene::SceneBody::allLayers) -> std::optional<QueryHit>;

	/**
	 * @brief
	 *  The first body a shape meets when it moves through a scene's world, sensors ignored.
	 * @param[in] iScene The scene.
	 * @param[in] iShape The shape.
	 * @param[in] iOrigin Start position of the shape centre.
	 * @param[in] iDirection Direction of the move (normalized here).
	 * @param[in] iDistance Length of the move.
	 * @param[in] iMask Collision layers looked at, one bit per layer.
	 * @return The hit, none when nothing is met or the scene has no world.
	 */
	[[nodiscard]] static auto shapeCast(const scene::Scene& iScene, const QueryShape& iShape,
										const math::vec3f& iOrigin, const math::vec3f& iDirection, float iDistance,
										uint8_t iMask = scene::SceneBody::allLayers) -> std::optional<QueryHit>;

	/**
	 * @brief
	 *  The entities whose bodies overlap a shape in a scene's world, sensors ignored.
	 * @param[in] iScene The scene.
	 * @param[in] iShape The shape.
	 * @param[in] iCentre Position of the shape centre.
	 * @param[in] iMask Collision layers looked at, one bit per layer.
	 * @return The entities, sorted by body, each once.
	 */
	[[nodiscard]] static auto overlap(const scene::Scene& iScene, const QueryShape& iShape, const math::vec3f& iCentre,
									  uint8_t iMask = scene::SceneBody::allLayers) -> std::vector<core::UUID>;

	/**
	 * @brief
	 *  Run or stop the motor of the hinge or slider joint of an entity (`component::PhysicJoint`).
	 * @param[in] iEntity The entity with the joint.
	 * @param[in] iEnabled Whether the motor runs.
	 * @param[in] iSpeed Target speed, radians or units per second.
	 */
	static void setJointMotor(const scene::Entity& iEntity, bool iEnabled, float iSpeed);

	/**
	 * @brief
	 *  Hold the hinge or slider joint of an entity at a position, as a servo: a spring of the given frequency pulls
	 *  it to the target, within the `motorForce` of the joint.
	 * @param[in] iEntity The entity with the joint.
	 * @param[in] iTarget Target angle (radians) or position.
	 * @param[in] iGain Stiffness: the frequency of the spring, in Hz.
	 */
	static void setJointTarget(const scene::Entity& iEntity, float iTarget, float iGain = 2.f);

	/**
	 * @brief
	 *  Angle of the hinge joint of an entity from its rest pose, or position of its slider.
	 * @param[in] iEntity The entity with the joint.
	 * @return The angle in radians or the position; 0 for another joint or without one.
	 */
	[[nodiscard]] static auto getJointPosition(const scene::Entity& iEntity) -> float;

	/**
	 * @brief
	 *  Offset of a six-degree-of-freedom joint of an entity from the pose it was built in, in the frame of the joint.
	 * @param[in] iEntity The entity with the joint.
	 * @return Three translations and three rotation angles (radians); zeros for another joint or without one.
	 */
	[[nodiscard]] static auto getJointPose(const scene::Entity& iEntity) -> std::array<float, 6>;

	/**
	 * @brief
	 *  Load the joint of an entity held in the last collision step, as its break thresholds measure it.
	 * @param[in] iEntity The entity with the joint.
	 * @return The force in newtons and the torque in newton metres; zeros without a built joint.
	 */
	[[nodiscard]] static auto getJointLoad(const scene::Entity& iEntity) -> std::pair<float, float>;

	/**
	 * @brief
	 *  A joint broken by its load (`SceneJoint::breakForce`, `breakTorque`).
	 */
	struct JointBreak {
		/// UUID of the entity carrying the joint.
		core::UUID entity;
		/// UUID of the entity it joined, 0 for the world.
		core::UUID connected;
		/// Force the joint held when it broke, in newtons.
		float force = 0.f;
		/// Torque the joint held when it broke, in newton metres.
		float torque = 0.f;
	};

	/**
	 * @brief
	 *  Hand over and clear the joints broken during the steps (`on_joint_break`).
	 * @param[in,out] ioScene The scene.
	 * @return The broken joints, in the order they broke.
	 */
	[[nodiscard]] static auto takeJointBreaks(scene::Scene& ioScene) -> std::vector<JointBreak>;

	/**
	 * @brief
	 *  Hand over and clear the bodies found with a pose that is not finite (NaN, infinite) after a step: each one is
	 *  put back at its last finite pose with no velocity and logged once, so it does not spread into the world
	 *  (`on_physics_invalid`).
	 * @param[in,out] ioScene The scene.
	 * @return The entities of those bodies, in the order they were found.
	 */
	[[nodiscard]] static auto takeInvalidBodies(scene::Scene& ioScene) -> std::vector<core::UUID>;

	/**
	 * @brief
	 *  Push the body of an entity with a force over the next step: at its centre of mass, or at the entity for a part
	 *  of an assembly (a thruster turns the assembly it pushes).
	 * @param[in] iEntity The entity; a static body is left alone.
	 * @param[in] iForce The force, in newtons (a 2D body keeps X and Y).
	 */
	static void addForce(const scene::Entity& iEntity, const math::vec3f& iForce);

	/**
	 * @brief
	 *  Push the body of an entity with a force applied at a world point over the next step: off the centre of mass, it
	 *  also turns the body.
	 * @param[in] iEntity The entity; a static body is left alone.
	 * @param[in] iForce The force, in newtons (a 2D body keeps X and Y).
	 * @param[in] iPoint The point where it applies, in scene coordinates (relative to `Scene::getWorldOrigin`, to the
	 *  origin of its region for a body in a physics region); `addForceAtWorldPoint` takes world coordinates.
	 */
	static void addForceAtPoint(const scene::Entity& iEntity, const math::vec3f& iForce, const math::vec3f& iPoint);

	/**
	 * @brief
	 *  Push the body of an entity with a force applied at a point given in world coordinates, in double: the point is
	 *  brought into the frame of the physics world holding the body (the floating origin, or the origin of its region).
	 * @param[in] iEntity The entity; a static body is left alone.
	 * @param[in] iForce The force, in newtons (a 2D body keeps X and Y).
	 * @param[in] iPoint The point where it applies, in world coordinates (as `Scene::getEntityWorldPosition`).
	 */
	static void addForceAtWorldPoint(const scene::Entity& iEntity, const math::vec3f& iForce,
									 const math::vec3d& iPoint);

	/**
	 * @brief
	 *  Turn the body of an entity with a torque over the next step.
	 * @param[in] iEntity The entity; a static body is left alone.
	 * @param[in] iTorque The torque, in newton metres (a 2D body keeps Z).
	 */
	static void addTorque(const scene::Entity& iEntity, const math::vec3f& iTorque);

	/**
	 * @brief
	 *  Merge the collider of an entity into the body of its nearest ancestor with a `PhysicBody` (`SceneBody::part`):
	 *  its own body goes, the assembly's mass, centre of mass and inertia are recomputed, its joints move to the
	 *  assembly.
	 * @param[in] iEntity The entity with a `PhysicBody`.
	 * @return False without an ancestor body of the same dimension (the entity keeps its own body).
	 */
	static auto attach(const scene::Entity& iEntity) -> bool;

	/**
	 * @brief
	 *  Take a part out of its assembly: it gets a body of its own, moving at the speed its point had, and the assembly
	 *  is rebuilt without it.
	 * @param[in] iEntity The part.
	 */
	static void detach(const scene::Entity& iEntity);

	/**
	 * @brief
	 *  Take a part out of its assembly with the options given: with `subtree`, the parts of the same assembly below it
	 *  in the hierarchy leave with it as one body, whose mass, centre of mass and inertia come from them, and the
	 *  assembly left behind is rebuilt without them.
	 * @param[in] iEntity The part.
	 * @param[in] iOptions How the part leaves.
	 */
	static void detach(const scene::Entity& iEntity, const DetachOptions& iOptions);

	/**
	 * @brief
	 *  Take several parts out of their assemblies at once, each with its options: every assembly left behind is rebuilt
	 *  once, after the last part left; each part flies on at the speed its point had before the release.
	 * @param[in] iRequests The parts and how each leaves, in order (a part already released by an earlier one in its
	 *  subtree leaves that new body).
	 */
	static void detach(std::span<const DetachRequest> iRequests);

	/**
	 * @brief
	 *  Get the entity whose body carries a part.
	 * @param[in] iEntity The entity.
	 * @return The root of its assembly, 0 when the entity is not a merged part.
	 */
	[[nodiscard]] static auto getAssemblyRoot(const scene::Entity& iEntity) -> core::UUID;

	/**
	 * @brief
	 *  Get the mass of the body an entity moves (the whole assembly for a part).
	 * @param[in] iEntity The entity.
	 * @return The mass, 0 for a static or kinematic body or without a world.
	 */
	[[nodiscard]] static auto getMass(const scene::Entity& iEntity) -> float;

	/**
	 * @brief
	 *  Set the mass of one collider of an assembly (or of a lone body): the density of that collider is scaled to reach
	 *  it, the mass, centre of mass and inertia of the whole body follow, and its velocity is kept.
	 * @param[in] iEntity The part, or the root of the assembly.
	 * @param[in] iMass The mass of the collider alone, in kilograms, above zero.
	 * @return False without a world, a `PhysicBody` or a positive mass.
	 */
	static auto setPartMass(const scene::Entity& iEntity, float iMass) -> bool;

	/**
	 * @brief
	 *  Get the centre of mass of the body an entity moves (the whole assembly for a part).
	 * @param[in] iEntity The entity.
	 * @return The centre of mass in scene coordinates (relative to `Scene::getWorldOrigin`, to the origin of its region
	 *  for a body in a physics region), the origin without a body; `getWorldCenterOfMass` gives world coordinates.
	 */
	[[nodiscard]] static auto getCenterOfMass(const scene::Entity& iEntity) -> math::vec3f;

	/**
	 * @brief
	 *  Get the centre of mass of the body an entity moves (the whole assembly for a part), in world coordinates.
	 * @param[in] iEntity The entity.
	 * @return The centre of mass in double, as `Scene::getEntityWorldPosition` measures a position; the world position
	 *  of the entity without a body.
	 */
	[[nodiscard]] static auto getWorldCenterOfMass(const scene::Entity& iEntity) -> math::vec3d;

	/**
	 * @brief
	 *  Get the root of the assembly of an entity, then its parts: the order `readAssembly` and `addAssemblyForces` use.
	 * @param[in] iEntity The root or any part of the assembly; a body without parts gives itself alone.
	 * @return The root first, then the parts in a stable order; empty without a world or a `PhysicBody`.
	 */
	[[nodiscard]] static auto getAssemblyParts(const scene::Entity& iEntity) -> std::vector<scene::Entity>;

	/**
	 * @brief
	 *  The state of one part of an assembly, in world coordinates, as `readAssembly` gives it.
	 */
	struct PartState {
		/// The part.
		scene::Entity part;
		/// World position, in double (as `Scene::getEntityWorldPosition`).
		math::vec3d position{0.0, 0.0, 0.0};
		/// World orientation.
		math::quat orientation{1.f, 0.f, 0.f, 0.f};
		/// Velocity of the assembly at the part, in metres per second; for the root, that of the centre of mass.
		math::vec3f velocity{0.f, 0.f, 0.f};
		/// Density of the air at the part, in kilograms per cubic metre; 0 outside every atmosphere.
		double airDensity = 0.0;
		/// Velocity of the air at the part, in metres per second (`getWindAt`).
		math::vec3d wind{0.0, 0.0, 0.0};
		/// Velocity of the assembly at the place of the part, in metres per second, for the root too.
		math::vec3f placeVelocity{0.f, 0.f, 0.f};
	};

	/**
	 * @brief
	 *  Read every part of an assembly at once: its world pose and the velocity of the assembly at its place. The
	 *  `velocity` of the root is that of the centre of mass; `placeVelocity` is at the place of each part, root too.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[in] iAir Also sample the air density and the wind at each part.
	 * @param[out] oStates The states, in the order of `getAssemblyParts` (its storage is reused).
	 */
	static void readAssembly(const scene::Entity& iEntity, bool iAir, std::vector<PartState>& oStates);

	/**
	 * @brief
	 *  Push the parts of an assembly over the next step in one call: each force applies at its part, so the assembly
	 *  turns as with `addForce` on each part, and each torque adds to the assembly's.
	 * @param[in] iEntity The root or any part of the assembly; a static body is left alone.
	 * @param[in] iForces Force at each part, in newtons, in the order of `getAssemblyParts` (a shorter list leaves the
	 *  last parts alone).
	 * @param[in] iTorques Torque of each part, in newton metres, in the same order (may be empty).
	 */
	static void addAssemblyForces(const scene::Entity& iEntity, std::span<const math::vec3f> iForces,
								  std::span<const math::vec3f> iTorques);

	/**
	 * @brief
	 *  The load through the link between a part of an assembly and the part it hangs from, as `readLoads` gives it.
	 */
	struct PartLoad {
		/// The part.
		scene::Entity part;
		/// Index, in the list, of the part it is linked to: its nearest ancestor in the assembly; 0 for the root.
		size_t parent = 0;
		/// Force that part applies on this one, in newtons, in world axes; zero for the root.
		math::vec3f force{0.f, 0.f, 0.f};
		/// Torque that part applies on this one, taken at the place of this one, in newton metres, in world axes.
		math::vec3f torque{0.f, 0.f, 0.f};
	};

	/**
	 * @brief
	 *  Read the force and the torque through each link of an assembly during the last step: what holds a part to its
	 *  parent, from the forces given to the parts, the contacts, the joints and the motion of the body.
	 *
	 * The first call asks for the measure, which the next step makes; it goes on while the loads are read, and stops
	 * after 120 steps without a call: an assembly nobody asks about costs nothing. A force on a part is its own; the
	 * gravity, the drag area and the buoyancy pull every part alike and load no link. The contacts and the joints are
	 * shared by the smallest forces that give their sum. Impulses and velocities set by hand are left out. The loads
	 * of a body that sleeps, is held or is on rails stay those of its last step in the solver.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[out] oLoads The loads, in the order of `getAssemblyParts` (its storage is reused).
	 * @return False while nothing is measured yet: every load is then zero. A lone body has no load.
	 */
	static auto readLoads(const scene::Entity& iEntity, std::vector<PartLoad>& oLoads) -> bool;

	/**
	 * @brief
	 *  What one part of an assembly shows along a direction, as `readExposedAreas` gives it.
	 */
	struct PartExposure {
		/// The part.
		scene::Entity part;
		/// Area reached by the flow or the light, in square metres: what no other part hides.
		float area = 0.f;
		/// Area of the whole outline of the part, hidden or not, in square metres.
		float silhouette = 0.f;
	};

	/**
	 * @brief
	 *  Measure the area each part of an assembly shows along a direction: to the wind (nothing behind a shield) or to
	 *  the sun (the panels).
	 *
	 * The parts are drawn in an orthographic raster of 128 x 128 pixels fitted to the assembly, on the processor, and
	 * their pixels counted: a part is measured to about one 128th of the size of the assembly. A part has the shape of
	 * the mesh of its `MeshRenderer`, else of its collider. The result is kept until the direction, rounded to a grid
	 * of about 3 degrees in the frame of the root, or the assembly changes.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[in] iDirection The way the wind blows or the light goes, in world axes (any length).
	 * @param[out] oAreas The areas, in the order of `getAssemblyParts` (its storage is reused); empty without a body or
	 *  with a null direction.
	 */
	static void readExposedAreas(const scene::Entity& iEntity, const math::vec3f& iDirection,
								 std::vector<PartExposure>& oAreas);

	/**
	 * @brief
	 *  The heat of one part of an assembly, as `readHeat` gives it.
	 */
	struct PartHeat {
		/// The part.
		scene::Entity part;
		/// The part has a `ThermalPart`.
		bool thermal = false;
		/// Its temperature, in kelvins; 0 without the component.
		double temperature = 0.0;
		/// Heat given to it by `setHeatPowers` or its component, in watts.
		double power = 0.0;
	};

	/**
	 * @brief
	 *  Read the temperatures of the parts of an assembly (`scene::component::ThermalPart`) at once.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[out] oHeats The heat of each part, in the order of `getAssemblyParts` (its storage is reused).
	 */
	static void readHeat(const scene::Entity& iEntity, std::vector<PartHeat>& oHeats);

	/**
	 * @brief
	 *  Write the temperatures of the parts of an assembly at once.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[in] iTemperatures Temperature of each part, in kelvins, in the order of `getAssemblyParts`; a part without
	 *  `ThermalPart`, an entry that is not above 0 and the parts past the end of the list are left alone.
	 */
	static void setTemperatures(const scene::Entity& iEntity, std::span<const double> iTemperatures);

	/**
	 * @brief
	 *  Write the heat given to the parts of an assembly (`ThermalPart::power`) at once; it stays until it is written
	 *  again.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[in] iPowers Heat of each part, in watts, in the order of `getAssemblyParts`; a part without `ThermalPart`,
	 *  an entry that is not finite and the parts past the end of the list are left alone.
	 */
	static void setHeatPowers(const scene::Entity& iEntity, std::span<const double> iPowers);

	/**
	 * @brief
	 *  Write the look of the parts of an assembly (`scene::component::PartLook`) at once, a part without the component
	 *  getting it with its first value above 0.
	 *
	 * Each list is in the order of `getAssemblyParts`, its values from 0 to 1. An empty list leaves that value of every
	 * part alone; an entry that is not finite and the parts past the end of a list are left alone too.
	 * @param[in] iEntity The root or any part of the assembly.
	 * @param[in] iGlows Glow of each part.
	 * @param[in] iSoots Soot of each part.
	 * @param[in] iFrosts Frost of each part.
	 */
	static void setPartLooks(const scene::Entity& iEntity, std::span<const float> iGlows, std::span<const float> iSoots,
							 std::span<const float> iFrosts);

	/**
	 * @brief
	 *  Snapshot of the simulation of a scene's world, for rewind and rollback.
	 *
	 * Holds every body (pose, velocities, sleep), the contact cache and the touching pairs of the collision events: a
	 * `restoreState()` followed by the same steps gives the same world, bit for bit, and the same events. The bytes are
	 * for this process only: not a save format.
	 * @param[in] iScene The scene.
	 * @return The state, empty when the scene has no world.
	 */
	[[nodiscard]] static auto saveState(const scene::Scene& iScene) -> std::vector<uint8_t>;

	/**
	 * @brief
	 *  Put back a state of `saveState()` into a scene's world, which must hold the same bodies as when it was saved.
	 *
	 * The entity transforms follow at the next `writeFrameTransforms()`; the collisions not yet taken are dropped.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iState The state.
	 * @return False without a world, or when the bodies changed since the save (the world is then left as it was
	 * partly restored: restore another state or call `init()`).
	 */
	[[nodiscard]] static auto restoreState(scene::Scene& ioScene, std::span<const uint8_t> iState) -> bool;

	/**
	 * @brief
	 *  Remove the physics bodies owned by an entity (PhysicBody, tilemap, raycast door or pushwall body).
	 *
	 * Component removal already does it; this drops the bodies of an entity that stays in the scene. No-op
	 * when the entity's scene has no world or the entity owns no body.
	 * @param[in] iEntity The entity whose bodies are removed.
	 */
	static void destroyBody(const scene::Entity& iEntity);

	/**
	 * @brief
	 *  Build the static colliders of the `Tilemap` of an entity again, from the cells its asset holds now.
	 *
	 * No-op when the entity's scene has no world.
	 * @param[in] iEntity The entity carrying the tilemap.
	 */
	static void rebuildTilemapBody(const scene::Entity& iEntity);

	/**
	 * @brief
	 *  Build the collider of the body of an entity again, in place: a hull or a mesh collider follows the mesh its
	 *  `MeshRenderer` shows now (a runtime mesh changed by `mesh.update`); the velocity of the body is kept.
	 *
	 * The root of an assembly rebuilds the colliders of all its parts; no-op without a world or a body.
	 * @param[in] iEntity The entity carrying the body.
	 */
	static void rebuildCollider(const scene::Entity& iEntity);

	/**
	 * @brief
	 *  Apply an impulsion to the given entity (if Entity supports it).
	 * @param iEntity The Entity where to apply impulse.
	 * @param iImpulse The impulse force and direction.
	 */
	static void impulse(const scene::Entity& iEntity, const math::vec2f& iImpulse);

	/**
	 * @brief
	 *  Get the velocity of the given entity; for a part of an assembly, the velocity of the assembly at the part.
	 * @param iEntity The entity to check.
	 * @return The entity velocity or null.
	 */
	static auto getVelocity(const scene::Entity& iEntity) -> math::vec2f;

	/**
	 * @brief
	 *  Set the transform (position and rotation) of the given entity's physics body.
	 * @param iEntity The entity to modify.
	 * @param iPosition The new position.
	 * @param iRotation The new rotation angle (radians).
	 */
	static void setTransform(const scene::Entity& iEntity, const math::vec2f& iPosition, float iRotation);

	/**
	 * @brief
	 *  Set the linear velocity of the given entity's physics body.
	 * @param iEntity The entity to modify.
	 * @param iVelocity The new velocity.
	 */
	static void setVelocity(const scene::Entity& iEntity, const math::vec2f& iVelocity);

	/**
	 * @brief
	 *  Apply an impulse in space to the given entity's body; a 2D body takes its X and Y only.
	 * @param[in] iEntity The entity.
	 * @param[in] iImpulse The impulse.
	 */
	static void impulse3D(const scene::Entity& iEntity, const math::vec3f& iImpulse);

	/**
	 * @brief
	 *  Linear velocity in space of the given entity's body; for a part of an assembly, the velocity of the assembly at
	 *  the place of the part.
	 * @param[in] iEntity The entity.
	 * @return The velocity (Z is 0 for a 2D body), zero without a moving body.
	 */
	[[nodiscard]] static auto getVelocity3D(const scene::Entity& iEntity) -> math::vec3f;

	/**
	 * @brief
	 *  Set the linear velocity in space of the given entity's body; a 2D body takes its X and Y only.
	 * @param[in] iEntity The entity.
	 * @param[in] iVelocity The velocity.
	 */
	static void setVelocity3D(const scene::Entity& iEntity, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Angular velocity of the given entity's body (its assembly's for a part), in radians per second around the world
	 *  axes.
	 * @param[in] iEntity The entity.
	 * @return The angular velocity (X and Y are 0 for a 2D body), zero without a moving body.
	 */
	[[nodiscard]] static auto getAngularVelocity3D(const scene::Entity& iEntity) -> math::vec3f;

	/**
	 * @brief
	 *  Set the angular velocity of the given entity's body; a 2D body takes its Z only.
	 * @param[in] iEntity The entity.
	 * @param[in] iVelocity The angular velocity, radians per second around the world axes.
	 */
	static void setAngularVelocity3D(const scene::Entity& iEntity, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Move the given entity's body in space; a 2D body takes X, Y and the rotation around Z only.
	 * @param[in] iEntity The entity.
	 * @param[in] iPosition The world position.
	 * @param[in] iRotation The world rotation, Euler angles in radians (as `math::Transform`).
	 */
	static void setTransform3D(const scene::Entity& iEntity, const math::vec3f& iPosition,
							   const math::vec3f& iRotation);

	/**
	 * @brief
	 *  Move the body of an entity and every body joined to it, through its joints and theirs, as one: the group keeps
	 *  the poses of its bodies relative to one another (joints, servos and their states stay as they are) and takes
	 *  one velocity.
	 *
	 * The group follows the `PhysicJoint`s of the entities and of their joint holders; the parts of an assembly move
	 * with their root. Interpolation snaps to the new poses.
	 * @param[in] iEntity An entity of the group: its body is placed at the given pose.
	 * @param[in] iPosition Its new world position, in scene coordinates.
	 * @param[in] iRotation Its new world rotation, Euler angles in radians (as `math::Transform`).
	 * @param[in] iVelocity Linear velocity given to every body of the group; their spins turn with the group.
	 * @return The number of bodies moved, 0 without a world or a 3D body.
	 */
	static auto setIslandTransform(const scene::Entity& iEntity, const math::vec3f& iPosition,
								   const math::vec3f& iRotation, const math::vec3f& iVelocity) -> size_t;

	/**
	 * @brief
	 *  Set the gravity scale of the given dynamic body. A value of 0
	 * cancels gravity for that body without changing its mass; useful for
	 * top-down characters that share a 2D world with platformer scenes.
	 * @param iEntity The entity to modify (must have a dynamic PhysicBody).
	 * @param iScale The new gravity scale (1 = full world gravity, 0 = none).
	 */
	static void setGravityScale(const scene::Entity& iEntity, float iScale);

	/**
	 * @brief
	 *  Gravity at a point of a scene: the world gravity plus the fields of the enabled `GravitySource`s.
	 *
	 * Read from the components, with or without a running world.
	 * @param[in] iScene The scene.
	 * @param[in] iPoint The point, in world units.
	 * @return The acceleration a body of gravity scale 1 feels there, in world units per second squared.
	 */
	[[nodiscard]] static auto getGravityAt(const scene::Scene& iScene, const math::vec3f& iPoint) -> math::vec3f;

	/**
	 * @brief
	 *  Future positions of the body of an entity under the gravity, one per fixed step, collisions ignored.
	 *
	 * Integrated as the solver does, from the body's position and velocity in a running world, from the entity's
	 * position at rest otherwise; the sources are taken where they stand.
	 * @param[in] iEntity The entity with a `PhysicBody`.
	 * @param[in] iSteps Number of fixed steps, at most `maxPredictionSteps`.
	 * @return The positions, empty without a dynamic body.
	 */
	[[nodiscard]] static auto predictTrajectory(const scene::Entity& iEntity, uint32_t iSteps)
			-> std::vector<math::vec3f>;

	/// Highest accepted step count of `predictTrajectory()`.
	static constexpr uint32_t maxPredictionSteps = 100000;

	/**
	 * @brief
	 *  Predict a trajectory on a worker: several moving gravity sources, burns by date, the drag of the air and what is
	 *  met on the way.
	 *
	 * Everything is copied from the scene at the call, the state of the entity included: what changes afterwards is not
	 * seen. The sources move along their `Orbit`, the others straight at their velocity; the spheres of influence keep
	 * the radius they have at the call. The result waits for `takeTrajectory`, a few frames later: the frame it comes at
	 * depends on the machine, so the simulation must not depend on it. The requests are cancelled with the physical world
	 * of the scene. Without a scheduler (`Scene::getTaskScheduler`) the prediction is computed by the call.
	 * @param[in,out] ioScene The scene, its physical world running.
	 * @param[in] iEntity The body, or an entity on an `Orbit`; none when `TrajectorySettings::start` is given.
	 * @param[in] iSettings What is predicted.
	 * @return The id of the request; 0 when refused, or when 64 results wait to be read.
	 */
	[[nodiscard]] static auto requestTrajectory(scene::Scene& ioScene, const scene::Entity& iEntity,
												const TrajectorySettings& iSettings) -> uint64_t;

	/**
	 * @brief
	 *  Take the result of `requestTrajectory` when it is ready; the request is then forgotten.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iRequest The id of the request.
	 * @param[out] oTrajectory The trajectory, written when ready.
	 * @return Where the request stands.
	 */
	[[nodiscard]] static auto takeTrajectory(scene::Scene& ioScene, uint64_t iRequest, Trajectory& oTrajectory)
			-> TrajectoryStatus;

	/**
	 * @brief
	 *  Give up a request of `requestTrajectory`.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iRequest The id of the request.
	 * @return False for an unknown id.
	 */
	static auto cancelTrajectory(scene::Scene& ioScene, uint64_t iRequest) -> bool;

	/**
	 * @brief
	 *  The orbit of a body around the source whose sphere of influence holds it.
	 */
	struct OrbitInfo {
		/// Entity of the orbited source.
		core::UUID source;
		/// The elements of the orbit, in the Y-up frame (`math::OrbitFrame`).
		math::OrbitElements elements;
		/// Gravitational parameter of the source, scaled by the gravity factor of the body.
		double gravitationalParameter = 0.0;
		/// Radius of the sphere of influence of the source; infinity for the heaviest.
		double sphereOfInfluence = 0.0;
		/// State of the body relative to the source, in double.
		math::OrbitState state;
	};

	/**
	 * @brief
	 *  The orbit an entity follows: a dynamic body around the source whose sphere of influence holds it (its exact
	 *  arc during a time warp), an entity with an `Orbit` around its parent.
	 * @param[in] iEntity The entity.
	 * @return The orbit; none without a point or spherical source holding the entity.
	 */
	[[nodiscard]] static auto getOrbit(const scene::Entity& iEntity) -> std::optional<OrbitInfo>;

	/**
	 * @brief
	 *  Points along the orbit of an entity (`getOrbit`), from where it is: a whole ellipse, or the arc up to where it
	 *  leaves the sphere of influence of its source.
	 * @param[in] iEntity The entity.
	 * @param[in] iPoints Number of points, at most `maxOrbitPathPoints`.
	 * @return World positions, in double; empty without an orbit.
	 */
	[[nodiscard]] static auto getOrbitPath(const scene::Entity& iEntity, uint32_t iPoints) -> std::vector<math::vec3d>;

	/// Highest accepted point count of `getOrbitPath()`.
	static constexpr uint32_t maxOrbitPathPoints = 4096;

	/**
	 * @brief
	 *  A rails orbit (`scene::RailsOrbit`) read at the present time of the scene.
	 */
	struct RailsState {
		/// Entity orbited.
		core::UUID reference;
		/// The elements advanced to the present time.
		math::OrbitElements elements;
		/// Position and velocity relative to the reference.
		math::OrbitState relative;
		/// World position, in double: the reference's plus the relative one.
		math::vec3d position{0.0, 0.0, 0.0};
		/// World velocity, in double: the reference's plus the relative one.
		math::vec3d velocity{0.0, 0.0, 0.0};
	};

	/**
	 * @brief
	 *  Keep an orbit without a body under an id, carried along its arc by the rails clock of the scene.
	 *
	 * The record is saved with the scene. It replaces the one of the same id, whose resources, alarm and watched events
	 * are kept; the events are those of the new orbit from `epoch` on, or from now when none was waiting.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record, chosen by the caller.
	 * @param[in] iOrbit The orbit: reference entity, elements at `epoch` (`Scene::getRailsTime()` for now).
	 * @return False for an eccentricity of exactly 1 or a non-positive-axis ellipse.
	 */
	static auto setRailsOrbit(scene::Scene& ioScene, uint64_t iId, const scene::RailsOrbit& iOrbit) -> bool;

	/**
	 * @brief
	 *  Read a rails orbit at the present time of the scene (`Scene::getRailsTime()`).
	 * @param[in] iScene The scene.
	 * @param[in] iId The id of the record.
	 * @return The state, none for an unknown id or a reference without an enabled central `GravitySource`.
	 */
	[[nodiscard]] static auto getRailsOrbit(const scene::Scene& iScene, uint64_t iId) -> std::optional<RailsState>;

	/**
	 * @brief
	 *  Read several rails orbits in one pass, each at a time of the rails clock; a reference shared by several records
	 *  is looked up once.
	 *
	 * The elements are carried to the time read. The place and the velocity of the reference are those of the present
	 * time of the scene whatever the time read: the orbit is read at that time, around the reference as it is now.
	 * @param[in] iScene The scene.
	 * @param[in] iIds The ids of the records.
	 * @param[in] iTime The rails time to read at, `Scene::getRailsTime()` when none.
	 * @param[out] oStates One entry per id, in order, cleared first: the state, none for an unknown id or a reference
	 *  without an enabled central field.
	 */
	static void readRailsOrbits(const scene::Scene& iScene, std::span<const uint64_t> iIds, std::optional<double> iTime,
								std::vector<std::optional<RailsState>>& oStates);

	/**
	 * @brief
	 *  Read one rails orbit at many times of the rails clock, relative to its reference.
	 * @param[in] iScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iTimes The rails times to read at.
	 * @param[out] oStates One state per time, in order, relative to the reference; zeros when the read fails.
	 * @return False for an unknown id or a reference without an enabled central field.
	 */
	static auto readRailsPath(const scene::Scene& iScene, uint64_t iId, std::span<const double> iTimes,
							  std::vector<math::OrbitState>& oStates) -> bool;

	/**
	 * @brief
	 *  Burn an engine on a rails orbit: a constant acceleration in the axes of the orbit from now on, during the time
	 *  warps too, replacing the burn it had.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iAcceleration Acceleration along the velocity, along the normal of the orbit and away from the centre
	 *  (`scene::RailsOrbit::thrust`), in world units per second squared; zero stops the engine.
	 * @param[in] iEnd Time of the rails clock the engine stops at; none to burn until the next call.
	 * @return False for an unknown id, a reference without an enabled central field or an acceleration that is not finite.
	 */
	static auto setRailsThrust(scene::Scene& ioScene, uint64_t iId, const math::vec3d& iAcceleration,
							   std::optional<double> iEnd = std::nullopt) -> bool;

	/**
	 * @brief
	 *  Transfers from one rails orbit to another for every departure time and duration, solved on the workers and on the
	 *  calling thread: arcs of less than one revolution turning the way of the first orbit.
	 * @param[in] iScene The scene.
	 * @param[in] iFrom The id of the record left.
	 * @param[in] iTo The id of the record joined, around the same reference.
	 * @param[in] iDepartures Departure times, on the rails clock.
	 * @param[in] iDurations Times of flight, in seconds.
	 * @return The grid; none for an unknown id, two references, a reference without an enabled central field or more than
	 *  `maxTransferCells` transfers.
	 */
	[[nodiscard]] static auto solveTransferGrid(const scene::Scene& iScene, uint64_t iFrom, uint64_t iTo,
												std::span<const double> iDepartures, std::span<const double> iDurations)
			-> std::optional<TransferGrid>;

	/// Most transfers of `solveTransferGrid()`.
	static constexpr size_t maxTransferCells = 262'144;

	/**
	 * @brief
	 *  Forget a rails orbit, its resources and its events.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @return False when there was none.
	 */
	static auto removeRailsOrbit(scene::Scene& ioScene, uint64_t iId) -> bool;

	/**
	 * @brief
	 *  Give a rails orbit a resource, or replace the one of the same name: an amount changing at a constant rate, read
	 *  in closed form. Saved with the record.
	 *
	 * `takeRailsEvent` tells when it gets empty or full; an event of the replaced resource not taken yet is dropped.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iName Name of the resource, not empty.
	 * @param[in] iResource The amount at `epoch` (`Scene::getRailsTime()` for now), kept within the capacity, and its
	 *  rate.
	 * @return False for an unknown id, an empty name or values that are no numbers.
	 */
	static auto setRailsResource(scene::Scene& ioScene, uint64_t iId, std::string_view iName,
								 const scene::RailsResource& iResource) -> bool;

	/**
	 * @brief
	 *  Change the rate of a resource from a time on, its amount going on from there.
	 *
	 * An event of the resource before that time and not taken yet is dropped.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iName Name of the resource.
	 * @param[in] iRate Change per second of the rails clock.
	 * @param[in] iTime Time of the rails clock of the change, now when none: the date of an event answers it exactly. A
	 *  time before the last change counts as that change.
	 * @return False for an unknown id or resource, or a rate that is no number.
	 */
	static auto setRailsResourceRate(scene::Scene& ioScene, uint64_t iId, std::string_view iName, double iRate,
									 std::optional<double> iTime = std::nullopt) -> bool;

	/**
	 * @brief
	 *  Take a resource off a rails orbit.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iName Name of the resource.
	 * @return False when there was none.
	 */
	static auto removeRailsResource(scene::Scene& ioScene, uint64_t iId, std::string_view iName) -> bool;

	/**
	 * @brief
	 *  Read a resource of several rails orbits at a time of the rails clock.
	 * @param[in] iScene The scene.
	 * @param[in] iIds The ids of the records.
	 * @param[in] iName Name of the resource.
	 * @param[in] iTime The time to read at, `Scene::getRailsTime()` when none.
	 * @param[out] oResources One entry per id, in order, cleared first: the resource, its amount and its `epoch` at
	 *  that time; none for an unknown id or a record without it.
	 */
	static void readRailsResources(const scene::Scene& iScene, std::span<const uint64_t> iIds, std::string_view iName,
								   std::optional<double> iTime,
								   std::vector<std::optional<scene::RailsResource>>& oResources);

	/**
	 * @brief
	 *  Set the alarm of a rails orbit: `takeRailsEvent` gives it once at its date.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iTime Date on the rails clock, replacing the one set before; none to forget it.
	 * @return False for an unknown id or a date that is no number.
	 */
	static auto setRailsAlarm(scene::Scene& ioScene, uint64_t iId, std::optional<double> iTime) -> bool;

	/**
	 * @brief
	 *  Watch a rails orbit enter and leave the shadow of a body: where the body hides the centre of the sun.
	 *
	 * The bodies follow their `Orbit` from where they are, and stand still without one. A change of them is seen at the
	 * next search, made after each event of the watch, and after 256 places looked at without one.
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iBody The entity casting the shadow, a sphere of the radius of its `Planet`, else of its central
	 *  `GravitySource`; 0 stops the watch.
	 * @param[in] iSun The entity of the directional light; 0 for the sun of the body (`component::getPlanetSun`).
	 * @return False for an unknown id, a record without a central field to orbit, a body without a sphere or no sun.
	 */
	static auto watchRailsShadow(scene::Scene& ioScene, uint64_t iId, core::UUID iBody, core::UUID iSun = core::UUID{0})
			-> bool;

	/**
	 * @brief
	 *  Watch a rails orbit enter and leave spheres of influence: the one of its reference, and those of the sources the
	 *  reference holds.
	 *
	 * The orbit stays around its reference: the game sets another one at the date of the event (`setRailsOrbit`).
	 * @param[in,out] ioScene The scene.
	 * @param[in] iId The id of the record.
	 * @param[in] iWatched False stops the watch.
	 * @return False for an unknown id or a record without a central field to orbit.
	 */
	static auto watchRailsInfluence(scene::Scene& ioScene, uint64_t iId, bool iWatched) -> bool;

	/**
	 * @brief
	 *  Take the next event of the rails orbits that is due at the present time of the scene, in the order of the dates,
	 *  then of the ids. Each event is given once.
	 *
	 * Call it until it gives none, on each tick: answering an event at its date (`setRailsResourceRate` with the time
	 * of the event) before taking the next one keeps the order right over any step of the clock. At most 256 events are
	 * given and 64 searches of a shadow or a sphere made per time of the clock: the others wait for its next advance,
	 * their dates kept. A record giving 64 events at one date waits for it too, and lets the others pass.
	 * @param[in,out] ioScene The scene.
	 * @return The event; none when nothing is due.
	 */
	static auto takeRailsEvent(scene::Scene& ioScene) -> std::optional<scene::RailsEvent>;

	/**
	 * @brief
	 *  Read the next event of a rails orbit without taking it, due or to come.
	 * @param[in,out] ioScene The scene, which keeps the date found.
	 * @param[in] iId The id of the record.
	 * @return The event; none for an unknown id, or when none is found as far as the search goes.
	 */
	[[nodiscard]] static auto getNextRailsEvent(scene::Scene& ioScene, uint64_t iId)
			-> std::optional<scene::RailsEvent>;

	/**
	 * @brief
	 *  Keep the orbit an entity follows now (`getOrbit`) as a rails orbit, at the present time of the scene.
	 *
	 * The entity is left as it is: the caller destroys or holds it.
	 * @param[in] iEntity The entity.
	 * @param[in] iId The id of the record.
	 * @return False when the entity follows no orbit.
	 */
	static auto saveToRails(const scene::Entity& iEntity, uint64_t iId) -> bool;

	/**
	 * @brief
	 *  Hand a rails orbit back to an entity: it is placed where the orbit is now, with its velocity, and the record
	 *  is forgotten with its resources and its events.
	 *
	 * A running body takes the position and velocity; a root entity with a `WorldPosition` is placed in double.
	 * @param[in] iEntity The root entity to place.
	 * @param[in] iId The id of the record.
	 * @return False for an unknown id (see `getRailsOrbit`) or an entity that is not a root.
	 */
	static auto spawnFromRails(const scene::Entity& iEntity, uint64_t iId) -> bool;

	/**
	 * @brief
	 *  Put a root entity on an `Orbit` around the reference entity, at the place the elements give for the present
	 *  time of the rails clock: the elements hold at `epoch` and are carried to `Scene::getRailsTime()`.
	 *
	 * The `Orbit` is added when missing, its parent and elements replaced, and the entity placed at once in double
	 * (`WorldPosition`); the `owl.orbits` system carries it from there.
	 * @param[in] iEntity The root entity, with no dynamic body.
	 * @param[in] iOrbit The orbit: reference entity with a central `GravitySource`, elements at `epoch`.
	 * @return False without a central field on the reference, for elements that make no conic or a child entity.
	 */
	static auto setOrbit(const scene::Entity& iEntity, const scene::RailsOrbit& iOrbit) -> bool;

	/**
	 * @brief
	 *  The physics region holding the body of an entity (`PhysicsSettings::regionRadius`, `PhysicsRegion`).
	 * @param[in] iEntity The entity.
	 * @return 0 for the main world, the id of its region otherwise.
	 */
	[[nodiscard]] static auto getRegion(const scene::Entity& iEntity) -> uint32_t;

	/**
	 * @brief
	 *  Number of physics regions of a scene, the main world not counted.
	 * @param[in] iScene The scene.
	 * @return The count.
	 */
	[[nodiscard]] static auto getRegionCount(const scene::Scene& iScene) -> uint32_t;

	/**
	 * @brief
	 *  World position of the origin of a region (the floating origin of the scene for the main world).
	 * @param[in] iScene The scene.
	 * @param[in] iRegion The region id, 0 for the main world.
	 * @return The origin, none for an unknown region.
	 */
	[[nodiscard]] static auto getRegionOrigin(const scene::Scene& iScene, uint32_t iRegion)
			-> std::optional<math::vec3d>;

	/**
	 * @brief
	 *  The world a query at a point runs in: the main world or the region whose origin is nearest the point.
	 * @param[in] iScene The scene.
	 * @param[in] iPoint The point, in the world.
	 * @return 0 for the main world, the id of the region otherwise.
	 */
	[[nodiscard]] static auto getRegionAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> uint32_t;

	/**
	 * @brief
	 *  A hit of a query in a region, in world coordinates.
	 */
	struct RegionHit {
		/// UUID of the entity met (a body, or a planet for its ground).
		core::UUID entity;
		/// Contact point, in the world.
		math::vec3d point{0.0, 0.0, 0.0};
		/// Surface normal at the point.
		math::vec3f normal{0.f, 0.f, 0.f};
		/// Distance travelled to the hit.
		float distance = 0.f;
	};

	/**
	 * @brief
	 *  First body or ground of a planet a 3D ray meets in one world: the bodies, vehicles, characters and terrain
	 *  patches of a physics region far from the scene origin, without the precision loss of scene coordinates.
	 * @param[in] iScene The scene.
	 * @param[in] iRegion The region (0 for the main world; `getRegionAt` picks the one of a point).
	 * @param[in] iOrigin Start of the ray, in the world.
	 * @param[in] iDirection Direction of the ray (normalized here).
	 * @param[in] iDistance Length of the ray.
	 * @param[in] iMask Collision layers looked at, one bit per layer.
	 * @return The hit, none when the ray meets nothing or the region is unknown.
	 */
	[[nodiscard]] static auto raycastInRegion(const scene::Scene& iScene, uint32_t iRegion, const math::vec3d& iOrigin,
											  const math::vec3f& iDirection, float iDistance, uint8_t iMask = 0xFF)
			-> std::optional<RegionHit>;

	/**
	 * @brief
	 *  The liquid at a point.
	 */
	struct FluidSample {
		/// Entity of the `Fluid`.
		core::UUID source;
		/// Density, in kilograms per cubic metre.
		double density = 0.0;
		/// Depth of the point under the surface, in metres, 0 or more.
		double depth = 0.0;
		/// Height of the surface: the world Y of the top face of a box, the radius of the sea of a sphere.
		double surfaceHeight = 0.0;
	};

	/**
	 * @brief
	 *  The liquid at a point: the first `Fluid` holding it, in UUID order (a box, or the ocean of a planet).
	 * @param[in] iScene The scene.
	 * @param[in] iPoint The point, in world coordinates.
	 * @return The liquid; none outside every fluid.
	 */
	[[nodiscard]] static auto getFluidAt(const scene::Scene& iScene, const math::vec3d& iPoint)
			-> std::optional<FluidSample>;

	/**
	 * @brief
	 *  The air at a point.
	 */
	struct AtmosphereSample {
		/// Entity of the `Atmosphere`.
		core::UUID source;
		/// Altitude over its surface, in metres.
		double altitude = 0.0;
		/// Density, in kilograms per cubic metre.
		double density = 0.0;
		/// Pressure, in pascals.
		double pressure = 0.0;
		/// Temperature, in kelvins.
		double temperature = 0.0;
		/// Speed of sound, in metres per second.
		double speedOfSound = 0.0;
	};

	/**
	 * @brief
	 *  The air at a point: the `Atmosphere` of lowest altitude whose top is above it.
	 * @param[in] iScene The scene.
	 * @param[in] iPoint The point, in world coordinates.
	 * @return The air; none outside every atmosphere.
	 */
	[[nodiscard]] static auto getAtmosphereAt(const scene::Scene& iScene, const math::vec3d& iPoint)
			-> std::optional<AtmosphereSample>;

	/**
	 * @brief
	 *  Velocity of the air at a point, in the `Atmosphere` of `getAtmosphereAt`: its authored wind and gusts, plus the
	 *  motion and the turn of its entity.
	 * @param[in] iScene The scene.
	 * @param[in] iPoint The point, in world coordinates.
	 * @return The world velocity of the air, in metres per second; zero outside every atmosphere.
	 */
	[[nodiscard]] static auto getWindAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> math::vec3d;

	/**
	 * @brief
	 *  Whether the last step of a scene's world ran on rails: a time warp beyond `PhysicsSettings::railsTimeScale`.
	 *
	 * On rails the solver stops: every awake dynamic body follows its conic arc around the strongest field (or its
	 * parabola under the uniform pull) for the warped duration of the step, its rotation held; a sleeping body stays
	 * where it rests. No contact begins or ends.
	 * @param[in] iScene The scene.
	 * @return True when the last step was on rails, false without a world.
	 */
	[[nodiscard]] static auto isOnRails(const scene::Scene& iScene) -> bool;

	/**
	 * @brief
	 *  Hold the body of an entity out of the simulation, or give it back (the simulation level of detail).
	 *
	 * A held body sleeps and is put back to sleep when something wakes it; the fields and the rails leave it alone. Given
	 * back, it wakes with the velocity passed.
	 * @param[in] iEntity The entity with a dynamic `PhysicBody`.
	 * @param[in] iSimulated False holds the body, true gives it back.
	 * @param[in] iVelocity Velocity the body wakes with when given back.
	 */
	static void setSimulated(const scene::Entity& iEntity, bool iSimulated,
							 const math::vec3f& iVelocity = {0.f, 0.f, 0.f});

	/**
	 * @brief
	 *  Whether the body of an entity is simulated, not held by `setSimulated()`.
	 * @param[in] iEntity The entity.
	 * @return False while held; true otherwise, without a body too.
	 */
	[[nodiscard]] static auto isSimulated(const scene::Entity& iEntity) -> bool;

	/**
	 * @brief
	 *  Whether a body with `SceneBody::freezeAtRest` is at rest out of the solver: frozen on a ground that moves, which
	 *  it rides, or asleep on a still one.
	 *
	 * It goes back to the solver, at the velocity of its ground, when a body touches it, when it is pushed by a force,
	 * a torque or an impulse that is not zero, when it is moved, gets a velocity, another mass or other parts, and when a
	 * joint of it is built, broken or driven elsewhere.
	 * @param[in] iEntity The entity, or any part of the assembly.
	 * @return True while it rests; false without a body.
	 */
	[[nodiscard]] static auto isFrozen(const scene::Entity& iEntity) -> bool;

	/**
	 * @brief
	 *  Carry a held body along its arc around the strongest field, as the rails of a time warp do.
	 * @param[in] iEntity The entity whose body is held.
	 * @param[in] iVelocity Velocity of the body, kept while it is held.
	 * @param[in] iSeconds Duration.
	 * @return The velocity at the end of the arc; `iVelocity` when the body is not held.
	 */
	[[nodiscard]] static auto followRails(const scene::Entity& iEntity, const math::vec3f& iVelocity, float iSeconds)
			-> math::vec3f;

	/// Snapshot of a physics body's runtime state (for save/load), defined with the scene that saves it.
	using PhysicsSnapshot = scene::PhysicsSnapshot;

	/**
	 * @brief
	 *  Get a snapshot of a physics entity's runtime state.
	 * @param[in] iEntity The entity with a PhysicBody.
	 * @return The snapshot (zero values if entity has no body or physics not initialized).
	 */
	[[nodiscard]] static auto getSnapshot(const scene::Entity& iEntity) -> PhysicsSnapshot;

	/**
	 * @brief
	 *  Apply a snapshot to a physics entity (restore velocity/wake state).
	 * @param[in] iEntity The entity with a PhysicBody.
	 * @param[in] iSnapshot The snapshot to apply.
	 */
	static void applySnapshot(const scene::Entity& iEntity, const PhysicsSnapshot& iSnapshot);
};

}// namespace owl::physics
