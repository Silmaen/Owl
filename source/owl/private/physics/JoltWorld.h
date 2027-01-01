/**
 * @file JoltWorld.h
 * @author Silmaen
 * @date 04/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"
#include "scene/SceneBody.h"
#include "scene/SceneJoint.h"

#include <array>
#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace owl::physics {

class SolverTaskPool;

/**
 * @brief
 *  Position and rotation of a body in the XY plane.
 */
struct BodyPose {
	/// Position, in world units.
	math::vec2f position{0.f, 0.f};
	/// Rotation around Z, in radians, in [-pi, pi].
	float angle = 0.f;
};

/**
 * @brief
 *  Position and rotation of a body in space.
 */
struct SpacePose {
	/// Position, in world units.
	math::vec3f position{0.f, 0.f, 0.f};
	/// Rotation, a unit quaternion (x, y, z, w).
	math::vec4f rotation{0.f, 0.f, 0.f, 1.f};
};

/**
 * @brief
 *  One box of a body's collider, in the body frame.
 */
struct BodyBox {
	/// Half size along X and Y.
	math::vec2f halfExtents{0.5f, 0.5f};
	/// Centre of the box in the body frame.
	math::vec2f offset{0.f, 0.f};
};

/**
 * @brief
 *  What a body is made of when it is created.
 */
// NOLINTNEXTLINE(misc-no-recursion) a body description lists its parts, one level deep
struct BodyDescription {
	/// Static, dynamic or kinematic.
	scene::SceneBody::BodyType type = scene::SceneBody::BodyType::Static;
	/// The body does not rotate.
	bool fixedRotation = false;
	/// 2D (XY plane, `pose`) or 3D (`spacePose`).
	scene::SceneBody::Dimension dimension = scene::SceneBody::Dimension::Plane;
	/// Initial pose of a 2D body.
	BodyPose pose;
	/// Initial pose of a 3D body.
	SpacePose spacePose;
	/// Collider of a 2D body: one box or more (a tilemap gets one per collidable cell); empty for `shape`.
	std::vector<BodyBox> boxes;
	/// Collider of a 3D body, and of a 2D one without `boxes`.
	scene::SceneBody::Shape shape = scene::SceneBody::Shape::Box;
	/// Full size of the `shape` collider (see `scene::SceneBody::Shape`), the entity scale included.
	math::vec3f size{1.f, 1.f, 1.f};
	/// Mass per unit of area in 2D, of volume in 3D.
	float density = 1.f;
	/// Friction coefficient.
	float friction = 0.5f;
	/// Restitution coefficient.
	float restitution = 0.f;
	/// The body detects the others without stopping them.
	bool sensor = false;
	/// A sensor that detects the kinematic and static bodies too, not only the dynamic ones.
	bool detectsAll = false;
	/// Collision layer, 0 to `scene::SceneBody::layerCount - 1`.
	uint8_t layer = 0;
	/// Layers the body collides with, one bit per layer.
	uint8_t mask = scene::SceneBody::allLayers;
	/// Vertices of a `ConvexHull` or `Mesh` collider, in the body frame, the entity scale included.
	std::vector<math::vec3f> meshVertices;
	/// Triangles of a `Mesh` collider, three indices into `meshVertices` each.
	std::vector<uint32_t> meshIndices;
	/**
	 * Colliders merged into the body (articulated assembly), placed by their `pose` (2D) or `spacePose` (3D) relative
	 * to the body; their density adds to its mass, centre of mass and inertia.
	 */
	std::vector<BodyDescription> parts;
	/// Mass of the collider in kilograms, the density scaled to reach it; empty keeps the density.
	std::optional<float> mass;
};

/**
 * @brief
 *  One collider of a body: its mass and where it is, in world axes from the centre of mass of the body.
 */
struct ColliderMass {
	/// Mass, in kilograms.
	float mass = 0.f;
	/// Centre of mass of the collider.
	math::vec3f centre{0.f, 0.f, 0.f};
	/// Origin of the collider: where its part is.
	math::vec3f place{0.f, 0.f, 0.f};
	/// Rows of its inertia around its own centre of mass.
	std::array<math::vec3f, 3> inertia{};
};

/**
 * @brief
 *  The two bodies a joint links.
 */
struct JointLink {
	/// The body the joint belongs to, none for the world.
	std::optional<uint32_t> body;
	/// The body it is connected to, none for the world.
	std::optional<uint32_t> other;
};

/**
 * @brief
 *  What pushes a dynamic body over the next step.
 */
struct PendingLoad {
	/// Sum of the forces added since the last step, in newtons.
	math::vec3f force{0.f, 0.f, 0.f};
	/// Sum of the torques around its centre of mass, in newton metres.
	math::vec3f torque{0.f, 0.f, 0.f};
	/// Acceleration the gravity of the world gives it.
	math::vec3f gravity{0.f, 0.f, 0.f};
};

/**
 * @brief
 *  Two bodies whose colliders started or stopped touching during a step.
 */
struct BodyContact {
	/// First body.
	uint32_t bodyA = 0;
	/// Sub shape of the first body.
	uint32_t shapeA = 0;
	/// Second body.
	uint32_t bodyB = 0;
	/// Sub shape of the second body.
	uint32_t shapeB = 0;

	/**
	 * @brief
	 *  Order of the contacts: by bodies, then by shapes.
	 * @return The order.
	 */
	auto operator<=>(const BodyContact&) const = default;
};

/**
 * @brief
 *  Where and how hard a contact began.
 */
struct BodyHit {
	/// The contact.
	BodyContact contact;
	/// First point of the contact, in the world.
	math::vec3f point{0.f, 0.f, 0.f};
	/// Normal of the contact, from the first body to the second.
	math::vec3f normal{0.f, 0.f, 0.f};
	/// Speed at which the bodies closed along the normal, positive when they approached.
	float speed = 0.f;
	/// Impulse that stops that approach for the two masses (rotation aside), in newton seconds.
	float impulse = 0.f;
};

/**
 * @brief
 *  The contacts that began and ended during a step.
 */
struct BodyContacts {
	/// Begun contacts, one per pair of touching boxes.
	std::vector<BodyContact> begins;
	/// Where and how hard each begun contact began, in the order of `begins`.
	std::vector<BodyHit> hits;
	/// Ended contacts, one per pair of boxes that stopped touching.
	std::vector<BodyContact> ends;
};

/**
 * @brief
 *  The closest body met by a ray or a moving volume.
 */
struct QueryHit {
	/// The body.
	uint32_t body = 0;
	/// Contact point, in the world.
	math::vec3f point{0.f, 0.f, 0.f};
	/// Surface normal at the point, pointing out of the body.
	math::vec3f normal{0.f, 0.f, 0.f};
	/// Distance travelled to the hit.
	float distance = 0.f;
};

/**
 * @brief
 *  The volume of a shape cast or of an overlap query.
 */
struct QueryVolume {
	/// A sphere of radius `halfExtents.x`, or a box of `halfExtents`.
	bool sphere = true;
	/// Radius of the sphere, half size of the box.
	math::vec3f halfExtents{0.5f, 0.5f, 0.5f};
	/// Rotation of the box, a unit quaternion (x, y, z, w).
	math::vec4f rotation{0.f, 0.f, 0.f, 1.f};
};

/**
 * @brief
 *  A joint between two bodies, or a body and the world, in world space.
 */
struct JointDescription {
	/// What the joint lets the bodies do.
	scene::SceneJoint::Type type = scene::SceneJoint::Type::Hinge;
	/// First body.
	uint32_t body = 0;
	/// Second body, none for the world.
	std::optional<uint32_t> other;
	/// Joint point (the anchor on the first body for a distance joint).
	math::vec3f point{0.f, 0.f, 0.f};
	/// Distance joint: the anchor on the second body.
	math::vec3f otherPoint{0.f, 0.f, 0.f};
	/// Unit hinge axis or slide direction.
	math::vec3f axis{0.f, 0.f, 1.f};
	/// Limits of the motion (see `scene::SceneJoint`).
	bool limited = false;
	/// Smallest angle, position or length.
	float lower = 0.f;
	/// Largest angle, position or length.
	float upper = 0.f;
	/// Whether the motor runs.
	bool motor = false;
	/// Motor target speed.
	float motorSpeed = 0.f;
	/// Largest motor torque or force.
	float motorForce = 100.f;
	/// Whether the motor holds a position instead of a speed.
	bool motorPosition = false;
	/// Position motor target angle or position.
	float motorTarget = 0.f;
	/// Position motor stiffness, the spring frequency in Hz.
	float motorGain = 2.f;
	/// Spring frequency of a distance joint, 0 for rigid.
	float springFrequency = 0.f;
	/// Spring damping ratio of a distance joint.
	float springDamping = 0.f;
	/// Six-degree-of-freedom joint: world direction of the joint's X axis.
	math::vec3f frameX{1.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: world direction of the joint's Y axis.
	math::vec3f frameY{0.f, 1.f, 0.f};
	/// Six-degree-of-freedom joint: mode of the translations along the frame axes.
	std::array<scene::SceneJoint::AxisMode, 3> linearMode{};
	/// Six-degree-of-freedom joint: mode of the rotations about the frame axes.
	std::array<scene::SceneJoint::AxisMode, 3> angularMode{};
	/// Six-degree-of-freedom joint: translation limits, per axis.
	math::vec3f linearLower{0.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: translation limits, per axis.
	math::vec3f linearUpper{0.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: rotation limits in radians, per axis.
	math::vec3f angularLower{0.f, 0.f, 0.f};
	/// Six-degree-of-freedom joint: rotation limits in radians, per axis.
	math::vec3f angularUpper{0.f, 0.f, 0.f};
};

/**
 * @brief
 *  One wheel of a wheeled vehicle, in the frame of the body.
 */
struct WheelDescription {
	/// Top of the suspension.
	math::vec3f attachment{0.f, 0.f, 0.f};
	/// Radius of the wheel.
	float radius = 0.35f;
	/// Width of the wheel.
	float width = 0.2f;
	/// Length of the suspension fully compressed, from the attachment.
	float suspensionMin = 0.1f;
	/// Length of the suspension fully extended, from the attachment.
	float suspensionMax = 0.4f;
	/// Frequency of the suspension spring, in Hz.
	float suspensionFrequency = 1.5f;
	/// Damping ratio of the suspension spring.
	float suspensionDamping = 0.5f;
	/// Largest steering angle in radians, 0 for a fixed wheel.
	float maxSteerAngle = 0.f;
	/// Whether the engine turns the wheel.
	bool driven = false;
	/// Largest braking torque of the wheel, in newton metres.
	float maxBrakeTorque = 0.f;
	/// Grip of the tyre, multiplying its friction curves.
	float friction = 1.f;
};

/**
 * @brief
 *  A wheeled vehicle on a dynamic 3D body.
 */
struct VehicleDescription {
	/// The body.
	uint32_t body = 0;
	/// Up of the vehicle, in the frame of the body.
	math::vec3f up{0.f, 1.f, 0.f};
	/// Forward of the vehicle, in the frame of the body.
	math::vec3f forward{0.f, 0.f, -1.f};
	/// The wheels.
	std::vector<WheelDescription> wheels;
	/// Largest torque of the engine, in newton metres.
	float engineTorque = 500.f;
};

/**
 * @brief
 *  What a wheel did during the last step.
 */
struct WheelState {
	/// The wheel touches the ground.
	bool contact = false;
	/// Length of the suspension from the attachment.
	float suspensionLength = 0.f;
	/// Steering angle, in radians.
	float steerAngle = 0.f;
	/// Angle of the wheel about its axle, in radians.
	float spinAngle = 0.f;
	/// Speed of the wheel about its axle, in radians per second, positive when the vehicle moves forward.
	float spinSpeed = 0.f;
	/// Contact point on the ground, in the world.
	math::vec3f contactPoint{0.f, 0.f, 0.f};
};

/**
 * @brief
 *  The wheels of a vehicle and its speed along its forward direction.
 */
struct VehicleState {
	/// Speed along the forward direction, in the world units per second.
	float forwardSpeed = 0.f;
	/// One state per wheel.
	std::vector<WheelState> wheels;
};

/**
 * @brief
 *  A character walking on the colliders of the world: a capsule centred on its position.
 */
struct CharacterDescription {
	/// Position of the centre of the capsule, relative to the scene origin.
	math::vec3f position{0.f, 0.f, 0.f};
	/// Up of the character at the start.
	math::vec3f up{0.f, 1.f, 0.f};
	/// Radius of the capsule.
	float radius = 0.4f;
	/// Total height of the capsule.
	float height = 1.8f;
	/// Steepest slope the character stands on, in radians.
	float maxSlope = 0.87f;
	/// Mass, in kilograms.
	float mass = 70.f;
};

/**
 * @brief
 *  What a character does during a step.
 */
struct CharacterInput {
	/// Wanted velocity along the ground, in world space; its part along the up is dropped.
	math::vec3f walk{0.f, 0.f, 0.f};
	/// Jump at this upward speed when on the ground; 0 for none.
	float jumpSpeed = 0.f;
	/// Gravity acceleration at the character; its opposite is the up.
	math::vec3f gravity{0.f, -9.81f, 0.f};
	/// Highest step climbed, in world units; 0 for none.
	float stepHeight = 0.4f;
	/// Floats: the velocity carries on, changed by the gravity, the thrust and the impulse; no walk, no jump.
	bool freeFloat = false;
	/// Acceleration of a jetpack while it floats, in world space.
	math::vec3f thrust{0.f, 0.f, 0.f};
	/// Change of velocity applied before the step.
	math::vec3f impulse{0.f, 0.f, 0.f};
	/// Velocity replacing the current one before the step, when set.
	std::optional<math::vec3f> velocity;
};

/**
 * @brief
 *  Where a character is after a step.
 */
struct CharacterState {
	/// Position of the centre of the capsule, relative to the scene origin.
	math::vec3f position{0.f, 0.f, 0.f};
	/// Velocity, in world units per second.
	math::vec3f velocity{0.f, 0.f, 0.f};
	/// Up of the character.
	math::vec3f up{0.f, 1.f, 0.f};
	/// Standing on the ground.
	bool grounded = false;
};

/**
 * @brief
 *  A Jolt physics system holding the bodies of one scene: 2D ones locked to the XY plane, 3D ones free.
 *
 * The only file that includes Jolt (it is compiled with Jolt's instruction set); everything here is in engine types.
 * Bodies are named by their Jolt body id. Results are bit-exact on every target and for every worker count.
 */
class JoltWorld final {
public:
	JoltWorld(const JoltWorld&) = delete;

	JoltWorld(JoltWorld&&) = delete;

	auto operator=(const JoltWorld&) -> JoltWorld& = delete;

	auto operator=(JoltWorld&&) -> JoltWorld& = delete;

	/**
	 * @brief
	 *  Create the physics system.
	 * @param[in] ipPool The worker threads of the steps, or nullptr to step on the calling thread.
	 */
	explicit JoltWorld(SolverTaskPool* ipPool);

	/**
	 * @brief
	 *  Destroy the bodies and the physics system.
	 */
	~JoltWorld();

	/**
	 * @brief
	 *  Create a body and add it to the world.
	 * @param[in] iDescription The body.
	 * @return The body id, or nullopt when the world is full or the collider invalid.
	 */
	[[nodiscard]] auto createBody(const BodyDescription& iDescription) -> std::optional<uint32_t>;

	/**
	 * @brief
	 *  Remove a body from the world and destroy it.
	 * @param[in] iBody The body id.
	 */
	void destroyBody(uint32_t iBody);

	/**
	 * @brief
	 *  Run one step.
	 * @param[in] iSeconds Duration of the step.
	 * @param[in] iCollisionSteps Collision and integration passes inside the step, at least 1.
	 */
	void step(float iSeconds, uint32_t iCollisionSteps);

	/**
	 * @brief
	 *  Bytes of the whole simulation state: bodies, sleep, contact cache. For this process only (no format version).
	 * @return The state.
	 */
	[[nodiscard]] auto saveState() const -> std::vector<uint8_t>;

	/**
	 * @brief
	 *  Put back a state of `saveState()`; the world must hold the same bodies as when it was saved.
	 * @param[in] iState The state.
	 * @return False if the bytes do not match the bodies of the world (nothing usable was restored then).
	 */
	[[nodiscard]] auto restoreState(std::span<const uint8_t> iState) -> bool;

	/**
	 * @brief
	 *  Hand over the contacts of the steps since the last call, sorted by body and box so the order is the same on
	 *  every run and for every worker count.
	 * @return The begun and ended contacts.
	 */
	[[nodiscard]] auto takeContacts() -> BodyContacts;

	/**
	 * @brief
	 *  Hand over the bodies woken up since the last call, sorted.
	 * @return The ids of the woken bodies.
	 */
	[[nodiscard]] auto takeActivatedBodies() -> std::vector<uint32_t>;

	/**
	 * @brief
	 *  Pose of a body.
	 * @param[in] iBody The body id.
	 * @return Its pose.
	 */
	[[nodiscard]] auto getPose(uint32_t iBody) const -> BodyPose;

	/**
	 * @brief
	 *  Move a body, waking it.
	 * @param[in] iBody The body id.
	 * @param[in] iPose The new pose.
	 */
	void setPose(uint32_t iBody, const BodyPose& iPose);

	/**
	 * @brief
	 *  Move a body back by a shift without waking it nor changing its velocity.
	 * @param[in] iBody The body id.
	 * @param[in] iShift The displacement subtracted from its position.
	 */
	void shiftQuietly(uint32_t iBody, const math::vec3f& iShift);

	/**
	 * @brief
	 *  Linear velocity of a body.
	 * @param[in] iBody The body id.
	 * @return The velocity.
	 */
	[[nodiscard]] auto getLinearVelocity(uint32_t iBody) const -> math::vec2f;

	/**
	 * @brief
	 *  Set the linear velocity of a body, waking it when the velocity is not zero.
	 * @param[in] iBody The body id.
	 * @param[in] iVelocity The velocity.
	 */
	void setLinearVelocity(uint32_t iBody, const math::vec2f& iVelocity);

	/**
	 * @brief
	 *  Angular velocity of a body around Z.
	 * @param[in] iBody The body id.
	 * @return The velocity, in radians per second.
	 */
	[[nodiscard]] auto getAngularVelocity(uint32_t iBody) const -> float;

	/**
	 * @brief
	 *  Set the angular velocity of a body around Z.
	 * @param[in] iBody The body id.
	 * @param[in] iVelocity The velocity, in radians per second.
	 */
	void setAngularVelocity(uint32_t iBody, float iVelocity);

	/**
	 * @brief
	 *  Apply an impulse at the centre of mass, waking the body.
	 * @param[in] iBody The body id.
	 * @param[in] iImpulse The impulse.
	 */
	void addImpulse(uint32_t iBody, const math::vec2f& iImpulse);

	/**
	 * @brief
	 *  Set how much of the gravity applies to a body, waking it.
	 * @param[in] iBody The body id.
	 * @param[in] iFactor The gravity factor.
	 */
	void setGravityFactor(uint32_t iBody, float iFactor);

	/**
	 * @brief
	 *  Share of the gravity that applies to a body.
	 * @param[in] iBody The body id.
	 * @return The gravity factor.
	 */
	[[nodiscard]] auto getGravityFactor(uint32_t iBody) const -> float;

	/**
	 * @brief
	 *  Set the gravity of the world, felt by every dynamic body times its gravity factor.
	 * @param[in] iGravity The acceleration, in world units per second squared.
	 */
	void setGravity(const math::vec3f& iGravity);

	/**
	 * @brief
	 *  Accelerate a dynamic body during the next step, as the world gravity does, without waking it.
	 *
	 * The force (the acceleration times the mass) is applied at each collision step of the next `step()`, then cleared.
	 * @param[in] iBody The body id.
	 * @param[in] iAcceleration The acceleration, in world units per second squared.
	 */
	void accelerate(uint32_t iBody, const math::vec3f& iAcceleration);

	/**
	 * @brief
	 *  Put a body to sleep: it stops moving until something wakes it.
	 * @param[in] iBody The body id.
	 */
	void sleep(uint32_t iBody);

	/**
	 * @brief
	 *  Move a body and set its linear velocity, its rotation kept, without waking it nor touching its contacts.
	 * @param[in] iBody The body id.
	 * @param[in] iPosition The position, in world units.
	 * @param[in] iVelocity The linear velocity (ignored by a sleeping body).
	 */
	void setSpaceMotion(uint32_t iBody, const math::vec3f& iPosition, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Check if a body is simulated (not sleeping).
	 * @param[in] iBody The body id.
	 * @return True if awake.
	 */
	[[nodiscard]] auto isAwake(uint32_t iBody) const -> bool;

	/**
	 * @brief
	 *  Collider of an assembly a sub shape of a contact belongs to.
	 * @param[in] iBody The body.
	 * @param[in] iSubShape The sub shape of the contact.
	 * @return 0 for the body's own collider, `i` for its part `i - 1`; none for a body without parts.
	 */
	[[nodiscard]] auto getColliderOf(uint32_t iBody, uint32_t iSubShape) const -> std::optional<uint32_t>;

	/**
	 * @brief
	 *  Wake a body.
	 * @param[in] iBody The body id.
	 */
	void wake(uint32_t iBody);

	/**
	 * @brief
	 *  Pose of a 3D body.
	 * @param[in] iBody The body id.
	 * @return Its pose.
	 */
	[[nodiscard]] auto getSpacePose(uint32_t iBody) const -> SpacePose;

	/**
	 * @brief
	 *  Move a 3D body, waking it.
	 * @param[in] iBody The body id.
	 * @param[in] iPose The new pose.
	 */
	void setSpacePose(uint32_t iBody, const SpacePose& iPose);

	/**
	 * @brief
	 *  Take a dynamic body out of the solver: it moves as a kinematic one, and keeps its mass and its velocities.
	 * @param[in] iBody The body id.
	 */
	void freeze(uint32_t iBody);

	/**
	 * @brief
	 *  Give a frozen body back to the solver, awake, at the velocities it has.
	 * @param[in] iBody The body id.
	 */
	void unfreeze(uint32_t iBody);

	/**
	 * @brief
	 *  Check if the solver moves a body: dynamic and not frozen.
	 * @param[in] iBody The body id.
	 * @return True if it does, awake or not.
	 */
	[[nodiscard]] auto isDynamic(uint32_t iBody) const -> bool;

	/**
	 * @brief
	 *  Move a kinematic 3D body to a pose over the next step: it takes the linear and angular velocities that bring it
	 *  there, which the bodies touching it feel.
	 * @param[in] iBody The body id.
	 * @param[in] iPose The pose at the end of the step.
	 * @param[in] iSeconds Duration of the step.
	 */
	void moveKinematic(uint32_t iBody, const SpacePose& iPose, float iSeconds);

	/**
	 * @brief
	 *  Linear velocity of a body in space.
	 * @param[in] iBody The body id.
	 * @return The velocity.
	 */
	[[nodiscard]] auto getSpaceVelocity(uint32_t iBody) const -> math::vec3f;

	/**
	 * @brief
	 *  Set the linear velocity of a body in space, waking it when the velocity is not zero.
	 * @param[in] iBody The body id.
	 * @param[in] iVelocity The velocity.
	 */
	void setSpaceVelocity(uint32_t iBody, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Apply an impulse in space at the centre of mass, waking the body.
	 * @param[in] iBody The body id.
	 * @param[in] iImpulse The impulse.
	 */
	void addSpaceImpulse(uint32_t iBody, const math::vec3f& iImpulse);

	/**
	 * @brief
	 *  Push a body over the next step with a force, at its centre of mass or at a world point (which also turns it).
	 * @param[in] iBody The body.
	 * @param[in] iForce The force, in newtons (a 2D body keeps X and Y).
	 * @param[in] iPoint World point where the force applies, none for the centre of mass.
	 */
	void addForce(uint32_t iBody, const math::vec3f& iForce, const std::optional<math::vec3f>& iPoint);

	/**
	 * @brief
	 *  Turn a body over the next step with a torque.
	 * @param[in] iBody The body.
	 * @param[in] iTorque The torque, in newton metres (a 2D body keeps Z).
	 */
	void addTorque(uint32_t iBody, const math::vec3f& iTorque);

	/**
	 * @brief
	 *  Velocity of a point carried by a body: its linear velocity plus its spin around the centre of mass.
	 * @param[in] iBody The body.
	 * @param[in] iPoint The world point.
	 * @return The velocity of the point.
	 */
	[[nodiscard]] auto getPointVelocity(uint32_t iBody, const math::vec3f& iPoint) const -> math::vec3f;

	/**
	 * @brief
	 *  Replace the collider of a body (parts joining or leaving it), mass, centre of mass and inertia recomputed; the
	 *  body keeps its pose and its velocities.
	 * @param[in] iBody The body.
	 * @param[in] iDescription The new collider (its type, pose and layers are ignored).
	 * @return False when the collider is invalid: the body keeps its old one.
	 */
	auto setShape(uint32_t iBody, const BodyDescription& iDescription) -> bool;

	/**
	 * @brief
	 *  Set the masses of the colliders of a dynamic body without building them again: mass, centre of mass and inertia
	 *  follow as `setShape` would compute them, the colliders, the pose and the velocities stay.
	 * @param[in] iBody The body.
	 * @param[in] iMasses The mass of each collider in the order `setShape` places them (the body's own, then its parts);
	 *  empty for a collider keeping its mass.
	 * @return False when the body is not dynamic or its colliders do not match the masses: nothing changed.
	 */
	auto setColliderMasses(uint32_t iBody, std::span<const std::optional<float>> iMasses) -> bool;

	/**
	 * @brief
	 *  Read the colliders of a body as it stands: masses, places and inertias.
	 * @param[in] iBody The body.
	 * @param[in] iMasses The mass of each collider, as `setColliderMasses` takes them.
	 * @param[out] oColliders The body's own collider, then its parts, in the order `setShape` places them.
	 * @return False when the body does not hold that many colliders.
	 */
	auto readColliders(uint32_t iBody, std::span<const std::optional<float>> iMasses,
					   std::vector<ColliderMass>& oColliders) const -> bool;

	/**
	 * @brief
	 *  Read what pushes a dynamic body over the next step.
	 * @param[in] iBody The body.
	 * @return The load, zero for a body that is not dynamic.
	 */
	[[nodiscard]] auto getPendingLoad(uint32_t iBody) const -> PendingLoad;

	/**
	 * @brief
	 *  Choose the bodies whose contact points are kept during the next steps, and forget the points kept so far.
	 * @param[in] iBodies The bodies.
	 */
	void watchContacts(std::vector<uint32_t> iBodies);

	/**
	 * @brief
	 *  Read where a watched body touches others, sensors left out.
	 * @param[in] iBody The body.
	 * @return The points from its centre of mass, in world axes; when none touches, those about to.
	 */
	[[nodiscard]] auto getContactArms(uint32_t iBody) const -> std::vector<math::vec3f>;

	/**
	 * @brief
	 *  Find the collider of an assembly nearest to a point.
	 * @param[in] iBody The body.
	 * @param[in] iArm The point from the centre of mass of the body, in world axes.
	 * @return 0 for the body's own collider, `i` for its part `i - 1`.
	 */
	[[nodiscard]] auto getNearestCollider(uint32_t iBody, const math::vec3f& iArm) const -> uint32_t;

	/**
	 * @brief
	 *  Get the mass of a body.
	 * @param[in] iBody The body.
	 * @return The mass, 0 for a static or kinematic body.
	 */
	[[nodiscard]] auto getMass(uint32_t iBody) const -> float;

	/**
	 * @brief
	 *  Get the largest component of the inverse inertia of a body: how easily a torque turns it, at most.
	 * @param[in] iBody The body.
	 * @return The component in 1/(kg m2), 0 for a static or kinematic body or a fixed rotation.
	 */
	[[nodiscard]] auto getLargestInverseInertia(uint32_t iBody) const -> float;

	/**
	 * @brief
	 *  Get the centre of mass of a body.
	 * @param[in] iBody The body.
	 * @return The centre of mass, in the world.
	 */
	[[nodiscard]] auto getCenterOfMass(uint32_t iBody) const -> math::vec3f;

	/**
	 * @brief
	 *  World bounding box of a body's collider.
	 * @param[in] iBody The body.
	 * @return The centre of the box and its half size.
	 */
	[[nodiscard]] auto getBounds(uint32_t iBody) const -> std::pair<math::vec3f, math::vec3f>;

	/**
	 * @brief
	 *  Set the solver iterations of every step: more keep long chains of joints stiff.
	 * @param[in] iVelocitySteps Velocity iterations.
	 * @param[in] iPositionSteps Position iterations.
	 */
	void setSolverIterations(uint32_t iVelocitySteps, uint32_t iPositionSteps);

	/**
	 * @brief
	 *  Angular velocity of a body in space.
	 * @param[in] iBody The body id.
	 * @return The velocity, in radians per second around each axis.
	 */
	[[nodiscard]] auto getSpaceAngularVelocity(uint32_t iBody) const -> math::vec3f;

	/**
	 * @brief
	 *  Set the angular velocity of a body in space.
	 * @param[in] iBody The body id.
	 * @param[in] iVelocity The velocity, in radians per second around each axis.
	 */
	void setSpaceAngularVelocity(uint32_t iBody, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  The closest body a ray meets; sensors and the bodies whose layer is not in the mask are ignored.
	 * @param[in] iOrigin Start of the ray.
	 * @param[in] iDirection Unit direction.
	 * @param[in] iDistance Length of the ray.
	 * @param[in] iMask Layers looked at, one bit per layer.
	 * @return The hit, none when the ray meets nothing.
	 */
	[[nodiscard]] auto castRay(const math::vec3f& iOrigin, const math::vec3f& iDirection, float iDistance,
							   uint8_t iMask) const -> std::optional<QueryHit>;

	/**
	 * @brief
	 *  The closest body a volume meets when it moves; sensors and the bodies outside the mask are ignored.
	 * @param[in] iVolume The volume.
	 * @param[in] iOrigin Start position of the volume centre.
	 * @param[in] iDirection Unit direction.
	 * @param[in] iDistance Length of the move.
	 * @param[in] iMask Layers looked at, one bit per layer.
	 * @return The hit, none when the volume meets nothing.
	 */
	[[nodiscard]] auto castVolume(const QueryVolume& iVolume, const math::vec3f& iOrigin, const math::vec3f& iDirection,
								  float iDistance, uint8_t iMask) const -> std::optional<QueryHit>;

	/**
	 * @brief
	 *  The bodies overlapping a volume; sensors and the bodies outside the mask are ignored.
	 * @param[in] iVolume The volume.
	 * @param[in] iCentre Position of the volume centre.
	 * @param[in] iMask Layers looked at, one bit per layer.
	 * @return The bodies, sorted, each once.
	 */
	[[nodiscard]] auto overlap(const QueryVolume& iVolume, const math::vec3f& iCentre, uint8_t iMask) const
			-> std::vector<uint32_t>;

	/**
	 * @brief
	 *  Create a joint and add it to the world.
	 * @param[in] iDescription The joint.
	 * @return The joint id, none when a body is missing.
	 */
	[[nodiscard]] auto createJoint(const JointDescription& iDescription) -> std::optional<uint32_t>;

	/**
	 * @brief
	 *  Remove a joint from the world.
	 * @param[in] iJoint The joint id.
	 */
	void destroyJoint(uint32_t iJoint);

	/**
	 * @brief
	 *  Run or stop the motor of a hinge or a slider, waking its bodies.
	 * @param[in] iJoint The joint id.
	 * @param[in] iEnabled Whether the motor runs.
	 * @param[in] iSpeed Target speed, radians or units per second.
	 * @return False when the motor already did that.
	 */
	auto setJointMotor(uint32_t iJoint, bool iEnabled, float iSpeed) -> bool;

	/**
	 * @brief
	 *  Hold a hinge or a slider at a position with a spring (a servo), waking its bodies.
	 * @param[in] iJoint The joint id.
	 * @param[in] iTarget Target angle (radians) or position.
	 * @param[in] iGain Stiffness: the frequency of the spring, in Hz.
	 * @return False when the joint was already held there.
	 */
	auto setJointTarget(uint32_t iJoint, float iTarget, float iGain) -> bool;

	/**
	 * @brief
	 *  The bodies a joint links.
	 * @param[in] iJoint The joint id.
	 * @return The bodies, none for an unknown joint.
	 */
	[[nodiscard]] auto getJointLink(uint32_t iJoint) const -> JointLink;

	/**
	 * @brief
	 *  The bodies every joint of the world links.
	 * @return The links, in the order the joints were created.
	 */
	[[nodiscard]] auto getJointLinks() const -> std::vector<JointLink>;

	/**
	 * @brief
	 *  Angle of a hinge from its rest pose, or position of a slider along its axis.
	 * @param[in] iJoint The joint id.
	 * @return The angle in radians or the position; 0 for the other joints.
	 */
	[[nodiscard]] auto getJointPosition(uint32_t iJoint) const -> float;

	/**
	 * @brief
	 *  Load a joint held during the last step: the force and the torque it applied to keep its bodies together.
	 * @param[in] iJoint The joint.
	 * @param[in] iSubStepSeconds Duration of one collision step of the last update.
	 * @return The force (newtons) and the torque (newton metres), zero for an unknown joint.
	 */
	[[nodiscard]] auto getJointLoad(uint32_t iJoint, float iSubStepSeconds) const -> std::pair<float, float>;

	/**
	 * @brief
	 *  Where a joint holds one of its bodies.
	 * @param[in] iJoint The joint.
	 * @param[in] iBody The body.
	 * @return The point from the centre of mass of the body, in world axes; none for another body or an unknown joint.
	 */
	[[nodiscard]] auto getJointArm(uint32_t iJoint, uint32_t iBody) const -> std::optional<math::vec3f>;

	/**
	 * @brief
	 *  Translation and rotation of a six-degree-of-freedom joint from its rest pose, in the joint's frame.
	 * @param[in] iJoint The joint id.
	 * @return Three translations then three rotation angles (radians); zeros for another joint.
	 */
	[[nodiscard]] auto getJointPose(uint32_t iJoint) const -> std::array<float, 6>;

	/**
	 * @brief
	 *  Build the wheels of a vehicle on its body and add them to the world.
	 * @param[in] iDescription The vehicle.
	 * @return The vehicle id, none when the body is missing or has no wheel.
	 */
	[[nodiscard]] auto createVehicle(const VehicleDescription& iDescription) -> std::optional<uint32_t>;

	/**
	 * @brief
	 *  Remove a vehicle's wheels from the world.
	 * @param[in] iVehicle The vehicle id.
	 */
	void destroyVehicle(uint32_t iVehicle);

	/**
	 * @brief
	 *  Set the controls and the gravity of a vehicle for the next steps.
	 * @param[in] iVehicle The vehicle id.
	 * @param[in] iThrottle Forward (positive) or reverse (negative) pedal, -1 to 1.
	 * @param[in] iSteering Steering to the right (positive) or the left, -1 to 1.
	 * @param[in] iBrake Brake pedal, 0 to 1.
	 * @param[in] iGravity Gravity acceleration at the body; its opposite is the vehicle's world up.
	 */
	void driveVehicle(uint32_t iVehicle, float iThrottle, float iSteering, float iBrake, const math::vec3f& iGravity);

	/**
	 * @brief
	 *  Read the wheels and the speed of a vehicle.
	 * @param[in] iVehicle The vehicle id.
	 * @return The state, empty for an unknown vehicle.
	 */
	[[nodiscard]] auto getVehicleState(uint32_t iVehicle) const -> VehicleState;

	/**
	 * @brief
	 *  Set the steering and braking limits of one wheel of a vehicle for the next steps.
	 * @param[in] iVehicle The vehicle.
	 * @param[in] iWheel The wheel, in the order the vehicle was built with.
	 * @param[in] iMaxSteerAngle Largest steering angle, in radians (negative turns the other way).
	 * @param[in] iMaxBrakeTorque Largest braking torque, in newton metres.
	 */
	void setWheelLimits(uint32_t iVehicle, uint32_t iWheel, float iMaxSteerAngle, float iMaxBrakeTorque);

	/**
	 * @brief
	 *  Add a character to the world.
	 * @param[in] iDescription The character.
	 * @return The character id.
	 */
	[[nodiscard]] auto createCharacter(const CharacterDescription& iDescription) -> uint32_t;

	/**
	 * @brief
	 *  Remove a character from the world.
	 * @param[in] iCharacter The character id.
	 */
	void destroyCharacter(uint32_t iCharacter);

	/**
	 * @brief
	 *  Move a character for one step: walk, jump, fall under the gravity, climb steps, slide off steep slopes.
	 * @param[in] iCharacter The character id.
	 * @param[in] iSeconds Duration of the step.
	 * @param[in] iInput The wanted motion.
	 * @return The state after the step, empty for an unknown character.
	 */
	auto updateCharacter(uint32_t iCharacter, float iSeconds, const CharacterInput& iInput) -> CharacterState;

	/**
	 * @brief
	 *  Put a character somewhere, at rest.
	 * @param[in] iCharacter The character id.
	 * @param[in] iPosition The position of the centre of the capsule, relative to the scene origin.
	 */
	void setCharacterPosition(uint32_t iCharacter, const math::vec3f& iPosition);

	/**
	 * @brief
	 *  Give a character a velocity, kept by its next step.
	 * @param[in] iCharacter The character.
	 * @param[in] iVelocity The velocity, in world units per second.
	 */
	void setCharacterVelocity(uint32_t iCharacter, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Move every character by a shift, as the bodies follow a shift of the scene origin.
	 * @param[in] iShift The shift of the origin.
	 */
	void shiftCharacters(const math::vec3f& iShift);

	/**
	 * @brief
	 *  Rotation of Euler angles applied X, then Y, then Z, as `math::Transform` composes them.
	 * @param[in] iEuler The angles, in radians.
	 * @return The unit quaternion.
	 */
	[[nodiscard]] static auto toRotation(const math::vec3f& iEuler) -> math::vec4f;

	/**
	 * @brief
	 *  Euler angles of a rotation, the inverse of `toRotation`.
	 * @param[in] iRotation The unit quaternion.
	 * @return The angles, in radians.
	 */
	[[nodiscard]] static auto toEuler(const math::vec4f& iRotation) -> math::vec3f;

	/**
	 * @brief
	 *  Euler angles of a rotation seen from a parent.
	 * @param[in] iParentEuler The parent world rotation, Euler angles.
	 * @param[in] iRotation The world rotation, a unit quaternion.
	 * @return The local rotation, Euler angles.
	 */
	[[nodiscard]] static auto toLocalEuler(const math::vec3f& iParentEuler, const math::vec4f& iRotation)
			-> math::vec3f;

	/**
	 * @brief
	 *  Pose between two poses of a 3D body.
	 * @param[in] iFrom The pose at 0.
	 * @param[in] iTo The pose at 1.
	 * @param[in] iAlpha The blend factor, in [0, 1].
	 * @return The blended pose.
	 */
	[[nodiscard]] static auto blend(const SpacePose& iFrom, const SpacePose& iTo, float iAlpha) -> SpacePose;

	/**
	 * @brief
	 *  Pose that keeps, around a teleported body, the motion it had between two steps.
	 * @param[in] iPrevious The pose before the last step.
	 * @param[in] iCurrent The pose after the last step.
	 * @param[in] iMoved The pose it was moved to.
	 * @return The previous pose carried along with the move.
	 */
	[[nodiscard]] static auto carryPrevious(const BodyPose& iPrevious, const BodyPose& iCurrent, const BodyPose& iMoved)
			-> BodyPose;

private:
	struct Impl;
	/// The Jolt objects.
	uniq<Impl> mp_impl;
};

}// namespace owl::physics
