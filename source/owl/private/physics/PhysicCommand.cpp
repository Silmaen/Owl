/**
 * @file PhysicCommand.cpp
 * @author Silmaen
 * @date 12/27/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "AeroForces.h"
#include "AssemblyExposure.h"
#include "AssemblyHeat.h"
#include "AssemblyLoads.h"
#include "CellRects.h"
#include "GravityField.h"
#include "JoltWorld.h"
#include "PlanetColliders.h"
#include "SolverTaskPool.h"
#include "TrajectoryIntegrator.h"
#include "TransferGridSolver.h"
#include "app/EngineContext.h"
#include "core/task/SchedulerImpl.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "scene/Entity.h"
#include "scene/RegistryAccess.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/component/components.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace owl::physics {

namespace {

// Jolt is built for SSE4.2 on x86_64: on an older CPU physics stays off instead of crashing on an illegal instruction.
auto isCpuUnsupported() -> bool {
#if defined(__x86_64__) || defined(_M_X64)
	static const bool unsupported = !__builtin_cpu_supports("sse4.2") || !__builtin_cpu_supports("popcnt");
	return unsupported;
#else
	return false;
#endif
}

inline void logNotInitialized(const char* iFunc) {
	if (isCpuUnsupported())
		return;
	OWL_CORE_WARN("Physics: {} called before initialization, ignored.", iFunc)
}

inline void logNullEntity(const char* iFunc) { OWL_CORE_WARN("Physics: {} called with a null entity, ignored.", iFunc) }

auto conjugate(const math::vec4f& iRotation) -> math::vec4f {
	return {-iRotation.x(), -iRotation.y(), -iRotation.z(), iRotation.w()};
}

// A vector turned by a unit quaternion (x, y, z, w).
auto rotate(const math::vec4f& iRotation, const math::vec3f& iVector) -> math::vec3f {
	const math::vec3f axis{iRotation.x(), iRotation.y(), iRotation.z()};
	const math::vec3f twice = (axis ^ iVector) * 2.f;
	return iVector + twice * iRotation.w() + (axis ^ twice);
}

// World transform of the parent of an entity, nothing for a root or an unknown parent.
auto findParentWorld(scene::Scene& ioScene, const entt::entity iEntity) -> std::optional<math::Transform> {
	const auto& hierarchy = scene::RegistryAccess::get(ioScene).get<scene::component::Hierarchy>(iEntity);
	if (hierarchy.parentId == core::UUID{0})
		return std::nullopt;
	if (const scene::Entity parent = ioScene.findEntityByUUID(hierarchy.parentId); parent)
		return ioScene.getWorldTransform(parent);
	return std::nullopt;
}

}// namespace


class PhysicsWorld final : public PatchHost {
public:
	// Body whose pose is copied to its entity each frame, with the last two step poses for interpolation.
	struct SyncedBody {
		entt::entity entity;
		uint64_t bodyId;
		uint32_t body;
		BodyPose previous;
		BodyPose current;
		// A 3D body blends these poses instead.
		bool space = false;
		SpacePose previousSpace;
		SpacePose currentSpace;
		// The last capture read a pose that is not finite: `current` keeps the last finite one.
		bool invalid = false;
	};

	// A contact between two sub shapes, and whether it sleeps.
	struct TrackedContact {
		std::pair<core::UUID, core::UUID> pair;
		bool dormant = false;
		uint32_t awakeSteps = 0;
	};

	PhysicsWorld() = default;

	~PhysicsWorld() override;

	PhysicsWorld(const PhysicsWorld&) = delete;

	auto operator=(const PhysicsWorld&) -> PhysicsWorld& = delete;

	PhysicsWorld(PhysicsWorld&&) = delete;

	auto operator=(PhysicsWorld&&) -> PhysicsWorld& = delete;

	[[nodiscard]] auto ownerOf(const uint32_t iBody) const -> std::optional<core::UUID> {
		if (const auto it = bodyOwners.find(iBody); it != bodyOwners.end())
			return it->second;
		return std::nullopt;
	}

	[[nodiscard]] auto pairKey(const BodyContact& iContact) const -> std::optional<std::pair<core::UUID, core::UUID>> {
		const auto ownerA = ownerOf(iContact.bodyA);
		const auto ownerB = ownerOf(iContact.bodyB);
		if (!ownerA || !ownerB || *ownerA == *ownerB)
			return std::nullopt;
		return std::pair{*ownerA, *ownerB};
	}

	[[nodiscard]] auto isSensorContact(const BodyContact& iContact) const -> bool {
		return sensorBodies.contains(iContact.bodyA) || sensorBodies.contains(iContact.bodyB);
	}

	// Jolt drops the contacts of a body that falls asleep: they stay, dormant, until it wakes up elsewhere.
	void collectContactEvents() {
		const auto [begins, hits, ends] = jolt->takeContacts();
		std::vector<uint32_t> touched;
		for (const auto& hit: hits) {
			const auto pair = pairKey(hit.contact);
			if (!pair || isSensorContact(hit.contact))
				continue;
			pendingHits.push_back({.ownerA = pair->first,
								   .ownerB = pair->second,
								   .colliderA = jolt->getColliderOf(hit.contact.bodyA, hit.contact.shapeA),
								   .colliderB = jolt->getColliderOf(hit.contact.bodyB, hit.contact.shapeB),
								   .point = hit.point,
								   .normal = hit.normal,
								   .speed = hit.speed,
								   .impulse = hit.impulse});
		}
		for (const auto& contact: begins) {
			if (const auto it = contacts.find(contact); it != contacts.end()) {
				it->second.dormant = false;
				it->second.awakeSteps = 0;
				unlinkDormant(contact);
				continue;
			}
			const auto pair = pairKey(contact);
			if (!pair)
				continue;
			contacts.emplace(contact, TrackedContact{.pair = *pair});
			if (++touching[ordered(*pair)] == 1) {
				reportBegin(*pair, isSensorContact(contact));
				if (!rests.empty() && !isSensorContact(contact))
					touched.insert(touched.end(), {contact.bodyA, contact.bodyB});
			}
		}
		for (const auto& contact: ends) {
			const auto it = contacts.find(contact);
			if (it == contacts.end())
				continue;
			if ((!jolt->isAwake(contact.bodyA) && !jolt->isAwake(contact.bodyB)) || isRiding(contact)) {
				it->second = {.pair = it->second.pair, .dormant = true, .awakeSteps = 0};
				linkDormant(contact);
				continue;
			}
			removeContact(it);
		}
		for (const uint32_t body: jolt->takeActivatedBodies()) {
			const auto [first, last] = dormantByBody.equal_range(body);
			for (auto it = first; it != last; ++it) waking.insert(it->second);
		}
		// A woken body touches again within a step or two when it did not move away.
		std::vector<BodyContact> ended;
		for (const auto& contact: waking) {
			const auto tracked = contacts.find(contact);
			if (tracked != contacts.end() && !isRiding(contact) &&
				(jolt->isAwake(contact.bodyA) || jolt->isAwake(contact.bodyB)) && ++tracked->second.awakeSteps >= 2)
				ended.push_back(contact);
		}
		for (const auto& contact: ended)
			if (const auto it = contacts.find(contact); it != contacts.end())
				removeContact(it);
		for (const uint32_t body: touched) disturb(body);
	}

	// A frozen body keeps touching, without the solver, the ground it rides on.
	[[nodiscard]] auto isRiding(const BodyContact& iContact) const -> bool {
		return (isFrozen(iContact.bodyA) || isFrozen(iContact.bodyB)) && !jolt->isDynamic(iContact.bodyA) &&
			   !jolt->isDynamic(iContact.bodyB);
	}

	// A sleeping contact is listed under both its bodies, to be found again when either one wakes up.
	void linkDormant(const BodyContact& iContact) {
		dormantByBody.emplace(iContact.bodyA, iContact);
		dormantByBody.emplace(iContact.bodyB, iContact);
	}

	void unlinkDormant(const BodyContact& iContact) {
		for (const uint32_t body: {iContact.bodyA, iContact.bodyB}) {
			const auto [first, last] = dormantByBody.equal_range(body);
			if (const auto it = std::ranges::find_if(
						first, last, [&iContact](const auto& iEntry) -> bool { return iEntry.second == iContact; });
				it != last)
				dormantByBody.erase(it);
		}
		waking.erase(iContact);
	}

	void removeContact(const std::map<BodyContact, TrackedContact>::iterator iContact) {
		const auto pair = iContact->second.pair;
		const bool sensor = isSensorContact(iContact->first);
		if (iContact->second.dormant)
			unlinkDormant(iContact->first);
		contacts.erase(iContact);
		if (const auto it = touching.find(ordered(pair)); it != touching.end() && --it->second == 0) {
			touching.erase(it);
			if (!isSilent(pair))
				collisionEvents.push_back(
						{.entityA = pair.first, .entityB = pair.second, .ended = true, .sensor = sensor});
		}
	}


	// A pair that ended earlier in the frame and touches again only jittered: neither change is reported.
	void reportBegin(const std::pair<core::UUID, core::UUID>& iPair, const bool iSensor) {
		if (isSilent(iPair))
			return;
		const auto key = ordered(iPair);
		for (size_t i = collisionEvents.size(); i > frameEventsStart; --i) {
			const auto& event = collisionEvents[i - 1];
			if (ordered({event.entityA, event.entityB}) != key)
				continue;
			if (event.ended) {
				collisionEvents.erase(std::next(collisionEvents.begin(), static_cast<std::ptrdiff_t>(i - 1)));
				return;
			}
			break;
		}
		collisionEvents.push_back({.entityA = iPair.first, .entityB = iPair.second, .ended = false, .sensor = iSensor});
	}

	void trackBody(const entt::entity iEntity, const uint64_t iBodyId, const uint32_t iBody, const bool iSpace) {
		SyncedBody tracked{.entity = iEntity,
						   .bodyId = iBodyId,
						   .body = iBody,
						   .previous = {},
						   .current = {},
						   .space = iSpace,
						   .previousSpace = {},
						   .currentSpace = {}};
		if (iSpace)
			tracked.previousSpace = tracked.currentSpace = jolt->getSpacePose(iBody);
		else
			tracked.previous = tracked.current = jolt->getPose(iBody);
		syncedIndex[iBodyId] = synced.size();
		synced.push_back(tracked);
	}

	// Reads the pose of a body after a step; a pose that is not finite is flagged and the last finite one kept.
	auto capture(SyncedBody& ioTracked) const -> bool {
		if (ioTracked.space) {
			const SpacePose pose = jolt->getSpacePose(ioTracked.body);
			const auto& place = pose.position;
			const auto& turn = pose.rotation;
			ioTracked.invalid = !areFinite(place.x(), place.y(), place.z(), turn.x(), turn.y(), turn.z(), turn.w());
			if (!ioTracked.invalid)
				ioTracked.currentSpace = pose;
		} else {
			const BodyPose pose = jolt->getPose(ioTracked.body);
			ioTracked.invalid = !areFinite(pose.position.x(), pose.position.y(), pose.angle);
			if (!ioTracked.invalid)
				ioTracked.current = pose;
		}
		return !ioTracked.invalid;
	}

	// One test for all the values: x * 0 is 0 for a finite number, NaN for the others.
	template<typename... Floats>
	static auto areFinite(const Floats... iValues) -> bool {
		return !std::isnan(((iValues * 0.f) + ...));
	}

	// A body flagged by `capture` goes back to its last finite pose, still, and is reported once.
	void freezeInvalidBodies(scene::Scene& ioScene) {
		for (auto& tracked: synced) {
			if (!tracked.invalid)
				continue;
			tracked.invalid = false;
			if (tracked.space) {
				jolt->setSpacePose(tracked.body, tracked.currentSpace);
				jolt->setSpaceVelocity(tracked.body, {0.f, 0.f, 0.f});
				jolt->setSpaceAngularVelocity(tracked.body, {0.f, 0.f, 0.f});
				tracked.previousSpace = tracked.currentSpace;
			} else {
				jolt->setPose(tracked.body, tracked.current);
				jolt->setLinearVelocity(tracked.body, {0.f, 0.f});
				jolt->setAngularVelocity(tracked.body, 0.f);
				tracked.previous = tracked.current;
			}
			const scene::Entity entity{tracked.entity, &ioScene};
			if (!entity)
				continue;
			if (reportedInvalid.insert(tracked.bodyId).second)
				OWL_CORE_WARN("Physics: Body of '{}' left the finite numbers; frozen at its last pose.",
							  entity.getName())
			invalidBodies.push_back(entity.getUUID());
		}
	}

	void untrackBody(const uint64_t iBodyId) {
		const auto it = syncedIndex.find(iBodyId);
		if (it == syncedIndex.end())
			return;
		const size_t index = it->second;
		syncedIndex.erase(it);
		if (index + 1 != synced.size()) {
			synced[index] = synced.back();
			syncedIndex[synced[index].bodyId] = index;
		}
		synced.pop_back();
	}

	void snapBody(const uint64_t iBodyId) {
		if (const auto it = syncedIndex.find(iBodyId); it != syncedIndex.end()) {
			auto& tracked = synced[it->second];
			if (tracked.space) {
				tracked.previousSpace = tracked.currentSpace = jolt->getSpacePose(tracked.body);
				return;
			}
			const BodyPose moved = jolt->getPose(tracked.body);
			// Carry the previous pose along with the teleport so the blend between steps goes on without a hitch.
			tracked.previous = JoltWorld::carryPrevious(tracked.previous, tracked.current, moved);
			tracked.current = moved;
		}
	}

	void capturePrevious() {
		for (auto& tracked: synced) {
			tracked.previous = tracked.current;
			tracked.previousSpace = tracked.currentSpace;
		}
	}

	// A body in space moves by the whole shift, a body of the plane in (x, y) only: its Jolt z stays the plane's.
	void shiftOrigin(const math::vec3f& iShift) {
		const auto unmoved = unmovedMembers();
		jolt->shiftCharacters(iShift);
		const math::vec2f planeShift{iShift.x(), iShift.y()};
		const math::vec3f flatShift{iShift.x(), iShift.y(), 0.f};
		for (const auto body: bodies | std::views::values)
			jolt->shiftQuietly(body, spaceBodies.contains(body) ? iShift : flatShift);
		rereadGroups(unmoved);
		for (auto& tracked: synced) {
			tracked.previous.position -= planeShift;
			tracked.current.position -= planeShift;
			tracked.previousSpace.position -= iShift;
			tracked.currentSpace.position -= iShift;
		}
	}

	// Below this many bodies the per-frame copies stay on the calling thread (dispatch costs more than it saves).
	static constexpr size_t parallelSyncMinBodies = 1024;
	static constexpr size_t parallelSyncMinRange = 256;

	// Returns false when a body read a pose that is not finite (see freezeInvalidBodies).
	auto captureCurrent() -> bool {
		std::atomic<bool> finite{true};
		const auto copy = [this, &finite](const size_t iBegin, const size_t iEnd) -> void {
			for (size_t i = iBegin; i < iEnd; ++i)
				if (!capture(synced[i]))
					finite.store(false, std::memory_order_relaxed);
		};
		if (taskPool != nullptr && synced.size() >= parallelSyncMinBodies)
			taskPool->parallelFor(synced.size(), parallelSyncMinRange, copy);
		else
			copy(0, synced.size());
		return finite.load(std::memory_order_relaxed);
	}

	void writeTransforms(scene::Scene& ioScene, const float iAlpha) const {
		if (taskPool == nullptr || synced.size() < parallelSyncMinBodies) {
			for (const auto& tracked: synced) writeTransform(ioScene, tracked, iAlpha);
			return;
		}
		// Roots are written in parallel; a child reads its parent's world transform, so children get a serial pass.
		std::atomic<bool> hasChildren{false};
		taskPool->parallelFor(
				synced.size(), parallelSyncMinRange,
				[&ioScene, &hasChildren, iAlpha, this](const size_t iBegin, const size_t iEnd) -> void {
					for (size_t i = iBegin; i < iEnd; ++i) {
						const auto& tracked = synced[i];
						if (scene::RegistryAccess::get(ioScene)
									.get<scene::component::Hierarchy>(tracked.entity)
									.parentId != core::UUID{0}) {
							hasChildren.store(true, std::memory_order_relaxed);
							continue;
						}
						if (auto* transform = scene::RegistryAccess::get(ioScene).try_get<scene::component::Transform>(
									tracked.entity);
							transform != nullptr)
							writeRoot(transform->transform, tracked, iAlpha);
					}
				});
		if (!hasChildren.load(std::memory_order_relaxed))
			return;
		for (const auto& tracked: synced)
			if (scene::RegistryAccess::get(ioScene).get<scene::component::Hierarchy>(tracked.entity).parentId !=
				core::UUID{0})
				writeTransform(ioScene, tracked, iAlpha);
	}

	static void writeTransform(scene::Scene& ioScene, const SyncedBody& iTracked, const float iAlpha) {
		auto* transform = scene::RegistryAccess::get(ioScene).try_get<scene::component::Transform>(iTracked.entity);
		if (transform == nullptr)
			return;
		if (iTracked.space)
			writeWorldSpacePose(ioScene, iTracked.entity, transform->transform,
								interpolatedSpacePose(iTracked, iAlpha));
		else
			writeWorldPose(ioScene, iTracked.entity, transform->transform, interpolatedPose(iTracked, iAlpha));
	}

	static void writeRoot(math::Transform& ioTransform, const SyncedBody& iTracked, const float iAlpha) {
		if (iTracked.space)
			writeRootSpacePose(ioTransform, interpolatedSpacePose(iTracked, iAlpha));
		else
			writeRootPose(ioTransform, interpolatedPose(iTracked, iAlpha));
	}

	[[nodiscard]] static auto interpolatedSpacePose(const SyncedBody& iTracked, const float iAlpha) -> SpacePose {
		return iAlpha >= 1.f ? iTracked.currentSpace
							 : JoltWorld::blend(iTracked.previousSpace, iTracked.currentSpace, iAlpha);
	}

	static void writeRootSpacePose(math::Transform& ioTransform, const SpacePose& iPose) {
		ioTransform.translation() = iPose.position;
		ioTransform.rotation() = JoltWorld::toEuler(iPose.rotation);
	}

	static void writeWorldSpacePose(scene::Scene& ioScene, const entt::entity iEntity, math::Transform& ioTransform,
									const SpacePose& iPose) {
		if (const auto found = findParentWorld(ioScene, iEntity)) {
			const math::Transform& parentWorld = *found;
			const math::vec4 localPos = math::inverse(parentWorld()) *
										math::vec4{iPose.position.x(), iPose.position.y(), iPose.position.z(), 1.0f};
			ioTransform.translation() = {localPos.x(), localPos.y(), localPos.z()};
			ioTransform.rotation() = JoltWorld::toLocalEuler(parentWorld.rotation(), iPose.rotation);
			return;
		}
		writeRootSpacePose(ioTransform, iPose);
	}

	[[nodiscard]] static auto wrapAngle(const float iAngle) -> float {
		if (iAngle > std::numbers::pi_v<float>)
			return iAngle - 2.f * std::numbers::pi_v<float>;
		if (iAngle < -std::numbers::pi_v<float>)
			return iAngle + 2.f * std::numbers::pi_v<float>;
		return iAngle;
	}

	[[nodiscard]] static auto interpolatedPose(const SyncedBody& iTracked, const float iAlpha) -> BodyPose {
		if (iAlpha >= 1.f)
			return iTracked.current;
		const auto& [p0, a0] = iTracked.previous;
		const auto& [p1, a1] = iTracked.current;
		return {.position = p0 + (p1 - p0) * iAlpha, .angle = wrapAngle(a0 + wrapAngle(a1 - a0) * iAlpha)};
	}

	static void writeRootPose(math::Transform& ioTransform, const BodyPose& iPose) {
		ioTransform.translation().x() = iPose.position.x();
		ioTransform.translation().y() = iPose.position.y();
		ioTransform.rotation().z() = iPose.angle;
	}

	static void writeWorldPose(scene::Scene& ioScene, const entt::entity iEntity, math::Transform& ioTransform,
							   const BodyPose& iPose) {
		if (const auto found = findParentWorld(ioScene, iEntity)) {
			const math::Transform& parentWorld = *found;
			const math::vec4 localPos =
					math::inverse(parentWorld()) *
					math::vec4{iPose.position.x(), iPose.position.y(), ioTransform.translation().z(), 1.0f};
			ioTransform.translation().x() = localPos.x();
			ioTransform.translation().y() = localPos.y();
			ioTransform.rotation().z() = iPose.angle - parentWorld.rotation().z();
			return;
		}
		writeRootPose(ioTransform, iPose);
	}

	// A pair with the sensor of a `Trigger`: the trigger reports it itself (`SceneTrigger`), the scripts get no event.
	[[nodiscard]] auto isSilent(const std::pair<core::UUID, core::UUID>& iPair) const -> bool {
		return triggerOwners.contains(static_cast<uint64_t>(iPair.first)) ||
			   triggerOwners.contains(static_cast<uint64_t>(iPair.second));
	}

	// The partners of a body that goes away stop touching it.
	void forgetContacts(const core::UUID iEntity, const bool iSensor) {
		std::erase_if(contacts, [this, iEntity](const auto& iEntry) -> bool {
			if (iEntry.second.pair.first != iEntity && iEntry.second.pair.second != iEntity)
				return false;
			if (iEntry.second.dormant)
				unlinkDormant(iEntry.first);
			return true;
		});
		const auto entity = static_cast<uint64_t>(iEntity);
		std::erase_if(touching, [this, entity, iEntity, iSensor](const auto& iEntry) -> bool {
			const auto& [first, second] = iEntry.first;
			if (first != entity && second != entity)
				return false;
			const core::UUID other{first == entity ? second : first};
			if (isSilent({iEntity, other}))
				return true;
			collisionEvents.push_back({.entityA = iEntity,
									   .entityB = other,
									   .ended = true,
									   .sensor = iSensor || sensorOwners.contains(static_cast<uint64_t>(other))});
			return true;
		});
	}

	[[nodiscard]] auto find(const uint64_t iBodyId) const -> std::optional<uint32_t> {
		if (iBodyId == 0)
			return std::nullopt;
		if (const auto it = bodies.find(iBodyId); it != bodies.end())
			return it->second;
		return std::nullopt;
	}

	// Highest id of an authored region: the automatic ones are numbered after it.
	static constexpr uint32_t g_firstAutoRegion = 1024;
	// Ids of the regions of the subspaces, above the authored and the automatic ones.
	static constexpr uint32_t g_firstSubspaceRegion = 1U << 20;

	// Where the Jolt origin of this world stands: the scene's floating origin, or the fixed origin of a region.
	[[nodiscard]] auto originOf(const scene::Scene& iScene) const -> math::vec3d {
		return regionId == 0 ? iScene.getWorldOrigin() : regionOrigin;
	}

	[[nodiscard]] auto toWorld(const scene::Scene& iScene, const math::vec3f& iLocal) const -> math::vec3d {
		return originOf(iScene) + toDouble(iLocal);
	}

	// What a position of the scene (relative to its origin) is in this world.
	[[nodiscard]] auto sceneOffset(const scene::Scene& iScene) const -> math::vec3f {
		return regionId == 0 ? math::vec3f{0.f, 0.f, 0.f} : toFloat(iScene.getWorldOrigin() - regionOrigin);
	}

	// The world transform of an entity in the frame of this world: its translation exact in a region.
	[[nodiscard]] auto regionTransform(const scene::Scene& iScene, const scene::Entity& iEntity) const
			-> math::Transform {
		math::Transform world = iScene.getWorldTransform(iEntity);
		if (regionId != 0)
			world.translation() = toFloat(iScene.getEntityWorldPosition(iEntity) - regionOrigin);
		return world;
	}

	// Puts the pose of a description where the entity stands relative to the origin of this world.
	void localise(const scene::Scene& iScene, const scene::Entity& iEntity, BodyDescription& ioDescription) const {
		if (regionId == 0)
			return;
		const math::vec3f local = toFloat(iScene.getEntityWorldPosition(iEntity) - regionOrigin);
		ioDescription.pose.position = {local.x(), local.y()};
		ioDescription.spacePose.position = local;
	}

	// The world holding the body of an entity: a region, or this one.
	[[nodiscard]] auto regionWorldOf(const entt::entity iEntity) -> PhysicsWorld* {
		if (const auto it = regionOf.find(iEntity); it != regionOf.end())
			if (const auto region = regions.find(it->second); region != regions.end())
				return region->second.get();
		return this;
	}

	auto makeRegion(const uint32_t iId, const math::vec3d& iOrigin) -> PhysicsWorld& {
		if (const auto it = regions.find(iId); it != regions.end())
			return *it->second;
		auto region = mkShared<PhysicsWorld>();
		region->regionId = iId;
		region->regionOrigin = iOrigin;
		region->settings = settings;
		region->jolt = mkUniq<JoltWorld>(nullptr);
		region->jolt->setGravity(settings.gravity);
		region->jolt->setSolverIterations(settings.velocitySteps, settings.positionSteps);
		OWL_CORE_DEBUG("Physics: Region {} created at ({}, {}, {}).", iId, iOrigin.x(), iOrigin.y(), iOrigin.z())
		return *regions.emplace(iId, std::move(region)).first->second;
	}

	// The world an entity belongs in: authored, else near the scene origin, else the nearest region, else a new one.
	auto chooseRegion(scene::Scene& ioScene, const entt::entity iEntity, const std::optional<uint32_t>& iCurrent,
					  const std::optional<math::vec3d>& iPosition = std::nullopt) -> PhysicsWorld& {
		const auto& registry = scene::RegistryAccess::get(ioScene);
		const math::vec3d position =
				iPosition.value_or(ioScene.getEntityWorldPosition(scene::Entity{iEntity, &ioScene}));
		if (const uint32_t subspace = ioScene.getSubspaceOf(scene::Entity{iEntity, &ioScene}); subspace > 0)
			return makeRegion(g_firstSubspaceRegion + subspace, position);
		if (const auto* authored = registry.try_get<scene::component::PhysicsRegion>(iEntity);
			authored != nullptr && authored->region > 0)
			return makeRegion(authored->region, position);
		const double radius = settings.regionRadius;
		if (radius <= 0.0)
			return *this;
		if (iCurrent && *iCurrent != 0 && (position - ioScene.getWorldOrigin()).norm() <= radius * 0.5)
			return *this;
		if (iCurrent) {
			if (*iCurrent == 0) {
				if ((position - ioScene.getWorldOrigin()).norm() <= radius)
					return *this;
			} else if (const auto it = regions.find(*iCurrent);
					   it != regions.end() && (position - it->second->regionOrigin).norm() <= radius) {
				return *it->second;
			}
		}
		const double reach = iCurrent ? radius * 0.5 : radius;
		if ((position - ioScene.getWorldOrigin()).norm() <= reach)
			return *this;
		PhysicsWorld* nearest = nullptr;
		double best = reach;
		for (const auto& [id, region]: regions) {
			if (id < g_firstAutoRegion)
				continue;
			if (const double distance = (position - region->regionOrigin).norm(); distance <= best) {
				best = distance;
				nearest = region.get();
			}
		}
		if (nearest != nullptr)
			return *nearest;
		return makeRegion(nextRegion++, position);
	}

	// The world a new body goes to; remembered when it is not this one.
	auto routeFor(scene::Scene& ioScene, const entt::entity iEntity) -> PhysicsWorld& {
		const auto& registry = scene::RegistryAccess::get(ioScene);
		if (settings.regionRadius <= 0.0 && !registry.any_of<scene::component::PhysicsRegion>(iEntity) &&
			ioScene.getSubspaceOf(scene::Entity{iEntity, &ioScene}) == 0)
			return *this;
		const auto* body = registry.try_get<scene::component::PhysicBody>(iEntity);
		if (body != nullptr && body->body.part) {
			if (const auto root = assemblyRootOf(ioScene, scene::Entity{iEntity, &ioScene}); root)
				return *regionWorldOf(*root);
			return *this;
		}
		auto& target = chooseRegion(ioScene, iEntity, std::nullopt);
		if (&target != this)
			regionOf[iEntity] = target.regionId;
		return target;
	}

	// Moves a free body to another world: it keeps its velocity and its exact world position.
	void migrate(scene::Scene& ioScene, const entt::entity iEntity, PhysicsWorld& iFrom, PhysicsWorld& iTo) {
		auto& registry = scene::RegistryAccess::get(ioScene);
		auto& sbody = registry.get<scene::component::PhysicBody>(iEntity).body;
		const auto body = iFrom.find(sbody.bodyId);
		if (!body)
			return;
		const math::vec3f linear = iFrom.jolt->getSpaceVelocity(*body);
		const math::vec3f angular = iFrom.jolt->getSpaceAngularVelocity(*body);
		const math::vec3d position = iFrom.toWorld(ioScene, iFrom.jolt->getSpacePose(*body).position);
		if (!registry.all_of<scene::component::WorldPosition>(iEntity))
			registry.emplace<scene::component::WorldPosition>(iEntity);
		registry.get<scene::component::WorldPosition>(iEntity).position = position;
		ioScene.syncWorldPositions();
		iFrom.release(sbody.bodyId);
		iFrom.forgetAssembly(iEntity);
		if (iTo.regionId == 0)
			regionOf.erase(iEntity);
		else
			regionOf[iEntity] = iTo.regionId;
		iTo.createPhysicBody(ioScene, iEntity);
		if (const auto created = iTo.find(sbody.bodyId); created) {
			iTo.jolt->setSpaceVelocity(*created, linear);
			iTo.jolt->setSpaceAngularVelocity(*created, angular);
		}
	}

	// A free body that left the radius of its region (or whose authored region changed) goes to the right world.
	void migrateBodies(scene::Scene& ioScene) {
		if (settings.regionRadius <= 0.0 && regions.empty() && regionOf.empty() &&
			scene::RegistryAccess::get(ioScene).view<scene::component::Subspace>().empty())
			return;
		struct Move {
			entt::entity entity;
			PhysicsWorld* from;
			PhysicsWorld* to;
		};
		std::vector<Move> moves;
		const auto& registry = scene::RegistryAccess::get(ioScene);
		const auto consider = [&](PhysicsWorld& iWorld) -> void {
			for (const auto& tracked: iWorld.synced) {
				const auto* body = registry.try_get<scene::component::PhysicBody>(tracked.entity);
				if (body == nullptr || body->body.type == scene::SceneBody::BodyType::Static || body->body.part ||
					iWorld.partsOf.contains(tracked.entity) ||
					registry.any_of<scene::component::PhysicJoint, scene::component::WheeledVehicle,
									scene::component::CharacterController>(tracked.entity))
					continue;
				auto& target = chooseRegion(ioScene, tracked.entity, iWorld.regionId,
											iWorld.toWorld(ioScene, iWorld.jolt->getSpacePose(tracked.body).position));
				if (&target != &iWorld)
					moves.push_back({.entity = tracked.entity, .from = &iWorld, .to = &target});
			}
		};
		consider(*this);
		for (const auto& region: regions | std::views::values) consider(*region);
		for (const auto& move: moves) migrate(ioScene, move.entity, *move.from, *move.to);
	}

	// A region without a body is closed.
	void dropEmptyRegions() {
		std::erase_if(regions, [](const auto& iEntry) -> bool {
			const auto& region = *iEntry.second;
			return region.bodies.empty() && region.pendingBodies.empty() && region.pendingJoints.empty();
		});
	}

	// The bodies of a region copy their pose to the entities as a world position in double: the exact one.
	void writeRegionTransforms(scene::Scene& ioScene, const float iAlpha) const {
		auto& registry = scene::RegistryAccess::get(ioScene);
		for (const auto& tracked: synced) {
			auto* transform = registry.try_get<scene::component::Transform>(tracked.entity);
			if (transform == nullptr)
				continue;
			if (registry.get<scene::component::Hierarchy>(tracked.entity).parentId != core::UUID{0})
				continue;
			if (!registry.all_of<scene::component::WorldPosition>(tracked.entity))
				registry.emplace<scene::component::WorldPosition>(tracked.entity);
			auto& world = registry.get<scene::component::WorldPosition>(tracked.entity);
			if (tracked.space) {
				const SpacePose pose = interpolatedSpacePose(tracked, iAlpha);
				world.position = regionOrigin + toDouble(pose.position);
				transform->transform.rotation() = JoltWorld::toEuler(pose.rotation);
			} else {
				const BodyPose pose = interpolatedPose(tracked, iAlpha);
				world.position = {regionOrigin.x() + static_cast<double>(pose.position.x()),
								  regionOrigin.y() + static_cast<double>(pose.position.y()), world.position.z()};
				transform->transform.rotation().z() = pose.angle;
			}
		}
	}

	// Creates the body and names it for the components; 0 when Jolt refused it.
	auto create(const BodyDescription& iDescription, const scene::Entity& iOwner) -> uint64_t {
		return create(iDescription, iOwner.getUUID());
	}

	auto create(const BodyDescription& iDescription, const core::UUID iOwner) -> uint64_t {
		const auto body = jolt->createBody(iDescription);
		if (!body)
			return 0;
		const uint64_t bodyId = nextId++;
		bodies[bodyId] = *body;
		bodyOwners[*body] = iOwner;
		if (iDescription.dimension == scene::SceneBody::Dimension::Space)
			spaceBodies.insert(*body);
		if (iDescription.sensor) {
			sensorBodies.insert(*body);
			sensorOwners.insert(static_cast<uint64_t>(iOwner));
		}
		return bodyId;
	}

	auto createPatch(const BodyDescription& iDescription, const core::UUID iPlanet) -> uint64_t override {
		return create(iDescription, iPlanet);
	}

	// Only the contacts of this patch end: the planet goes on touching the bodies resting on its other patches.
	void releasePatch(uint64_t& ioBodyId) override {
		if (const auto it = bodies.find(ioBodyId); it != bodies.end()) {
			const uint32_t body = it->second;
			for (auto contact = contacts.begin(); contact != contacts.end();) {
				const auto current = contact++;
				if (current->first.bodyA == body || current->first.bodyB == body)
					removeContact(current);
			}
			bodyOwners.erase(body);
			spaceBodies.erase(body);
			jolt->destroyBody(body);
			bodies.erase(it);
		}
		ioBodyId = 0;
	}

	void placePatch(const uint64_t iBodyId, const SpacePose& iPose) override {
		if (const auto body = find(iBodyId); body)
			jolt->setSpacePose(*body, iPose);
	}

	[[nodiscard]] auto getPatchOrigin(const scene::Scene& iScene) const -> math::vec3d override {
		return originOf(iScene);
	}

	void movePatch(const uint64_t iBodyId, const SpacePose& iPose, const double iSeconds) override {
		if (const auto body = find(iBodyId); body)
			jolt->moveKinematic(*body, iPose, static_cast<float>(iSeconds));
	}

	// Hamilton product of two unit quaternions (x, y, z, w): `iFirst` applied after `iSecond`.
	[[nodiscard]] static auto multiply(const math::vec4f& iFirst, const math::vec4f& iSecond) -> math::vec4f {
		const float ax = iFirst.x();
		const float ay = iFirst.y();
		const float az = iFirst.z();
		const float aw = iFirst.w();
		const float bx = iSecond.x();
		const float by = iSecond.y();
		const float bz = iSecond.z();
		const float bw = iSecond.w();
		return {aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
				aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz};
	}

	// Static and kinematic bodies with an `anchor` ride on it: moved with its frame, the kinematic ones at its speed.
	void followAnchors(scene::Scene& ioScene, const double iSeconds, const bool iWarped) {
		const auto& registry = scene::RegistryAccess::get(ioScene);
		const math::vec3d origin = ioScene.getWorldOrigin();
		for (const auto& tracked: synced) {
			const auto* physicBody = registry.try_get<scene::component::PhysicBody>(tracked.entity);
			if (physicBody == nullptr || !tracked.space || physicBody->body.anchor == core::UUID{0} ||
				physicBody->body.type == scene::SceneBody::BodyType::Dynamic) {
				anchored.erase(tracked.entity);
				continue;
			}
			const auto& body = physicBody->body;
			const scene::Entity anchor = ioScene.findEntityByUUID(body.anchor);
			if (!anchor)
				continue;
			const auto frame = scene::component::getPlanetFrame(ioScene, anchor);
			auto& hold = anchored[tracked.entity];
			if (hold.anchor != body.anchor) {
				const auto pose = jolt->getSpacePose(tracked.body);
				const math::vec4f turn = frameRotation(frame);
				hold = {.anchor = body.anchor,
						.local = frame.toLocal(toDouble(pose.position) + origin),
						.rotation = multiply({-turn.x(), -turn.y(), -turn.z(), turn.w()}, pose.rotation),
						.frame = frame,
						.moving = false};
				continue;
			}
			const bool kinematic = body.type == scene::SceneBody::BodyType::Kinematic && !iWarped;
			if (frame == hold.frame && !(kinematic && hold.moving))
				continue;
			hold.moving = frame != hold.frame;
			hold.frame = frame;
			const SpacePose target{.position = toFloat(frame.toWorld(hold.local) - origin),
								   .rotation = multiply(frameRotation(frame), hold.rotation)};
			if (kinematic)
				jolt->moveKinematic(tracked.body, target, static_cast<float>(iSeconds));
			else
				jolt->setSpacePose(tracked.body, target);
		}
	}

	// A body at rest on a ground that moves (`SceneBody::freezeAtRest`), watched or frozen.
	struct GroundRest {
		// Planet or anchor whose frame the ground turns with.
		core::UUID ground{0};
		// Place and rotation in that frame.
		math::vec3d local{0.0, 0.0, 0.0};
		math::vec4f rotation{0.f, 0.f, 0.f, 1.f};
		// Steps at that place.
		uint32_t steps = 0;
		// Out of the solver, moved with the ground.
		bool frozen = false;
		// Frozen for its own field, not for a body it is joined to.
		bool asking = false;
	};

	// Time at the same place before a body freezes, in seconds, and how far it may stir meanwhile (metres, half turn).
	static constexpr double g_restSeconds = 1.0;
	static constexpr double g_restShift = 0.03;
	static constexpr float g_restTurn = 0.015f;

	[[nodiscard]] auto isFrozen(const uint32_t iBody) const -> bool {
		const auto it = rests.find(iBody);
		return it != rests.end() && it->second.frozen;
	}

	// Something acts on a body: it is not at rest, and a frozen one goes back to the solver with all it holds.
	void disturb(const uint32_t iBody) {
		const auto it = rests.find(iBody);
		if (it == rests.end())
			return;
		it->second.steps = 0;
		if (!std::exchange(it->second.frozen, false))
			return;
		std::vector<uint32_t> group{iBody};
		const auto thaw = [&](const uint32_t iOther) -> void {
			const auto other = rests.find(iOther);
			if (other == rests.end() || !std::exchange(other->second.frozen, false))
				return;
			other->second.steps = 0;
			group.push_back(iOther);
		};
		const auto links = jolt->getJointLinks();
		// The group grows while it is walked.
		size_t next = 0;
		while (next < group.size()) {
			const uint32_t body = group[next++];
			for (const auto& link: links) {
				if (link.body == body && link.other)
					thaw(*link.other);
				if (link.other == body && link.body)
					thaw(*link.body);
			}
			// Its contacts begin again in the solver, or end.
			const auto [first, last] = dormantByBody.equal_range(body);
			for (auto entry = first; entry != last; ++entry) {
				const auto& contact = entry->second;
				waking.insert(contact);
				if (const auto tracked = contacts.find(contact); tracked != contacts.end())
					tracked->second.awakeSteps = 0;
				thaw(contact.bodyA == body ? contact.bodyB : contact.bodyA);
			}
		}
		for (const uint32_t body: group) jolt->unfreeze(body);
	}

	// A body goes away: what was frozen with it or on it goes back to the solver.
	void disturbAround(const uint32_t iBody) {
		if (rests.empty())
			return;
		disturb(iBody);
		std::vector<uint32_t> resting;
		const auto [first, last] = dormantByBody.equal_range(iBody);
		for (auto entry = first; entry != last; ++entry)
			resting.push_back(entry->second.bodyA == iBody ? entry->second.bodyB : entry->second.bodyA);
		for (const uint32_t body: resting) disturb(body);
	}

	// Both bodies of a joint are disturbed: it was built, broken or driven.
	void disturbJoint(const uint32_t iJoint) {
		if (rests.empty())
			return;
		const auto [body, other] = jolt->getJointLink(iJoint);
		if (body)
			disturb(*body);
		if (other)
			disturb(*other);
	}

	// The frozen bodies move with their ground; during a time warp, at once to where it stands.
	void rideGround(scene::Scene& ioScene, const double iSeconds, const bool iWarped) {
		if (rests.empty())
			return;
		std::vector<uint32_t> left;
		for (const auto& [body, rest]: rests) {
			if (!rest.frozen)
				continue;
			const scene::Entity ground = ioScene.findEntityByUUID(rest.ground);
			const scene::Entity entity = ioScene.findEntityByUUID(ownerOf(body).value_or(core::UUID{0}));
			if (!ground || !entity ||
				(rest.asking && !entity.getComponent<scene::component::PhysicBody>().body.freezeAtRest)) {
				left.push_back(body);
				continue;
			}
			const auto frame = scene::component::getPlanetFrame(ioScene, ground);
			const SpacePose target{.position = toFloat(frame.toWorld(rest.local) - originOf(ioScene)),
								   .rotation = multiply(frameRotation(frame), rest.rotation)};
			if (!iWarped) {
				jolt->moveKinematic(body, target, static_cast<float>(iSeconds));
				continue;
			}
			jolt->setSpacePose(body, target);
			const math::vec3d centre = toWorld(ioScene, jolt->getCenterOfMass(body));
			jolt->setSpaceVelocity(body, toFloat(scene::component::getCarriedVelocity(ioScene, ground, centre)));
			if (ground.hasComponent<scene::component::Spin>())
				jolt->setSpaceAngularVelocity(
						body, toFloat(ground.getComponent<scene::component::Spin>().getAngularVelocity()));
		}
		for (const uint32_t body: left) disturb(body);
	}

	// The entity whose frame a body out of the solver moves with: a planet, an anchor, the ground of a frozen body.
	[[nodiscard]] auto groundUnder(const scene::Scene& iScene, const uint32_t iBody) const -> core::UUID {
		if (const auto it = rests.find(iBody); it != rests.end() && it->second.frozen)
			return it->second.ground;
		const auto owner = ownerOf(iBody);
		const scene::Entity entity = owner ? iScene.findEntityByUUID(*owner) : scene::Entity{};
		if (!entity || jolt->isDynamic(iBody))
			return core::UUID{0};
		if (entity.hasComponent<scene::component::Planet>())
			return *owner;
		return entity.hasComponent<scene::component::PhysicBody>()
					   ? entity.getComponent<scene::component::PhysicBody>().body.anchor
					   : core::UUID{0};
	}

	// Bodies joined together and the ground one of them rests on; no ground when they cannot freeze.
	struct RestGroup {
		std::vector<uint32_t> bodies;
		core::UUID ground{0};
	};

	[[nodiscard]] auto gatherRestGroup(const scene::Scene& iScene, const uint32_t iBody,
									   const std::set<uint32_t>& iFree, const std::vector<JointLink>& iLinks) const
			-> RestGroup {
		RestGroup group{.bodies = {iBody}};
		bool blocked = false;
		const auto join = [&](const std::optional<uint32_t>& iOther) -> void {
			if (iOther && std::ranges::contains(group.bodies, *iOther))
				return;
			if (iOther && iFree.contains(*iOther)) {
				group.bodies.push_back(*iOther);
				return;
			}
			const core::UUID ground = iOther ? groundUnder(iScene, *iOther) : core::UUID{0};
			blocked = blocked || ground == core::UUID{0};
			if (group.ground == core::UUID{0})
				group.ground = ground;
		};
		// The group grows while it is walked.
		size_t next = 0;
		while (next < group.bodies.size()) {
			const uint32_t body = group.bodies[next++];
			for (const auto& link: iLinks) {
				if (link.body == body)
					join(link.other);
				else if (link.other == body)
					join(link.body);
			}
		}
		if (blocked) {
			group.ground = core::UUID{0};
			return group;
		}
		for (const auto& [contact, tracked]: contacts) {
			if (group.ground != core::UUID{0})
				break;
			if (isSensorContact(contact))
				continue;
			if (std::ranges::contains(group.bodies, contact.bodyA))
				group.ground = groundUnder(iScene, contact.bodyB);
			else if (std::ranges::contains(group.bodies, contact.bodyB))
				group.ground = groundUnder(iScene, contact.bodyA);
		}
		return group;
	}

	// Steps a body has kept its place in the frame of its ground.
	auto watchRest(const scene::Scene& iScene, const uint32_t iBody, const core::UUID iGround,
				   const scene::component::PlanetFrame& iFrame) -> uint32_t {
		const auto pose = jolt->getSpacePose(iBody);
		const math::vec3d local = iFrame.toLocal(toWorld(iScene, pose.position));
		const math::vec4f rotation = multiply(conjugate(frameRotation(iFrame)), pose.rotation);
		auto& rest = rests[iBody];
		const math::vec4f turn = multiply(conjugate(rest.rotation), rotation);
		const bool same = rest.ground == iGround && (local - rest.local).norm() <= g_restShift &&
						  math::vec3f{turn.x(), turn.y(), turn.z()}.norm() <= g_restTurn;
		if (same)
			return ++rest.steps;
		rest = {.ground = iGround, .local = local, .rotation = rotation};
		return 0;
	}

	// After a step, the bodies that ask for it and rest on a ground that moves leave the solver, with those they hold.
	void judgeRests(scene::Scene& ioScene, const double iStepSeconds) {
		std::vector<uint32_t> asking;
		const auto& registry = scene::RegistryAccess::get(ioScene);
		for (const auto& tracked: synced)
			if (tracked.space && registry.get<scene::component::PhysicBody>(tracked.entity).body.freezeAtRest &&
				isFree(ioScene, tracked) != nullptr)
				asking.push_back(tracked.body);
		std::set<uint32_t> judged;
		if (!asking.empty()) {
			std::set<uint32_t> free;
			for (const auto& tracked: synced)
				if (tracked.space && isFree(ioScene, tracked) != nullptr)
					free.insert(tracked.body);
			// The wheels of a vehicle need the solver.
			for (const auto entity: vehicles | std::views::values)
				if (const auto body = bodyOf(ioScene, entity); body)
					free.erase(*body);
			const auto links = jolt->getJointLinks();
			for (const uint32_t body: asking) {
				if (!free.contains(body) || judged.contains(body))
					continue;
				const auto group = gatherRestGroup(ioScene, body, free, links);
				const scene::Entity ground = ioScene.findEntityByUUID(group.ground);
				if (group.ground == core::UUID{0} || !ground)
					continue;
				judged.insert(group.bodies.begin(), group.bodies.end());
				const auto frame = scene::component::getPlanetFrame(ioScene, ground);
				uint32_t steps = std::numeric_limits<uint32_t>::max();
				for (const uint32_t member: group.bodies)
					steps = std::min(steps, watchRest(ioScene, member, group.ground, frame));
				if (static_cast<double>(steps) * iStepSeconds < g_restSeconds)
					continue;
				for (const uint32_t member: group.bodies) {
					const auto pose = jolt->getSpacePose(member);
					rests[member] = {.ground = group.ground,
									 .local = frame.toLocal(toWorld(ioScene, pose.position)),
									 .rotation = multiply(conjugate(frameRotation(frame)), pose.rotation),
									 .steps = steps,
									 .frozen = true,
									 .asking = std::ranges::contains(asking, member)};
					jolt->freeze(member);
				}
			}
		}
		std::erase_if(rests, [&judged](const auto& iEntry) -> bool {
			return !iEntry.second.frozen && !judged.contains(iEntry.first);
		});
	}

	// Margin added to the reach of a body asking for terrain patches, in metres.
	static constexpr float g_patchMargin = 0.5f;

	// Every dynamic body asks, awake or asleep: what rests on the ground keeps its patches.
	void streamPlanetPatches(scene::Scene& ioScene, const double iStepSeconds, const bool iWarped) {
		planetColliders.trackPlanets(ioScene, *this, iStepSeconds, iWarped);
		if (!planetColliders.hasPlanets())
			return;
		planetProbes.clear();
		const auto& registry = scene::RegistryAccess::get(ioScene);
		for (const auto& tracked: synced) {
			if (registry.get<scene::component::PhysicBody>(tracked.entity).body.type !=
				scene::SceneBody::BodyType::Dynamic)
				continue;
			const auto [centre, half] = jolt->getBounds(tracked.body);
			const float motion = jolt->getSpaceVelocity(tracked.body).norm() * static_cast<float>(iStepSeconds) * 2.f;
			planetProbes.push_back({.centre = centre, .reach = half.norm() + motion + g_patchMargin});
		}
		planetColliders.stream(ioScene, planetProbes, *this);
	}

	// Reads no component, so it is safe inside a destruction signal.
	void release(uint64_t& ioBodyId) {
		if (ioBodyId == 0)
			return;
		if (const auto it = bodies.find(ioBodyId); it != bodies.end()) {
			disturbAround(it->second);
			if (const auto owner = bodyOwners.find(it->second); owner != bodyOwners.end()) {
				const bool sensor = sensorBodies.erase(it->second) > 0;
				if (sensor)
					sensorOwners.erase(static_cast<uint64_t>(owner->second));
				forgetContacts(owner->second, sensor);
				bodyOwners.erase(owner);
			}
			heldBodies.erase(it->second);
			rests.erase(it->second);
			spaceBodies.erase(it->second);
			jolt->destroyBody(it->second);
			bodies.erase(it);
		}
		untrackBody(ioBodyId);
		ioBodyId = 0;
	}

	[[nodiscard]] static auto poseOf(const math::Transform& iWorldTransform) -> BodyPose {
		return {.position = {iWorldTransform.translation().x(), iWorldTransform.translation().y()},
				.angle = iWorldTransform.rotation().z()};
	}

	// A body Owl moves itself (raycast door or pushwall): kinematic, upright, one box.
	[[nodiscard]] static auto movedBlock(const math::Transform& iWorldTransform, const math::vec2f& iHalfExtents)
			-> BodyDescription {
		return {.type = scene::SceneBody::BodyType::Kinematic,
				.fixedRotation = true,
				.pose = poseOf(iWorldTransform),
				.spacePose = {},
				.boxes = {{.halfExtents = iHalfExtents}},
				.meshVertices = {},
				.meshIndices = {},
				.parts = {},
				.mass = std::nullopt};
	}

	// The collider of an entity's PhysicBody at its world pose, without its parts.
	[[nodiscard]] static auto describe(scene::Scene& ioScene, const scene::Entity& iEntity) -> BodyDescription {
		return describe(ioScene, iEntity, iEntity.getComponent<scene::component::PhysicBody>().body);
	}

	[[nodiscard]] static auto describe(scene::Scene& ioScene, const scene::Entity& iEntity,
									   const scene::SceneBody& sbody) -> BodyDescription {
		const math::Transform worldTransform = ioScene.getWorldTransform(iEntity);
		const bool space = sbody.dimension == scene::SceneBody::Dimension::Space;
		const auto& scale = worldTransform.scale();
		BodyDescription description{.type = sbody.type,
									.fixedRotation = sbody.fixedRotation,
									.dimension = sbody.dimension,
									.pose = poseOf(worldTransform),
									.spacePose = {.position = worldTransform.translation(),
												  .rotation = JoltWorld::toRotation(worldTransform.rotation())},
									.boxes = {},
									.shape = sbody.shape,
									.size = {sbody.colliderSize.x() * scale.x(), sbody.colliderSize.y() * scale.y(),
											 sbody.colliderSize.z() * scale.z()},
									.density = sbody.density,
									.friction = sbody.friction,
									.restitution = sbody.restitution,
									.sensor = sbody.sensor,
									.layer = sbody.layer,
									.mask = sbody.mask,
									.meshVertices = {},
									.meshIndices = {},
									.parts = {},
									.mass = std::nullopt};
		if (sbody.shape == scene::SceneBody::Shape::ConvexHull || sbody.shape == scene::SceneBody::Shape::Mesh)
			readMesh(ioScene, iEntity, scale, description);
		if (!space && sbody.shape == scene::SceneBody::Shape::Box)
			description.boxes.push_back({.halfExtents = {sbody.colliderSize.x() * scale.x() * 0.5f,
														 sbody.colliderSize.y() * scale.y() * 0.5f}});
		return description;
	}

	void createPhysicBody(scene::Scene& ioScene, const entt::entity iEntity) {
		if (const auto* position =
					scene::RegistryAccess::get(ioScene).try_get<scene::component::WorldPosition>(iEntity);
			position != nullptr && position->frame != ioScene.getActiveFrame()) {
			scene::RegistryAccess::get(ioScene).get<scene::component::PhysicBody>(iEntity).body.bodyId = 0;
			return;
		}
		const scene::Entity entity{iEntity, &ioScene};
		auto& [sbody] = entity.getComponent<scene::component::PhysicBody>();
		if (sbody.part) {
			if (const auto root = assemblyRootOf(ioScene, entity); root) {
				joinPart(ioScene, iEntity, *root);
				return;
			}
			OWL_CORE_WARN("Physics: Part '{}' has no ancestor body to join, it gets a body of its own.",
						  entity.getName())
		}
		const bool space = sbody.dimension == scene::SceneBody::Dimension::Space;
		auto description = describe(ioScene, entity);
		localise(ioScene, entity, description);
		sbody.bodyId = create(description, entity);
		if (sbody.bodyId == 0)
			return;
		trackBody(iEntity, sbody.bodyId, bodies[sbody.bodyId], space);
		if (sbody.type == scene::SceneBody::BodyType::Dynamic && (sbody.gravityScale < 1.f || sbody.gravityScale > 1.f))
			jolt->setGravityFactor(bodies[sbody.bodyId], sbody.gravityScale);
		if (const auto it = partsOf.find(iEntity); it != partsOf.end() && !it->second.empty())
			rebuildAssembly(ioScene, iEntity);
	}

	// The nearest ancestor holding a body of its own and of the same dimension: the body a part merges into.
	[[nodiscard]] static auto assemblyRootOf(const scene::Scene& iScene, const scene::Entity& iPart)
			-> std::optional<entt::entity> {
		const auto dimension = iPart.getComponent<scene::component::PhysicBody>().body.dimension;
		core::UUID parentId = iPart.getComponent<scene::component::Hierarchy>().parentId;
		while (parentId != core::UUID{0}) {
			const scene::Entity parent = iScene.findEntityByUUID(parentId);
			if (!parent)
				return std::nullopt;
			if (const auto* body = scene::RegistryAccess::get(iScene).try_get<scene::component::PhysicBody>(
						static_cast<entt::entity>(parent));
				body != nullptr && !body->body.part)
				return body->body.dimension == dimension ? std::optional{static_cast<entt::entity>(parent)}
														 : std::nullopt;
			parentId = parent.getComponent<scene::component::Hierarchy>().parentId;
		}
		return std::nullopt;
	}

	// Merges a part into the body of its root (created first when the root waits for its body).
	void joinPart(scene::Scene& ioScene, const entt::entity iPart, const entt::entity iRoot) {
		partRoot[iPart] = iRoot;
		auto& parts = partsOf[iRoot];
		const auto uuidOf = [&ioScene](const entt::entity iEntity) -> uint64_t {
			return static_cast<uint64_t>(scene::Entity{iEntity, &ioScene}.getUUID());
		};
		// Parts in UUID order, so the collider is the same whatever order they joined in.
		parts.insert(std::ranges::upper_bound(parts, uuidOf(iPart), {}, uuidOf), iPart);
		if (scene::RegistryAccess::get(ioScene).get<scene::component::PhysicBody>(iRoot).body.bodyId != 0)
			rebuildAssembly(ioScene, iRoot);
	}

	// Takes a part out (with `iOwnBody`, flying on at the speed of its point); `ioDeferred` keeps the root to rebuild.
	void leavePart(scene::Scene& ioScene, const entt::entity iPart, const bool iOwnBody,
				   std::vector<entt::entity>* ioDeferred = nullptr) {
		const auto it = partRoot.find(iPart);
		if (it == partRoot.end())
			return;
		const entt::entity root = it->second;
		partRoot.erase(it);
		if (const auto parts = partsOf.find(root); parts != partsOf.end()) {
			std::erase(parts->second, iPart);
			if (parts->second.empty())
				partsOf.erase(parts);
		}
		const auto* rootBody = scene::RegistryAccess::get(ioScene).try_get<scene::component::PhysicBody>(root);
		const auto rootJolt = rootBody != nullptr ? find(rootBody->body.bodyId) : std::nullopt;
		if (rootJolt && ioDeferred == nullptr)
			rebuildAssembly(ioScene, root);
		else if (rootJolt && !std::ranges::contains(*ioDeferred, root))
			ioDeferred->push_back(root);
		if (!iOwnBody)
			return;
		const scene::Entity part{iPart, &ioScene};
		auto& sbody = part.getComponent<scene::component::PhysicBody>().body;
		sbody.part = false;
		createPhysicBody(ioScene, iPart);
		const auto own = find(sbody.bodyId);
		if (!own || !rootJolt || sbody.type != scene::SceneBody::BodyType::Dynamic)
			return;
		const math::vec3f point =
				partsOf.contains(iPart) ? jolt->getCenterOfMass(*own) : ioScene.getWorldTransform(part).translation();
		const math::vec3f velocity = jolt->getPointVelocity(*rootJolt, point);
		if (sbody.dimension == scene::SceneBody::Dimension::Space) {
			jolt->setSpaceVelocity(*own, velocity);
			jolt->setSpaceAngularVelocity(*own, jolt->getSpaceAngularVelocity(*rootJolt));
		} else {
			jolt->setLinearVelocity(*own, {velocity.x(), velocity.y()});
			jolt->setAngularVelocity(*own, jolt->getAngularVelocity(*rootJolt));
		}
	}

	// The parts of the same assembly below `iPart` in the hierarchy move to `iPart`, which then leaves it as their root.
	void moveSubtreeParts(scene::Scene& ioScene, const entt::entity iPart) {
		const auto root = partRoot.find(iPart);
		if (root == partRoot.end())
			return;
		const auto parts = partsOf.find(root->second);
		if (parts == partsOf.end())
			return;
		const core::UUID top = scene::Entity{iPart, &ioScene}.getUUID();
		const auto isBelow = [&ioScene, top](const entt::entity iEntity) -> bool {
			core::UUID parentId = scene::Entity{iEntity, &ioScene}.getComponent<scene::component::Hierarchy>().parentId;
			while (parentId != core::UUID{0}) {
				if (parentId == top)
					return true;
				const scene::Entity parent = ioScene.findEntityByUUID(parentId);
				if (!parent)
					return false;
				parentId = parent.getComponent<scene::component::Hierarchy>().parentId;
			}
			return false;
		};
		std::vector<entt::entity> moved;
		for (const auto entity: parts->second)
			if (isBelow(entity))
				moved.push_back(entity);
		const auto newRoot = iPart;
		for (const auto movedPart: moved) {
			std::erase(parts->second, movedPart);
			joinPart(ioScene, movedPart, newRoot);
		}
	}

	[[nodiscard]] auto massOverride(const entt::entity iEntity) const -> std::optional<float> {
		const auto it = partMass.find(iEntity);
		return it != partMass.end() ? std::optional{it->second} : std::nullopt;
	}

	// The collider of a root rebuilt with its parts placed relative to it.
	void rebuildAssembly(scene::Scene& ioScene, const entt::entity iRoot) {
		const scene::Entity root{iRoot, &ioScene};
		const auto body = find(root.getComponent<scene::component::PhysicBody>().body.bodyId);
		if (!body)
			return;
		disturb(*body);
		BodyDescription description = describe(ioScene, root);
		localise(ioScene, root, description);
		description.mass = massOverride(iRoot);
		const math::Transform rootWorld = ioScene.getWorldTransform(root);
		const math::Transform rootFrame{rootWorld.translation(), rootWorld.rotation()};
		const math::mat4 toRoot = math::inverse(rootFrame());
		if (const auto it = partsOf.find(iRoot); it != partsOf.end()) {
			for (const auto entity: it->second) {
				const scene::Entity part{entity, &ioScene};
				BodyDescription shape = describe(ioScene, part);
				shape.type = description.type;
				shape.mass = massOverride(entity);
				const math::Transform partWorld = ioScene.getWorldTransform(part);
				const math::vec4 local = toRoot * math::vec4{partWorld.translation().x(), partWorld.translation().y(),
															 partWorld.translation().z(), 1.f};
				shape.pose = {.position = {local.x(), local.y()},
							  .angle = partWorld.rotation().z() - rootWorld.rotation().z()};
				shape.spacePose = {.position = {local.x(), local.y(), local.z()},
								   .rotation = JoltWorld::toRotation(JoltWorld::toLocalEuler(
										   rootWorld.rotation(), JoltWorld::toRotation(partWorld.rotation())))};
				description.parts.push_back(std::move(shape));
			}
		}
		std::ignore = jolt->setShape(*body, description);
		if (const auto watch = loadWatches.find(iRoot); watch != loadWatches.end())
			watch->second.measured = false;
	}

	// The masses of a root's colliders set on its body without building them again; false when it needs a rebuild.
	auto setAssemblyMasses(const scene::Scene& iScene, const entt::entity iRoot) -> bool {
		const auto* rootBody = scene::RegistryAccess::get(iScene).try_get<scene::component::PhysicBody>(iRoot);
		const auto body = rootBody != nullptr ? find(rootBody->body.bodyId) : std::nullopt;
		if (!body)
			return true;
		std::vector<std::optional<float>> masses{massOverride(iRoot)};
		if (const auto it = partsOf.find(iRoot); it != partsOf.end())
			for (const auto part: it->second) masses.push_back(massOverride(part));
		return jolt->setColliderMasses(*body, masses);
	}

	// The body an entity moves: its own, or the one of the assembly it is a part of.
	[[nodiscard]] auto bodyOf(const scene::Scene& iScene, const entt::entity iEntity) const -> std::optional<uint32_t> {
		const auto it = partRoot.find(iEntity);
		const entt::entity owner = it != partRoot.end() ? it->second : iEntity;
		const auto* body = scene::RegistryAccess::get(iScene).try_get<scene::component::PhysicBody>(owner);
		return body != nullptr ? find(body->body.bodyId) : std::nullopt;
	}

	// Measures the load of the breakable joints after a step; a joint over its threshold breaks.
	void breakOverloadedJoints(scene::Scene& ioScene, const float iSubStepSeconds) {
		for (auto it = breakableJoints.begin(); it != breakableJoints.end();) {
			auto* component = scene::RegistryAccess::get(ioScene).try_get<scene::component::PhysicJoint>(it->second);
			if (component == nullptr || component->joint.jointId != it->first) {
				it = breakableJoints.erase(it);
				continue;
			}
			auto& sjoint = component->joint;
			const auto [force, torque] = jolt->getJointLoad(it->first, iSubStepSeconds);
			if ((sjoint.breakForce <= 0.f || force <= sjoint.breakForce) &&
				(sjoint.breakTorque <= 0.f || torque <= sjoint.breakTorque)) {
				++it;
				continue;
			}
			disturbJoint(it->first);
			jolt->destroyJoint(it->first);
			sjoint.jointId = 0;
			jointBreaks.push_back({.entity = scene::Entity{it->second, &ioScene}.getUUID(),
								   .connected = sjoint.connected,
								   .force = force,
								   .torque = torque});
			it = breakableJoints.erase(it);
		}
	}

	// The collider of a mesh shape is the mesh of the entity's MeshRenderer, scaled like the entity.
	static void readMesh(const scene::Scene& iScene, const scene::Entity& iEntity, const math::vec3f& iScale,
						 BodyDescription& ioDescription) {
		const auto* renderer = iEntity.hasComponent<scene::component::MeshRenderer>()
									   ? &iEntity.getComponent<scene::component::MeshRenderer>()
									   : nullptr;
		shared<renderer::MeshResource> mesh = renderer != nullptr ? renderer->mesh : nullptr;
		if (mesh == nullptr && renderer != nullptr && iScene.getEngineContext() != nullptr)
			mesh = iScene.getEngineContext()->getMeshCache().get(renderer->meshPath);
		if (mesh == nullptr || mesh->getGeometry().isEmpty()) {
			OWL_CORE_WARN("Physics: Entity '{}' has a mesh collider but no mesh to read, it gets a box.",
						  iEntity.getName())
			ioDescription.shape = scene::SceneBody::Shape::Box;
			return;
		}
		const auto& geometry = mesh->getGeometry();
		ioDescription.meshVertices.reserve(geometry.vertices.size());
		for (const auto& vertex: geometry.vertices)
			ioDescription.meshVertices.emplace_back(vertex.position.x() * iScale.x(), vertex.position.y() * iScale.y(),
													vertex.position.z() * iScale.z());
		ioDescription.meshIndices = geometry.indices;
	}

	// Created once both bodies exist; a joint whose connected entity has no body is dropped.
	void createPendingJoints(scene::Scene& ioScene) {
		if (pendingJoints.empty())
			return;
		if (regionId == 0 && !regions.empty())
			std::erase_if(pendingJoints, [this](const entt::entity iEntity) -> bool {
				const auto it = regionOf.find(iEntity);
				if (it == regionOf.end())
					return false;
				if (const auto region = regions.find(it->second); region != regions.end())
					region->second->pendingJoints.push_back(iEntity);
				return true;
			});
		if (pendingJoints.empty())
			return;
		std::vector<entt::entity> waiting;
		for (const auto entity: std::exchange(pendingJoints, {})) {
			auto* joint = scene::RegistryAccess::get(ioScene).try_get<scene::component::PhysicJoint>(entity);
			if (joint == nullptr || joint->joint.jointId != 0)
				continue;
			const auto owner = jointOwnerOf(ioScene, entity);
			if (!owner) {
				OWL_CORE_WARN("Physics: Joint on an entity without a PhysicBody nor an ancestor with one, not created.")
				continue;
			}
			const auto* body = scene::RegistryAccess::get(ioScene).try_get<scene::component::PhysicBody>(*owner);
			if (body->body.bodyId == 0 && std::ranges::contains(pendingBodies, *owner)) {
				waiting.push_back(entity);
				continue;
			}
			switch (buildJoint(ioScene, {entity, &ioScene}, *joint)) {
				case JointBuild::Built:
				case JointBuild::Failed:
					break;
				case JointBuild::Waiting:
					waiting.push_back(entity);
					break;
			}
		}
		pendingJoints = std::move(waiting);
	}

	// The entity whose body a joint moves: its own, or for a joint holder the nearest ancestor with a body.
	[[nodiscard]] static auto jointOwnerOf(const scene::Scene& iScene, const entt::entity iEntity)
			-> std::optional<entt::entity> {
		scene::Entity current{iEntity, const_cast<scene::Scene*>(&iScene)};
		while (current) {
			if (current.hasComponent<scene::component::PhysicBody>())
				return static_cast<entt::entity>(current);
			const auto parentId = current.getComponent<scene::component::Hierarchy>().parentId;
			if (parentId == core::UUID{0})
				return std::nullopt;
			current = iScene.findEntityByUUID(parentId);
		}
		return std::nullopt;
	}

	enum struct JointBuild : uint8_t { Built, Waiting, Failed };

	auto buildJoint(scene::Scene& ioScene, const scene::Entity& iEntity, scene::component::PhysicJoint& ioJoint)
			-> JointBuild {
		const auto& sjoint = ioJoint.joint;
		const auto owner = jointOwnerOf(ioScene, static_cast<entt::entity>(iEntity));
		const auto self = owner ? bodyOf(ioScene, *owner) : std::nullopt;
		if (!self)
			return JointBuild::Failed;
		const math::Transform selfWorld = regionTransform(ioScene, iEntity);
		const bool plane =
				scene::RegistryAccess::get(ioScene).get<scene::component::PhysicBody>(*owner).body.dimension ==
				scene::SceneBody::Dimension::Plane;
		JointDescription description{.type = sjoint.type,
									 .body = *self,
									 .other = std::nullopt,
									 .point = worldPoint(selfWorld, sjoint.anchor),
									 .otherPoint = sjoint.connectedAnchor,
									 .axis = worldAxis(selfWorld, sjoint.axis, plane, sjoint.type),
									 .limited = sjoint.limited,
									 .lower = sjoint.lowerLimit,
									 .upper = sjoint.upperLimit,
									 .motor = sjoint.motor,
									 .motorSpeed = sjoint.motorSpeed,
									 .motorForce = sjoint.motorForce,
									 .motorPosition = sjoint.motorMode == scene::SceneJoint::MotorMode::Position,
									 .motorTarget = sjoint.motorTarget,
									 .motorGain = sjoint.motorGain,
									 .springFrequency = sjoint.springFrequency,
									 .springDamping = sjoint.springDamping,
									 .frameX = worldAxis(selfWorld, {1.f, 0.f, 0.f}, false, sjoint.type),
									 .frameY = worldAxis(selfWorld, {0.f, 1.f, 0.f}, false, sjoint.type),
									 .linearMode = sjoint.linearMode,
									 .angularMode = sjoint.angularMode,
									 .linearLower = sjoint.linearLower,
									 .linearUpper = sjoint.linearUpper,
									 .angularLower = sjoint.angularLower,
									 .angularUpper = sjoint.angularUpper};
		if (sjoint.connected != core::UUID{0}) {
			const scene::Entity other = ioScene.findEntityByUUID(sjoint.connected);
			const auto* otherBody = other && other.hasComponent<scene::component::PhysicBody>()
											? &other.getComponent<scene::component::PhysicBody>()
											: nullptr;
			if (otherBody == nullptr) {
				OWL_CORE_WARN("Physics: Joint of '{}' connects an entity without a PhysicBody, not created.",
							  iEntity.getName())
				return JointBuild::Failed;
			}
			description.other = bodyOf(ioScene, static_cast<entt::entity>(other));
			if (!description.other)
				return std::ranges::contains(pendingBodies, static_cast<entt::entity>(other)) ? JointBuild::Waiting
																							  : JointBuild::Failed;
			description.otherPoint = worldPoint(regionTransform(ioScene, other), sjoint.connectedAnchor);
		}
		const auto id = jolt->createJoint(description);
		if (!id)
			return JointBuild::Failed;
		ioJoint.joint.jointId = *id;
		disturbJoint(*id);
		if (sjoint.breakForce > 0.f || sjoint.breakTorque > 0.f)
			breakableJoints[*id] = static_cast<entt::entity>(iEntity);
		return JointBuild::Built;
	}

	[[nodiscard]] static auto worldPoint(const math::Transform& iWorld, const math::vec3f& iLocal) -> math::vec3f {
		const math::vec4 point = iWorld() * math::vec4{iLocal.x(), iLocal.y(), iLocal.z(), 1.f};
		return {point.x(), point.y(), point.z()};
	}

	// A 2D hinge turns around Z and a 2D slider moves in the plane.
	[[nodiscard]] static auto worldAxis(const math::Transform& iWorld, const math::vec3f& iLocal, const bool iPlane,
										const scene::SceneJoint::Type iType) -> math::vec3f {
		if (iPlane && iType == scene::SceneJoint::Type::Hinge)
			return {0.f, 0.f, 1.f};
		const math::vec4 axis = iWorld() * math::vec4{iLocal.x(), iLocal.y(), iLocal.z(), 0.f};
		return {axis.x(), axis.y(), iPlane ? 0.f : axis.z()};
	}

	void onPhysicJointAdded(entt::registry& ioRegistry, const entt::entity iEntity) {
		ioRegistry.get<scene::component::PhysicJoint>(iEntity).joint.jointId = 0;
		pendingJoints.push_back(iEntity);
	}

	void onPhysicJointRemoved(entt::registry& ioRegistry, const entt::entity iEntity) {
		if (regionId == 0)
			if (const auto it = regionOf.find(iEntity); it != regionOf.end()) {
				std::erase(pendingJoints, iEntity);
				if (const auto region = regions.find(it->second); region != regions.end())
					region->second->removeJoint(ioRegistry, iEntity);
				return;
			}
		removeJoint(ioRegistry, iEntity);
	}

	// Removes the joint of an entity from this world, the main one or a region.
	void removeJoint(entt::registry& ioRegistry, const entt::entity iEntity) {
		std::erase(pendingJoints, iEntity);
		auto& jointId = ioRegistry.get<scene::component::PhysicJoint>(iEntity).joint.jointId;
		if (jointId != 0) {
			breakableJoints.erase(static_cast<uint32_t>(jointId));
			disturbJoint(static_cast<uint32_t>(jointId));
			jolt->destroyJoint(static_cast<uint32_t>(std::exchange(jointId, 0)));
		}
	}

	// Built once the body exists; a vehicle needs a dynamic 3D body.
	void createPendingVehicles(scene::Scene& ioScene) {
		if (pendingVehicles.empty())
			return;
		std::vector<entt::entity> waiting;
		for (const auto entity: std::exchange(pendingVehicles, {})) {
			auto* vehicle = scene::RegistryAccess::get(ioScene).try_get<scene::component::WheeledVehicle>(entity);
			const auto* body = scene::RegistryAccess::get(ioScene).try_get<scene::component::PhysicBody>(entity);
			if (vehicle == nullptr || vehicle->vehicleId != 0)
				continue;
			if (body == nullptr || body->body.type != scene::SceneBody::BodyType::Dynamic ||
				body->body.dimension != scene::SceneBody::Dimension::Space) {
				OWL_CORE_WARN("Physics: A Wheeled Vehicle needs a dynamic 3D Physical body, not created.")
				continue;
			}
			if (body->body.bodyId == 0 && std::ranges::contains(pendingBodies, entity)) {
				waiting.push_back(entity);
				continue;
			}
			regionWorldOf(entity)->buildVehicle(ioScene, entity, *vehicle);
		}
		pendingVehicles = std::move(waiting);
	}

	void buildVehicle(scene::Scene& ioScene, const entt::entity iEntity, scene::component::WheeledVehicle& ioVehicle) {
		const auto self = bodyOf(ioScene, iEntity);
		if (!self) {
			OWL_CORE_WARN("Physics: A Wheeled Vehicle has no body to roll on, not created.")
			return;
		}
		VehicleDescription description{.body = *self,
									   .up = ioVehicle.up,
									   .forward = ioVehicle.forward,
									   .wheels = {},
									   .engineTorque = ioVehicle.engineTorque};
		constexpr float degreesToRadians = 0.017453292519943295f;
		ioVehicle.m_built.clear();
		for (uint32_t index = 0; index < ioVehicle.wheels.size(); ++index) {
			const auto& wheel = ioVehicle.wheels[index];
			if (!wheel.enabled)
				continue;
			ioVehicle.m_built.push_back(index);
			description.wheels.push_back(
					{.attachment = wheel.attachment,
					 .radius = wheel.radius,
					 .width = wheel.width,
					 .suspensionMin = std::max(wheel.suspensionLength - wheel.suspensionTravel, 0.f),
					 .suspensionMax = wheel.suspensionLength,
					 .suspensionFrequency = wheel.suspensionFrequency,
					 .suspensionDamping = wheel.suspensionDamping,
					 .maxSteerAngle = wheel.steerable ? ioVehicle.maxSteerAngle * degreesToRadians : 0.f,
					 .driven = wheel.driven,
					 .maxBrakeTorque = wheel.braked ? ioVehicle.brakeTorque : 0.f,
					 .friction = wheel.friction});
		}
		const auto id = jolt->createVehicle(description);
		if (!id)
			return;
		ioVehicle.vehicleId = *id;
		vehicles[*id] = iEntity;
	}

	// The gravity of a vehicle is the world one plus the fields at its position: its world up follows it on a planet.
	void driveVehicles(const scene::Scene& iScene) {
		for (const auto& [id, entity]: vehicles) {
			const auto& vehicle = scene::RegistryAccess::get(iScene).get<scene::component::WheeledVehicle>(entity);
			const auto& sbody = scene::RegistryAccess::get(iScene).get<scene::component::PhysicBody>(entity).body;
			const auto body = bodyOf(iScene, entity);
			if (!body || heldBodies.contains(*body))
				continue;
			math::vec3f gravity = settings.gravity;
			if (sbody.gravityFields && !fieldSources.empty())
				gravity = gravity +
						  fieldAcceleration(fieldSources, toWorld(iScene, jolt->getSpacePose(*body).position),
											ownerOf(*body).value_or(core::UUID{0}),
											settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched);
			constexpr float degreesToRadians = 0.017453292519943295f;
			for (uint32_t built = 0; built < vehicle.m_built.size(); ++built) {
				const auto& wheel = vehicle.wheels[vehicle.m_built[built]];
				jolt->setWheelLimits(
						id, built, wheel.steerable ? vehicle.maxSteerAngle * degreesToRadians * wheel.steerShare : 0.f,
						wheel.braked ? vehicle.brakeTorque * wheel.brakeShare : 0.f);
			}
			jolt->driveVehicle(id, vehicle.throttle, vehicle.steering, vehicle.brake, gravity * sbody.gravityScale);
			if (const auto watch = loadWatches.find(entity); watch != loadWatches.end())
				watch->second.drivenGravity = gravity * sbody.gravityScale;
		}
	}

	void readVehicles(scene::Scene& ioScene) {
		for (const auto& [id, entity]: vehicles) {
			auto& vehicle = scene::RegistryAccess::get(ioScene).get<scene::component::WheeledVehicle>(entity);
			const auto state = jolt->getVehicleState(id);
			vehicle.m_speed = state.forwardSpeed;
			for (auto& wheel: vehicle.wheels) wheel.m_contact = false;
			for (std::size_t i = 0; i < std::min(state.wheels.size(), vehicle.m_built.size()); ++i) {
				if (vehicle.m_built[i] >= vehicle.wheels.size())
					continue;
				auto& wheel = vehicle.wheels[vehicle.m_built[i]];
				wheel.m_contact = state.wheels[i].contact;
				wheel.m_suspensionLength = state.wheels[i].suspensionLength;
				wheel.m_steerAngle = state.wheels[i].steerAngle;
				wheel.m_spinAngle = state.wheels[i].spinAngle;
				wheel.m_spinSpeed = state.wheels[i].spinSpeed;
				wheel.m_contactPoint = state.wheels[i].contactPoint;
			}
		}
	}

	// The character of an entity is built at its position, the first step it has none.
	void createPendingCharacters(scene::Scene& ioScene) {
		for (const auto entity: std::exchange(pendingCharacters, {})) {
			auto* character =
					scene::RegistryAccess::get(ioScene).try_get<scene::component::CharacterController>(entity);
			if (character == nullptr || character->m_characterId != 0)
				continue;
			auto& holder = characterWorld(ioScene, entity);
			const math::vec3f position = holder.regionTransform(ioScene, scene::Entity{entity, &ioScene}).translation();
			const auto id = holder.jolt->createCharacter({.position = position,
														  .up = character->m_up,
														  .radius = character->radius,
														  .height = character->height,
														  .maxSlope = math::radians(character->maxSlope),
														  .mass = character->mass});
			character->m_characterId = id;
			holder.characters[id] = entity;
		}
	}

	// The world a new character walks in: the region of its place when the scene has regions, this one otherwise.
	auto characterWorld(scene::Scene& ioScene, const entt::entity iEntity) -> PhysicsWorld& {
		const auto& registry = scene::RegistryAccess::get(ioScene);
		if (settings.regionRadius <= 0.0 && !registry.any_of<scene::component::PhysicsRegion>(iEntity) &&
			ioScene.getSubspaceOf(scene::Entity{iEntity, &ioScene}) == 0)
			return *this;
		auto& target = chooseRegion(ioScene, iEntity, std::nullopt);
		if (&target != this)
			regionOf[iEntity] = target.regionId;
		return target;
	}

	// Gravity felt at a point: the world one plus the fields.
	[[nodiscard]] auto gravityAt(const scene::Scene& iScene, const math::vec3f& iPosition, const bool iFields) const
			-> math::vec3f {
		math::vec3f gravity = settings.gravity;
		if (iFields && !fieldSources.empty())
			gravity =
					gravity + fieldAcceleration(fieldSources, toWorld(iScene, iPosition), core::UUID{0},
												settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched);
		return gravity;
	}

	// The walk command in world space: right and forward of the entity, flattened against the up.
	[[nodiscard]] static auto walkVelocity(const scene::Scene& iScene, const scene::Entity& iEntity,
										   const math::vec2f& iInput, const math::vec3f& iUp, const float iSpeed)
			-> math::vec3f {
		const math::vec4 axis = iScene.getWorldTransform(iEntity)() * math::vec4{1.f, 0.f, 0.f, 0.f};
		math::vec3f right{axis.x(), axis.y(), axis.z()};
		right = right - iUp * (right * iUp);
		if (right.norm() < 1e-4f)
			right = math::vec3f{0.f, 0.f, 1.f} - iUp * iUp.z();
		if (right.norm() < 1e-4f)
			return {0.f, 0.f, 0.f};
		right = right / right.norm();
		const math::vec3f forward{iUp.y() * right.z() - iUp.z() * right.y(), iUp.z() * right.x() - iUp.x() * right.z(),
								  iUp.x() * right.y() - iUp.y() * right.x()};
		math::vec3f walk = right * iInput.x() + forward * iInput.y();
		if (const float length = walk.norm(); length > 1.f)
			walk = walk / length;
		return walk * iSpeed;
	}

	// Walks every character for the step, then puts its entity where the character stands.
	void stepCharacters(scene::Scene& ioScene, const float iSeconds) {
		for (const auto& [id, entity]: characters) {
			auto& character = scene::RegistryAccess::get(ioScene).get<scene::component::CharacterController>(entity);
			if (!character.enabled)
				continue;
			const scene::Entity owner{entity, &ioScene};
			if (character.m_grab != core::UUID{0}) {
				if (const scene::Entity held = ioScene.findEntityByUUID(character.m_grab); held) {
					holdCharacter(ioScene, id, owner, character, held);
					continue;
				}
				character.m_grab = core::UUID{0};
			}
			const math::vec3f position = regionTransform(ioScene, owner).translation();
			CharacterInput input{
					.walk = walkVelocity(ioScene, owner, character.m_moveInput, character.m_up, character.walkSpeed),
					.jumpSpeed = character.m_jump ? character.jumpSpeed : 0.f,
					.gravity = gravityAt(ioScene, position, true) * character.gravityScale,
					.stepHeight = character.stepHeight,
					.freeFloat = character.freeFloat,
					.thrust = character.m_thrust,
					.impulse = std::exchange(character.m_impulse, {0.f, 0.f, 0.f}),
					.velocity = character.m_setVelocity ? std::optional{character.m_newVelocity} : std::nullopt};
			character.m_setVelocity = false;
			if (input.gravity.norm() < 1e-6f)
				input.gravity = {0.f, 0.f, 0.f};
			const auto state = jolt->updateCharacter(id, iSeconds, input);
			character.m_jump = false;
			character.m_velocity = state.velocity;
			character.m_up = state.up;
			character.m_grounded = state.grounded;
			placeCharacter(ioScene, owner, state.position);
		}
	}

	// A character holding on to an entity stays at the held point and moves at its velocity, kept when it lets go.
	void holdCharacter(scene::Scene& ioScene, const uint32_t iId, const scene::Entity& iOwner,
					   scene::component::CharacterController& ioCharacter, const scene::Entity& iHeld) const {
		const math::Transform frame = ioScene.getWorldTransform(iHeld);
		const math::vec4 point = frame() * math::vec4{ioCharacter.m_grabPoint.x(), ioCharacter.m_grabPoint.y(),
													  ioCharacter.m_grabPoint.z(), 1.f};
		const math::vec3f world = math::vec3f{point.x(), point.y(), point.z()} + sceneOffset(ioScene);
		math::vec3f velocity = toFloat(scene::component::getCarriedVelocity(ioScene, iHeld, toWorld(ioScene, world)));
		if (const auto body = bodyOf(ioScene, static_cast<entt::entity>(iHeld)); body) {
			const auto centre = jolt->getSpacePose(*body).position;
			velocity = jolt->getSpaceVelocity(*body) + (jolt->getSpaceAngularVelocity(*body) ^ (world - centre));
		}
		jolt->setCharacterPosition(iId, world);
		jolt->setCharacterVelocity(iId, velocity);
		ioCharacter.m_velocity = velocity;
		ioCharacter.m_grounded = false;
		ioCharacter.m_impulse = {0.f, 0.f, 0.f};
		ioCharacter.m_setVelocity = false;
		placeCharacter(ioScene, iOwner, world);
	}

	// Puts the entity of a character where it stands in this world: a root of a region gets its exact world position.
	void placeCharacter(scene::Scene& ioScene, const scene::Entity& iEntity, const math::vec3f& iLocal) const {
		if (regionId == 0) {
			placeEntity(ioScene, iEntity, iLocal);
			return;
		}
		if (iEntity.getComponent<scene::component::Hierarchy>().parentId != core::UUID{0}) {
			placeEntity(ioScene, iEntity, iLocal - sceneOffset(ioScene));
			return;
		}
		auto& registry = scene::RegistryAccess::get(ioScene);
		const auto handle = static_cast<entt::entity>(iEntity);
		if (!registry.all_of<scene::component::WorldPosition>(handle))
			registry.emplace<scene::component::WorldPosition>(handle);
		registry.get<scene::component::WorldPosition>(handle).position = regionOrigin + toDouble(iLocal);
		ioScene.syncWorldPositions();
	}

	// Sets the local translation of an entity so that its world position is the given one.
	static void placeEntity(scene::Scene& ioScene, const scene::Entity& iEntity, const math::vec3f& iPosition) {
		auto& transform = iEntity.getComponent<scene::component::Transform>().transform;
		if (const auto parentId = iEntity.getComponent<scene::component::Hierarchy>().parentId;
			parentId != core::UUID{0}) {
			if (const scene::Entity parent = ioScene.findEntityByUUID(parentId); parent) {
				const math::vec4 local = math::inverse(ioScene.getWorldTransform(parent)()) *
										 math::vec4{iPosition.x(), iPosition.y(), iPosition.z(), 1.f};
				transform.translation() = {local.x(), local.y(), local.z()};
				return;
			}
		}
		transform.translation() = iPosition;
	}

	void onCharacterAdded(entt::registry& ioRegistry, const entt::entity iEntity) {
		ioRegistry.get<scene::component::CharacterController>(iEntity).m_characterId = 0;
		pendingCharacters.push_back(iEntity);
	}

	void onCharacterRemoved(entt::registry& ioRegistry, const entt::entity iEntity) {
		std::erase(pendingCharacters, iEntity);
		const auto id = static_cast<uint32_t>(std::exchange(
				ioRegistry.get<scene::component::CharacterController>(iEntity).m_characterId, uint64_t{0}));
		if (id == 0)
			return;
		auto& holder = *regionWorldOf(iEntity);
		holder.characters.erase(id);
		holder.jolt->destroyCharacter(id);
		if (&holder != this)
			regionOf.erase(iEntity);
	}

	void onWheeledVehicleAdded(entt::registry& ioRegistry, const entt::entity iEntity) {
		ioRegistry.get<scene::component::WheeledVehicle>(iEntity).vehicleId = 0;
		pendingVehicles.push_back(iEntity);
	}

	void onWheeledVehicleRemoved(entt::registry& ioRegistry, const entt::entity iEntity) {
		std::erase(pendingVehicles, iEntity);
		const auto id = static_cast<uint32_t>(
				std::exchange(ioRegistry.get<scene::component::WheeledVehicle>(iEntity).vehicleId, uint64_t{0}));
		if (id == 0)
			return;
		auto& holder = *regionWorldOf(iEntity);
		holder.vehicles.erase(id);
		holder.jolt->destroyVehicle(id);
		const auto* body = ioRegistry.try_get<scene::component::PhysicBody>(iEntity);
		if (const auto bodyId = body != nullptr ? holder.find(body->body.bodyId) : std::nullopt; bodyId)
			holder.jolt->setGravityFactor(*bodyId, body->body.gravityScale);
	}

	void createTilemapBody(scene::Scene& ioScene, const entt::entity iEntity) {
		const scene::Entity entity{iEntity, &ioScene};
		const auto& tilemap = entity.getComponent<scene::component::Tilemap>();
		if (!tilemap.asset || !tilemap.asset->tileset || tilemap.asset->layers.empty())
			return;
		const auto& assetData = *tilemap.asset;
		const auto& tileset = *assetData.tileset;
		const math::Transform worldTransform = ioScene.getWorldTransform(entity);
		const float cellSize = assetData.cellSize;
		const float originX = -static_cast<float>(assetData.width - 1) * 0.5f * cellSize;
		const float originY = static_cast<float>(assetData.height - 1) * 0.5f * cellSize;
		const math::vec2f half{cellSize * worldTransform.scale().x() * 0.5f,
							   cellSize * worldTransform.scale().y() * 0.5f};
		BodyDescription description{.type = scene::SceneBody::BodyType::Static,
									.pose = poseOf(worldTransform),
									.spacePose = {},
									.boxes = {},
									.meshVertices = {},
									.meshIndices = {},
									.parts = {},
									.mass = std::nullopt};
		const uint32_t width = assetData.width;
		std::vector<uint8_t> solid(static_cast<size_t>(width) * assetData.height, 0);
		for (const auto& layer: assetData.layers)
			for (uint32_t y = 0; y < assetData.height; ++y)
				for (uint32_t x = 0; x < width; ++x)
					if (const int32_t tileIdx = layer.getTile(x, y);
						tileIdx >= 0 && tileset.isCollidable(static_cast<uint32_t>(tileIdx)))
						solid[(static_cast<size_t>(y) * width) + x] = 1;
		// The solid cells as rectangles, each grown along its row then down: fewer boxes, no edge between two cells.
		for (const auto& [x, y, columns, rows]: mergeCells(solid, width, assetData.height)) {
			const float centreX = static_cast<float>(x) + (static_cast<float>(columns) - 1.f) * 0.5f;
			const float centreY = static_cast<float>(y) + (static_cast<float>(rows) - 1.f) * 0.5f;
			description.boxes.push_back(
					{.halfExtents = {half.x() * static_cast<float>(columns), half.y() * static_cast<float>(rows)},
					 .offset = {(originX + centreX * cellSize) * worldTransform.scale().x(),
								(originY - centreY * cellSize) * worldTransform.scale().y()}});
		}
		if (description.boxes.empty())
			return;
		if (const uint64_t bodyId = create(description, entity); bodyId != 0)
			tilemapBodies[iEntity] = bodyId;
	}

	// A kinematic sensor per `Trigger` without a body, in the dimension of the player's body; none without one.
	void createTriggerSensors(scene::Scene& ioScene) {
		const scene::Entity player = ioScene.getPrimaryPlayer();
		if (!player || !player.hasComponent<scene::component::PhysicBody>())
			return;
		scene::SceneBody sensor;
		sensor.type = scene::SceneBody::BodyType::Kinematic;
		sensor.sensor = true;
		sensor.dimension = player.getComponent<scene::component::PhysicBody>().body.dimension;
		for (const auto handle: ioScene.view<scene::component::Trigger, scene::component::Transform>()) {
			const scene::Entity entity{handle, &ioScene};
			if (entity.hasComponent<scene::component::PhysicBody>() ||
				entity.getComponent<scene::component::Trigger>().trigger.type ==
						scene::SceneTrigger::TriggerType::Timer)
				continue;
			auto description = describe(ioScene, entity, sensor);
			description.detectsAll = true;
			// Owned before the body exists: its first contacts are silent too.
			triggerOwners.insert(static_cast<uint64_t>(entity.getUUID()));
			if (const uint64_t bodyId = create(description, entity); bodyId != 0)
				triggerSensors[handle] = {bodyId, ioScene.getWorldTransform(entity)};
			else
				triggerOwners.erase(static_cast<uint64_t>(entity.getUUID()));
		}
	}

	// The sensors follow their trigger, moved by a script or a parent; the one of a destroyed trigger goes.
	void placeTriggerSensors(scene::Scene& ioScene) {
		std::erase_if(triggerSensors, [this, &ioScene](auto& ioEntry) -> bool {
			auto& [bodyId, placed] = ioEntry.second;
			if (!ioScene.isValid(ioEntry.first) ||
				!scene::RegistryAccess::get(ioScene).all_of<scene::component::Trigger>(ioEntry.first)) {
				if (const auto owner = bodyOwners.find(bodies[bodyId]); owner != bodyOwners.end())
					triggerOwners.erase(static_cast<uint64_t>(owner->second));
				release(bodyId);
				return true;
			}
			const math::Transform world = ioScene.getWorldTransform(scene::Entity{ioEntry.first, &ioScene});
			if (world.translation() == placed.translation() && world.rotation() == placed.rotation())
				return false;
			placed = world;
			if (const auto body = find(bodyId); body) {
				if (spaceBodies.contains(*body))
					jolt->setSpacePose(*body, {.position = world.translation(),
											   .rotation = JoltWorld::toRotation(world.rotation())});
				else
					jolt->setPose(*body, poseOf(world));
			}
			return false;
		});
	}

	// Created a frame late, once the entity is set up; the main world routes its bodies to the regions first.
	void createPendingBodies(scene::Scene& ioScene) {
		createOwnPendingBodies(ioScene);
		if (regionId == 0)
			for (const auto& region: regions | std::views::values) region->createOwnPendingBodies(ioScene);
	}

	// Creates the pending bodies of this world, the bodies before the parts that merge into them.
	void createOwnPendingBodies(scene::Scene& ioScene) {
		for (const auto root: std::exchange(reshapedRoots, {}))
			if (ioScene.isValid(root) && scene::RegistryAccess::get(ioScene).all_of<scene::component::PhysicBody>(root))
				rebuildAssembly(ioScene, root);
		std::erase_if(partsOf, [](const auto& iEntry) -> bool { return iEntry.second.empty(); });
		const auto pending = std::exchange(pendingBodies, {});
		for (const bool parts: {false, true})
			for (const auto entity: pending) {
				const auto* physicBody =
						scene::RegistryAccess::get(ioScene).try_get<scene::component::PhysicBody>(entity);
				if (physicBody != nullptr && physicBody->body.part == parts && physicBody->body.bodyId == 0 &&
					!partRoot.contains(entity) &&
					scene::RegistryAccess::get(ioScene)
							.all_of<scene::component::Transform, scene::component::Hierarchy>(entity)) {
					if (auto& target = regionId == 0 ? routeFor(ioScene, entity) : *this; &target != this) {
						target.pendingBodies.push_back(entity);
						continue;
					}
					createPhysicBody(ioScene, entity);
				}
			}
		createPendingJoints(ioScene);
		createPendingVehicles(ioScene);
		createPendingCharacters(ioScene);
	}

	void onPhysicBodyAdded(entt::registry& ioRegistry, const entt::entity iEntity) {
		// A copied component (duplication) carries the source's id: the copy must own a body of its own.
		ioRegistry.get<scene::component::PhysicBody>(iEntity).body.bodyId = 0;
		pendingBodies.push_back(iEntity);
	}

	static void onDoorAdded(entt::registry& ioRegistry, const entt::entity iEntity) {
		ioRegistry.get<scene::component::RaycastDoor>(iEntity).bodyId = 0;
	}

	static void onPushWallAdded(entt::registry& ioRegistry, const entt::entity iEntity) {
		ioRegistry.get<scene::component::RaycastPushWall>(iEntity).bodyId = 0;
	}

	void onPhysicBodyRemoved(entt::registry& ioRegistry, const entt::entity iEntity) {
		if (regionId == 0)
			if (const auto it = regionOf.find(iEntity); it != regionOf.end()) {
				std::erase(pendingBodies, iEntity);
				if (const auto region = regions.find(it->second); region != regions.end())
					region->second->removeBody(ioRegistry, iEntity);
				return;
			}
		removeBody(ioRegistry, iEntity);
	}

	// Removes the body of an entity from this world, the main one or a region.
	void removeBody(entt::registry& ioRegistry, const entt::entity iEntity) {
		std::erase(pendingBodies, iEntity);
		partMass.erase(iEntity);
		forgetAssembly(iEntity);
		if (const auto it = partRoot.find(iEntity); it != partRoot.end()) {
			// A part leaving: its root's collider is rebuilt on the next step.
			auto& parts = partsOf[it->second];
			std::erase(parts, iEntity);
			reshapedRoots.push_back(it->second);
			partRoot.erase(it);
		}
		// The parts of a root going away wait for an ancestor body again, or get bodies of their own.
		if (const auto it = partsOf.find(iEntity); it != partsOf.end()) {
			for (const auto part: it->second) {
				partRoot.erase(part);
				pendingBodies.push_back(part);
			}
			partsOf.erase(it);
		}
		release(ioRegistry.get<scene::component::PhysicBody>(iEntity).body.bodyId);
	}

	void onTilemapRemoved(entt::registry& /*ioRegistry*/, const entt::entity iEntity) {
		if (const auto it = tilemapBodies.find(iEntity); it != tilemapBodies.end()) {
			release(it->second);
			tilemapBodies.erase(it);
		}
	}

	void onDoorRemoved(entt::registry& ioRegistry, const entt::entity iEntity) {
		release(ioRegistry.get<scene::component::RaycastDoor>(iEntity).bodyId);
	}

	void onPushWallRemoved(entt::registry& ioRegistry, const entt::entity iEntity) {
		release(ioRegistry.get<scene::component::RaycastPushWall>(iEntity).bodyId);
	}

	void connect(entt::registry& ioRegistry) {
		ioRegistry.on_construct<scene::component::PhysicBody>().connect<&PhysicsWorld::onPhysicBodyAdded>(*this);
		ioRegistry.on_destroy<scene::component::PhysicBody>().connect<&PhysicsWorld::onPhysicBodyRemoved>(*this);
		ioRegistry.on_destroy<scene::component::Tilemap>().connect<&PhysicsWorld::onTilemapRemoved>(*this);
		ioRegistry.on_construct<scene::component::PhysicJoint>().connect<&PhysicsWorld::onPhysicJointAdded>(*this);
		ioRegistry.on_destroy<scene::component::PhysicJoint>().connect<&PhysicsWorld::onPhysicJointRemoved>(*this);
		ioRegistry.on_construct<scene::component::WheeledVehicle>().connect<&PhysicsWorld::onWheeledVehicleAdded>(
				*this);
		ioRegistry.on_destroy<scene::component::WheeledVehicle>().connect<&PhysicsWorld::onWheeledVehicleRemoved>(
				*this);
		ioRegistry.on_construct<scene::component::CharacterController>().connect<&PhysicsWorld::onCharacterAdded>(
				*this);
		ioRegistry.on_destroy<scene::component::CharacterController>().connect<&PhysicsWorld::onCharacterRemoved>(
				*this);
		ioRegistry.on_construct<scene::component::RaycastDoor>().connect<&PhysicsWorld::onDoorAdded>();
		ioRegistry.on_construct<scene::component::RaycastPushWall>().connect<&PhysicsWorld::onPushWallAdded>();
		ioRegistry.on_destroy<scene::component::RaycastDoor>().connect<&PhysicsWorld::onDoorRemoved>(*this);
		ioRegistry.on_destroy<scene::component::RaycastPushWall>().connect<&PhysicsWorld::onPushWallRemoved>(*this);
	}

	void disconnect(entt::registry& ioRegistry) {
		ioRegistry.on_construct<scene::component::PhysicBody>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_destroy<scene::component::PhysicBody>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_destroy<scene::component::Tilemap>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_construct<scene::component::PhysicJoint>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_destroy<scene::component::PhysicJoint>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_construct<scene::component::WheeledVehicle>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_destroy<scene::component::WheeledVehicle>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_construct<scene::component::CharacterController>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_destroy<scene::component::CharacterController>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_construct<scene::component::RaycastDoor>().disconnect<&PhysicsWorld::onDoorAdded>();
		ioRegistry.on_construct<scene::component::RaycastPushWall>().disconnect<&PhysicsWorld::onPushWallAdded>();
		ioRegistry.on_destroy<scene::component::RaycastDoor>().disconnect(static_cast<const void*>(this));
		ioRegistry.on_destroy<scene::component::RaycastPushWall>().disconnect(static_cast<const void*>(this));
	}

	[[nodiscard]] static auto ordered(const std::pair<core::UUID, core::UUID>& iPair) -> std::pair<uint64_t, uint64_t> {
		const auto first = static_cast<uint64_t>(iPair.first);
		const auto second = static_cast<uint64_t>(iPair.second);
		return first < second ? std::pair{first, second} : std::pair{second, first};
	}

	// Velocity of the body of an entity, for a gravity source that moves.
	[[nodiscard]] auto velocityOf(const scene::Scene& iScene, const core::UUID iEntity) const -> math::vec3f {
		const scene::Entity entity = iScene.findEntityByUUID(iEntity);
		if (!entity || !entity.hasComponent<scene::component::PhysicBody>())
			return {0.f, 0.f, 0.f};
		const auto body = find(entity.getComponent<scene::component::PhysicBody>().body.bodyId);
		return body ? jolt->getSpaceVelocity(*body) : math::vec3f{0.f, 0.f, 0.f};
	}

	void gatherSources(const scene::Scene& iScene) {
		gatherFieldSources(
				iScene,
				[this, &iScene](const core::UUID iEntity) -> math::vec3f { return velocityOf(iScene, iEntity); },
				fieldSources);
	}

	// A dynamic body Owl simulates: awake, not frozen on its ground nor held by the simulation level of detail.
	[[nodiscard]] auto isFree(const scene::Scene& iScene, const SyncedBody& iTracked) const -> const scene::SceneBody* {
		const auto& sbody = scene::RegistryAccess::get(iScene).get<scene::component::PhysicBody>(iTracked.entity).body;
		if (sbody.type != scene::SceneBody::BodyType::Dynamic || heldBodies.contains(iTracked.body) ||
			isFrozen(iTracked.body) || !jolt->isAwake(iTracked.body))
			return nullptr;
		return &sbody;
	}

	// The fields act as the world gravity does: a force over the next step, scaled by the gravity factor.
	void applyGravityFields(const scene::Scene& iScene) {
		gatherSources(iScene);
		if (fieldSources.empty())
			return;
		for (const auto& tracked: synced) {
			const auto* sbody = isFree(iScene, tracked);
			if (sbody == nullptr || !sbody->gravityFields)
				continue;
			const auto owner = ownerOf(tracked.body).value_or(core::UUID{0});
			const math::vec3f pull =
					fieldAcceleration(fieldSources, toWorld(iScene, jolt->getSpacePose(tracked.body).position), owner,
									  settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched) *
					jolt->getGravityFactor(tracked.body);
			if (pull.normSq() > 0.f)
				jolt->accelerate(tracked.body, pull);
		}
	}

	// A `Fluid` of the scene, where its entity stands.
	struct FluidSource {
		core::UUID owner;
		scene::component::Fluid fluid;
		// World position of the entity and its radius for a sphere.
		math::vec3d centre{0.0, 0.0, 0.0};
		double radius = 0.0;
		// Box: world to local, relative to the scene origin, and the scale of the entity.
		math::mat4 toLocal;
		math::vec3f scale{1.f, 1.f, 1.f};
		// Box: world Y of the centre of the top face.
		double surface = 0.0;
	};

	static void gatherFluids(const scene::Scene& iScene, std::vector<FluidSource>& oFluids) {
		oFluids.clear();
		auto& scene = const_cast<scene::Scene&>(iScene);
		for (const auto [handle, fluid, id]: scene.view<scene::component::Fluid, scene::component::ID>().each()) {
			if (!fluid.enabled)
				continue;
			const scene::Entity entity{handle, &scene};
			FluidSource source{.owner = id.id,
							   .fluid = fluid,
							   .centre = scene.getEntityWorldPosition(entity),
							   .toLocal = {}};
			if (fluid.shape == scene::component::Fluid::Shape::Sphere) {
				source.radius = static_cast<double>(fluid.radius);
				if (source.radius <= 0.0 && entity.hasComponent<scene::component::GravitySource>())
					source.radius = static_cast<double>(entity.getComponent<scene::component::GravitySource>().radius);
				// The sea of a planet: the density of its liquid, its sea surface without a radius.
				if (entity.hasComponent<scene::component::Planet>()) {
					const auto& settings = entity.getComponent<scene::component::Planet>().settings;
					source.fluid.density = settings.getSeaLiquid().density;
					if (source.radius <= 0.0)
						source.radius = settings.radius;
				}
			} else {
				const math::Transform world = scene.getWorldTransform(entity);
				source.toLocal = math::inverse(world());
				source.scale = world.scale();
				const math::vec4 top = world() * math::vec4{0.f, fluid.size.y() * 0.5f, 0.f, 1.f};
				source.surface = scene.getWorldOrigin().y() + static_cast<double>(top.y());
			}
			oFluids.push_back(source);
		}
		std::ranges::sort(oFluids, {},
						  [](const FluidSource& iFluid) -> uint64_t { return static_cast<uint64_t>(iFluid.owner); });
	}

	// The first fluid holding a point, in UUID order: its index, the depth under its surface and the height of it.
	[[nodiscard]] static auto fluidAt(const std::span<const FluidSource> iFluids, const scene::Scene& iScene,
									  const math::vec3d& iPoint) -> std::optional<std::tuple<size_t, double, double>> {
		for (size_t index = 0; index < iFluids.size(); ++index) {
			const auto& source = iFluids[index];
			if (source.fluid.shape == scene::component::Fluid::Shape::Sphere) {
				const double distance = (iPoint - source.centre).norm();
				if (source.radius > 0.0 && distance <= source.radius)
					return std::tuple{index, source.radius - distance, source.radius};
				continue;
			}
			const math::vec3d relative = iPoint - iScene.getWorldOrigin();
			const math::vec4 local =
					source.toLocal * math::vec4{static_cast<float>(relative.x()), static_cast<float>(relative.y()),
												static_cast<float>(relative.z()), 1.f};
			const math::vec3f half = source.fluid.size * 0.5f;
			if (std::abs(local.x()) <= half.x() && std::abs(local.z()) <= half.z() && std::abs(local.y()) <= half.y())
				return std::tuple{index, static_cast<double>((half.y() - local.y()) * source.scale.y()),
								  source.surface};
		}
		return std::nullopt;
	}

	// Buoyancy and drag of the fluids on the free bodies that ask for them.
	void applyFluids(const scene::Scene& iScene, const double iStepSeconds) {
		gatherFluids(iScene, fluidSources);
		if (fluidSources.empty())
			return;
		for (const auto& tracked: synced) {
			const auto* sbody = isFree(iScene, tracked);
			if (sbody == nullptr || (sbody->buoyancy <= 0.f && sbody->dragArea <= 0.f))
				continue;
			const math::vec3f position = jolt->getSpacePose(tracked.body).position;
			const auto found = fluidAt(fluidSources, iScene, toWorld(iScene, position));
			if (!found)
				continue;
			const auto& [index, depth, surface] = *found;
			const auto density = static_cast<double>(fluidSources[index].fluid.density);
			const auto mass = static_cast<double>(jolt->getMass(tracked.body));
			if (sbody->buoyancy > 0.f && sbody->density > 0.f && density > 0.0) {
				const math::vec3f gravity = gravityAt(iScene, position, sbody->gravityFields) * sbody->gravityScale;
				const auto pull = static_cast<double>(gravity.norm());
				const double reach =
						0.5 * static_cast<double>(std::max(
									  {sbody->colliderSize.x(), sbody->colliderSize.y(), sbody->colliderSize.z()}));
				if (pull > 1e-9 && reach > 0.0) {
					const double submerged = std::clamp(0.5 + depth / (2.0 * reach), 0.0, 1.0);
					const double volume = mass / static_cast<double>(sbody->density);
					const double push = density * pull * volume * submerged * static_cast<double>(sbody->buoyancy);
					jolt->addForce(tracked.body, gravity * static_cast<float>(-push / pull), std::nullopt);
				}
			}
			if (sbody->dragArea > 0.f) {
				const math::vec3d velocity = toDouble(jolt->getSpaceVelocity(tracked.body));
				const double speed = velocity.norm();
				if (speed > 0.0 && density > 0.0) {
					const double drag = std::min(0.5 * density * speed * speed * static_cast<double>(sbody->dragArea),
												 mass * speed / iStepSeconds);
					jolt->addForce(tracked.body, toFloat(velocity * (-drag / speed)), std::nullopt);
				}
			}
			std::ignore = surface;
		}
	}

	// The air slows the bodies with a drag area: a force over the next step, never more than stops them in it.
	void applyDrag(const scene::Scene& iScene, const double iStepSeconds) {
		gatherAirSources(iScene, airSources);
		if (airSources.empty())
			return;
		for (const auto& tracked: synced) {
			const auto* sbody = isFree(iScene, tracked);
			if (sbody == nullptr || sbody->dragArea <= 0.f)
				continue;
			const math::vec3d point = toWorld(iScene, jolt->getSpacePose(tracked.body).position);
			const auto air = airAt(airSources, point);
			if (!air)
				continue;
			const auto& source = airSources[air->first];
			const double density = source.air.getDensity(air->second);
			const math::vec3d relative = toDouble(jolt->getSpaceVelocity(tracked.body)) - source.windAt(point);
			const double speed = relative.norm();
			if (density <= 0.0 || speed <= 0.0)
				continue;
			const double stopping = static_cast<double>(jolt->getMass(tracked.body)) * speed / iStepSeconds;
			const double drag =
					std::min(0.5 * density * speed * speed * static_cast<double>(sbody->dragArea), stopping);
			jolt->addForce(tracked.body, toFloat(relative * (-drag / speed)), std::nullopt);
		}
	}

	// Drops what is kept about the shape and the heat of an assembly.
	void forgetAssembly(const entt::entity iRoot) {
		exposures.erase(iRoot);
		heats.erase(iRoot);
		loadWatches.erase(iRoot);
	}

	// The parts merged into a body, none for a lone one.
	[[nodiscard]] auto mergedParts(const entt::entity iRoot) const -> std::span<const entt::entity> {
		const auto it = partsOf.find(iRoot);
		return it != partsOf.end() ? std::span<const entt::entity>{it->second} : std::span<const entt::entity>{};
	}

	// The shape of an assembly as it is now.
	auto exposureOf(const scene::Scene& iScene, const entt::entity iRoot) -> AssemblyExposure& {
		auto& exposure = exposures[iRoot];
		exposure.update(iScene, iRoot, mergedParts(iRoot));
		return exposure;
	}

	// The areas the parts of an assembly show along a world direction; along its own X axis without one.
	auto areasAlong(const scene::Scene& iScene, AssemblyExposure& ioExposure, const uint32_t iBody,
					const math::vec3d& iDirection) -> std::span<const PartArea> {
		const double length = iDirection.norm();
		const auto frame = rotationFrame(jolt->getSpacePose(iBody).rotation);
		const math::vec3d local =
				length > g_stillAir ? frame.toLocalDirection(iDirection / length) : math::vec3d{1.0, 0.0, 0.0};
		return ioExposure.getAreas(local, exposureRaster, iScene.getTaskScheduler());
	}

	// The air around a body in the gathered atmospheres, none outside them.
	[[nodiscard]] auto airAround(const scene::Scene& iScene, const uint32_t iBody) const -> std::optional<BodyAir> {
		const math::vec3d point = toWorld(iScene, jolt->getCenterOfMass(iBody));
		const auto found = airAt(airSources, point);
		if (!found)
			return std::nullopt;
		const auto& source = airSources[found->first];
		return BodyAir{.source = found->first,
					   .altitude = found->second,
					   .density = source.air.getDensity(found->second),
					   .velocity = toDouble(jolt->getSpaceVelocity(iBody)) - source.windAt(point)};
	}

	// The `AeroSurface`s of an assembly and the index of their part.
	void gatherSurfaces(const scene::Scene& iScene, const entt::entity iRoot) {
		aeroParts.clear();
		aeroIndices.clear();
		const auto& registry = scene::RegistryAccess::get(iScene);
		const auto add = [&](const entt::entity iPart, const size_t iIndex) -> void {
			const auto* surface = registry.try_get<scene::component::AeroSurface>(iPart);
			if (surface == nullptr || !surface->enabled)
				return;
			aeroParts.push_back({.surface = surface});
			aeroIndices.push_back(iIndex);
		};
		add(iRoot, 0);
		const auto parts = mergedParts(iRoot);
		for (size_t index = 0; index < parts.size(); ++index) add(parts[index], index + 1);
	}

	// The air pushes the parts with an `AeroSurface` over the next step, each at its centre of pressure.
	void applyAirSurfaces(scene::Scene& ioScene, const double iStepSeconds) {
		if (airSources.empty() || scene::RegistryAccess::get(ioScene).view<scene::component::AeroSurface>().empty())
			return;
		for (const auto& tracked: synced) {
			if (isFree(ioScene, tracked) == nullptr)
				continue;
			gatherSurfaces(ioScene, tracked.entity);
			const auto air = aeroParts.empty() ? std::nullopt : airAround(ioScene, tracked.body);
			if (!air || air->density <= 0.0)
				continue;
			auto& exposure = exposureOf(ioScene, tracked.entity);
			const auto areas = areasAlong(ioScene, exposure, tracked.body, -air->velocity);
			const auto places = exposure.getPlaces();
			const auto pose = jolt->getSpacePose(tracked.body);
			const auto frame = rotationFrame(pose.rotation);
			const math::vec3d toCentre = toDouble(pose.position) - toDouble(jolt->getCenterOfMass(tracked.body));
			for (size_t index = 0; index < aeroParts.size(); ++index) {
				auto& part = aeroParts[index];
				const auto& place = places[aeroIndices[index]];
				const auto& [area, silhouette] = areas[aeroIndices[index]];
				const auto& centre = part.surface->centre;
				const auto& normal = part.surface->normal;
				const math::vec4 point = place * math::vec4{centre.x(), centre.y(), centre.z(), 1.f};
				const math::vec4 up = place * math::vec4{normal.x(), normal.y(), normal.z(), 0.f};
				part.arm = toCentre + frame.toWorldDirection(toDouble({point.x(), point.y(), point.z()}));
				part.normal = frame.toWorldDirection(toDouble({up.x(), up.y(), up.z()})).normalized();
				part.area = area;
				part.shown = silhouette > 0.0 ? area / silhouette : 1.0;
			}
			const auto watch = loadWatches.find(tracked.entity);
			aeroShares.resize(watch != loadWatches.end() ? aeroParts.size() : 0);
			const auto load =
					sumAeroForces(aeroParts,
								  {.velocity = air->velocity,
								   .angularVelocity = toDouble(jolt->getSpaceAngularVelocity(tracked.body)),
								   .density = air->density,
								   .soundSpeed = airSources[air->source].air.getSpeedOfSound(air->altitude),
								   .mass = static_cast<double>(jolt->getMass(tracked.body)),
								   .inverseInertia = static_cast<double>(jolt->getLargestInverseInertia(tracked.body)),
								   .seconds = iStepSeconds},
								  aeroShares);
			for (size_t index = 0; index < aeroShares.size(); ++index) {
				const size_t part = aeroIndices[index];
				watch->second.pushes.push_back(
						{.part = part == 0 ? tracked.entity : mergedParts(tracked.entity)[part - 1],
						 .load = {.force = aeroShares[index].force, .torque = aeroShares[index].torque}});
			}
			math::vec3f force = toFloat(load.force);
			math::vec3f torque = toFloat(load.torque);
			if (!tracked.space) {
				force.z() = 0.f;
				torque = {0.f, 0.f, torque.z()};
			}
			jolt->addForce(tracked.body, force, std::nullopt);
			jolt->addTorque(tracked.body, torque);
		}
	}

	// What pushed one part over the next step, its torque at the centre of mass of the assembly.
	struct PartPush {
		entt::entity part = entt::null;
		LinkLoad load;
	};

	// The loads of an assembly a script or the code reads, measured at each step while it does.
	struct LoadWatch {
		std::vector<PartPush> pushes;
		// Gravity of the wheels of a vehicle, given in place of the one of the world.
		std::optional<math::vec3f> drivenGravity;
		// The body and its motion just before the solver, none when the solver does not move it.
		std::optional<uint32_t> body;
		PendingLoad pending;
		math::vec3f velocity{0.f, 0.f, 0.f};
		math::vec3f angularVelocity{0.f, 0.f, 0.f};
		// Steps since the last read.
		uint32_t unread = 0;
		// The last loads measured and the part each one hangs from, in the order of `readLoads`.
		std::vector<LinkLoad> links;
		std::vector<uint32_t> parents;
		bool measured = false;
	};

	// Steps an assembly is still measured after its last read.
	static constexpr uint32_t g_watchSteps = 120;

	// Notes a force and a torque at the centre of mass given to a part, when its assembly is watched.
	void recordPush(const entt::entity iPart, const math::vec3f& iForce, const math::vec3f& iTorque) {
		if (loadWatches.empty())
			return;
		const auto root = partRoot.find(iPart);
		if (const auto watch = loadWatches.find(root != partRoot.end() ? root->second : iPart);
			watch != loadWatches.end())
			watch->second.pushes.push_back(
					{.part = iPart, .load = {.force = toDouble(iForce), .torque = toDouble(iTorque)}});
	}

	// Reads the motion of the watched assemblies and what pushes them, just before the solver.
	void beginLoads(const scene::Scene& iScene) {
		if (loadWatches.empty()) {
			if (std::exchange(loadsWatched, false))
				jolt->watchContacts({});
			return;
		}
		loadsWatched = true;
		std::erase_if(loadWatches, [](auto& ioEntry) -> bool { return ++ioEntry.second.unread > g_watchSteps; });
		std::vector<uint32_t> watched;
		for (auto& [root, watch]: loadWatches) {
			const auto& sbody = scene::RegistryAccess::get(iScene).get<scene::component::PhysicBody>(root).body;
			watch.body = sbody.type == scene::SceneBody::BodyType::Dynamic ? find(sbody.bodyId) : std::nullopt;
			if (watch.body &&
				(heldBodies.contains(*watch.body) || isFrozen(*watch.body) || !jolt->isAwake(*watch.body)))
				watch.body.reset();
			if (!watch.body)
				continue;
			watched.push_back(*watch.body);
			watch.pending = jolt->getPendingLoad(*watch.body);
			watch.velocity = jolt->getSpaceVelocity(*watch.body);
			watch.angularVelocity = jolt->getSpaceAngularVelocity(*watch.body);
		}
		jolt->watchContacts(std::move(watched));
	}

	// Measures the loads inside the watched assemblies, just after the solver.
	void endLoads(const scene::Scene& iScene, const double iStepSeconds) {
		for (auto& [root, watch]: loadWatches) {
			if (watch.body)
				watch.measured = measureLoads(iScene, root, watch, iStepSeconds);
			watch.pushes.clear();
			watch.drivenGravity.reset();
		}
	}

	// The parts of a watched assembly: masses, places, links and what was given to each.
	auto gatherLoadNodes(const scene::Scene& iScene, const entt::entity iRoot, LoadWatch& ioWatch) -> bool {
		const auto parts = mergedParts(iRoot);
		std::vector<std::optional<float>> masses{massOverride(iRoot)};
		loadIndices.clear();
		loadIndices.emplace_back(iRoot, 0u);
		for (uint32_t index = 0; index < static_cast<uint32_t>(parts.size()); ++index) {
			masses.push_back(massOverride(parts[index]));
			loadIndices.emplace_back(parts[index], index + 1);
		}
		if (!jolt->readColliders(*ioWatch.body, masses, loadColliders))
			return false;
		ioWatch.parents.assign(parts.size() + 1, 0);
		std::ranges::sort(loadIndices);
		loadNodes.clear();
		for (const auto& collider: loadColliders)
			loadNodes.push_back({.parent = 0,
								 .mass = static_cast<double>(collider.mass),
								 .centre = toDouble(collider.centre),
								 .place = toDouble(collider.place),
								 .inertia = {toDouble(collider.inertia[0]), toDouble(collider.inertia[1]),
											 toDouble(collider.inertia[2])},
								 .applied = {}});
		const auto& registry = scene::RegistryAccess::get(iScene);
		for (uint32_t index = 1; index < static_cast<uint32_t>(loadNodes.size()); ++index) {
			std::optional<uint32_t> carrier;
			entt::entity entity = parts[index - 1];
			while (!carrier) {
				const auto parent = iScene.findEntityByUUID(registry.get<scene::component::Hierarchy>(entity).parentId);
				if (!parent)
					break;
				entity = static_cast<entt::entity>(parent);
				carrier = loadIndexOf(entity);
			}
			loadNodes[index].parent = ioWatch.parents[index] = carrier.value_or(0);
		}
		for (const auto& [part, load]: ioWatch.pushes) {
			auto& applied = loadNodes[loadIndexOf(part).value_or(0)].applied;
			applied.force += load.force;
			applied.torque += load.torque;
		}
		return true;
	}

	// Index of a part of the gathered assembly.
	[[nodiscard]] auto loadIndexOf(const entt::entity iPart) const -> std::optional<uint32_t> {
		const auto found = std::ranges::lower_bound(loadIndices, iPart, {}, &std::pair<entt::entity, uint32_t>::first);
		return found != loadIndices.end() && found->first == iPart ? std::optional{found->second} : std::nullopt;
	}

	// Where something outside holds the gathered assembly: contacts, wheels on the ground, joints.
	void gatherSupports(const scene::Scene& iScene, const entt::entity iRoot, const uint32_t iBody,
						const double iStepSeconds) {
		loadSupports.clear();
		for (const auto& arm: jolt->getContactArms(iBody))
			loadSupports.push_back({.node = jolt->getNearestCollider(iBody, arm), .arm = toDouble(arm)});
		for (const auto& [id, entity]: vehicles) {
			if (entity != iRoot)
				continue;
			// The wheels touch where the last collision step started, which the body has left since.
			const double subStep = iStepSeconds / static_cast<double>(std::max(settings.solverSubSteps, 1u));
			const math::vec3d centre =
					toDouble(jolt->getCenterOfMass(iBody)) - toDouble(jolt->getSpaceVelocity(iBody)) * subStep;
			for (const auto& wheel: jolt->getVehicleState(id).wheels)
				if (wheel.contact)
					loadSupports.push_back({.node = 0, .arm = toDouble(wheel.contactPoint) - centre});
		}
		const size_t firstJoint = loadSupports.size();
		std::vector<uint32_t> ids;
		for (const auto [handle, component]:
			 scene::RegistryAccess::get(iScene).view<const scene::component::PhysicJoint>().each()) {
			const auto& joint = component.joint;
			if (joint.jointId == 0)
				continue;
			const auto owner = jointOwnerOf(iScene, handle);
			auto node = owner ? loadIndexOf(*owner) : std::nullopt;
			if (!node && joint.connected != core::UUID{0})
				if (const auto other = iScene.findEntityByUUID(joint.connected); other)
					node = loadIndexOf(static_cast<entt::entity>(other));
			if (!node)
				continue;
			const auto id = static_cast<uint32_t>(joint.jointId);
			const auto arm = jolt->getJointArm(id, iBody);
			if (!arm)
				continue;
			// In the order of the joints, whatever the order of the components.
			const auto place = std::ranges::upper_bound(ids, id) - ids.begin();
			ids.insert(ids.begin() + place, id);
			loadSupports.insert(loadSupports.begin() + static_cast<std::ptrdiff_t>(firstJoint) + place,
								{.node = *node,
								 .arm = toDouble(*arm),
								 .holdsTorque = joint.type != scene::SceneJoint::Type::Distance});
		}
	}

	// The load through each link of an assembly over the last step; false when its colliders cannot be read.
	auto measureLoads(const scene::Scene& iScene, const entt::entity iRoot, LoadWatch& ioWatch,
					  const double iStepSeconds) -> bool {
		const uint32_t body = *ioWatch.body;
		const auto& sbody = scene::RegistryAccess::get(iScene).get<scene::component::PhysicBody>(iRoot).body;
		if (!gatherLoadNodes(iScene, iRoot, ioWatch))
			return false;
		const LoadMotion motion{.angularVelocity = toDouble(jolt->getSpaceAngularVelocity(body)),
								.fixedRotation = sbody.fixedRotation,
								.planar = sbody.dimension == scene::SceneBody::Dimension::Plane};
		gatherSupports(iScene, iRoot, body, iStepSeconds);
		if (!loadSupports.empty()) {
			// What the supports gave: the change of motion (none when it fell asleep) less what pushes the whole body.
			const bool awake = jolt->isAwake(body);
			const auto change = [&](const math::vec3f& iAfter, const math::vec3f& iBefore) -> math::vec3d {
				return awake ? toDouble(iAfter - iBefore) / iStepSeconds : math::vec3d{0.0, 0.0, 0.0};
			};
			double mass = 0.0;
			for (const auto& node: loadNodes) mass += node.mass;
			const math::vec3d gravity = toDouble(ioWatch.drivenGravity.value_or(ioWatch.pending.gravity));
			const math::vec3d acceleration = change(jolt->getSpaceVelocity(body), ioWatch.velocity);
			LinkLoad held{.force = (acceleration - gravity) * mass - toDouble(ioWatch.pending.force), .torque = {}};
			if (!motion.fixedRotation)
				held.torque = applyInertia(sumInertia(loadNodes),
										   change(jolt->getSpaceAngularVelocity(body), ioWatch.angularVelocity)) -
							  toDouble(ioWatch.pending.torque);
			if (motion.planar) {
				held.force.z() = 0.0;
				held.torque = {0.0, 0.0, held.torque.z()};
				for (auto& support: loadSupports) support.arm.z() = 0.0;
			}
			shareSupports(loadNodes, loadSupports, held);
		}
		loadSolver.solve(loadNodes, motion, ioWatch.links);
		return true;
	}

	// What the air around a body does to its heat; the flow is left out on rails and for a held body.
	[[nodiscard]] auto heatAirOf(const BodyAir& iAir, const bool iFlow) const -> HeatAir {
		const auto& air = airSources[iAir.source].air;
		const double temperature = air.getTemperature(iAir.altitude);
		const double surface = air.getDensity(0.0);
		const double share = surface > 0.0 ? std::clamp(iAir.density / surface, 0.0, 1.0) : 0.0;
		const auto fourth = [](const double iValue) -> double { return iValue * iValue * iValue * iValue; };
		const double sky = (1.0 - share) * fourth(HeatAir{}.surroundings) + share * fourth(temperature);
		HeatAir heat{.surroundings = std::sqrt(std::sqrt(sky))};
		const double speed = iAir.velocity.norm();
		const double sound = air.getSpeedOfSound(iAir.altitude);
		const double molarMass = air.getMolarMass(iAir.altitude);
		if (!iFlow || speed <= g_stillAir || sound <= 0.0 || molarMass <= 0.0)
			return heat;
		const double ratio = std::max(static_cast<double>(air.heatRatio), 1.01);
		const double mach = speed / sound;
		heat.flux =
				iAir.density * speed * ratio * scene::component::Atmosphere::gasConstant / ((ratio - 1.0) * molarMass);
		// Air stopped against a wall through a turbulent layer: 90 % of the heating of a full stop.
		heat.recoveryTemperature = temperature * (1.0 + 0.9 * 0.5 * (ratio - 1.0) * mach * mach);
		return heat;
	}

	// The heat of every assembly with a `ThermalPart` over a step, a long one during a time warp.
	void stepHeat(scene::Scene& ioScene, const double iSeconds) {
		auto& registry = scene::RegistryAccess::get(ioScene);
		if (registry.view<scene::component::ThermalPart>().empty())
			return;
		gatherAirSources(ioScene, airSources);
		for (const auto& tracked: synced) {
			const auto parts = mergedParts(tracked.entity);
			const auto isThermal = [&registry](const entt::entity iPart) -> bool {
				return registry.all_of<scene::component::ThermalPart>(iPart);
			};
			if (!isThermal(tracked.entity) && std::ranges::none_of(parts, isThermal))
				continue;
			auto& heat = heats[tracked.entity];
			if (!heat.gather(ioScene, tracked.entity, parts))
				continue;
			const auto air = airAround(ioScene, tracked.body);
			const HeatAir surroundings =
					air ? heatAirOf(*air, !onRails && !heldBodies.contains(tracked.body)) : HeatAir{};
			std::span<const PartArea> areas;
			if (surroundings.flux > 0.0)
				areas = areasAlong(ioScene, exposureOf(ioScene, tracked.entity), tracked.body, -air->velocity);
			heat.expose(surroundings, areas);
			heat.step(ioScene, iSeconds);
		}
	}

	// Where a body in the solver stands in the world, in double: the scene origin plus its Jolt position.
	[[nodiscard]] static auto toWorldPoint(const scene::Scene& iScene, const math::vec3f& iLocal) -> math::vec3d {
		return iScene.getWorldOrigin() + toDouble(iLocal);
	}

	// An arc on rails, its epoch state in double, evaluated for the whole time since: no rounding from step to step.
	struct RailsTrack {
		// Entity of the orbited source; 0 under the uniform pull.
		core::UUID source;
		// The arc, its source index refreshed at each step.
		RailsArc arc;
		// State at the epoch: relative to the source on an orbit, in the world under the uniform pull.
		math::OrbitState epoch;
		// Time since the epoch.
		double elapsed = 0.0;
		// Orbit elements of the epoch state, around the source.
		math::OrbitElements elements;
		// Offset from the source after the last step, along the arc.
		math::vec3d relative{0.0, 0.0, 0.0};
		// Height of the body's centre over the ground it would rest on, from its bounds at the epoch.
		double lift = 0.0;
		// The body rests on the ground of its source.
		bool landed = false;
		// Where it rests, in the frame of its source: it turns with it.
		math::vec3d landedLocal{0.0, 0.0, 0.0};
		// Its axes when it rests, in the frame of its source.
		scene::component::PlanetFrame landedAxes;
		// World state after the last step.
		math::OrbitState world;
		// Jolt position read back after the last write: another position means the body was moved meanwhile.
		math::vec3f written{0.f, 0.f, 0.f};
	};

	// A body of a group joined by joints, which keeps its place in the group on rails.
	struct RailsMember {
		uint32_t body = 0;
		// Its place and its motion: around the mass centre on an arc, in the frame of the anchor for a held group.
		math::vec3d offset{0.0, 0.0, 0.0};
		math::vec4f rotation{0.f, 0.f, 0.f, 1.f};
		math::vec3d velocity{0.0, 0.0, 0.0};
		math::vec3f angularVelocity{0.f, 0.f, 0.f};
		// World state after the last step of a group on an arc.
		math::OrbitState world;
		// Jolt position read back after the last write: another position means the body was moved meanwhile.
		math::vec3f written{0.f, 0.f, 0.f};
	};

	// Bodies joined by joints: on rails they move as one, so every joint keeps its pose.
	struct RailsGroup {
		// The heaviest body first.
		std::vector<RailsMember> members;
		// Joined to the world or to a body out of the solver: the group keeps its place from it.
		bool held = false;
		std::optional<uint32_t> anchor;
		SpacePose anchorPose;
		// Arc of the mass centre of a group that is not held.
		RailsTrack track;
		math::OrbitState start;
		float gravityFactor = 1.f;
		bool fields = true;
		// The places of the members are to be read at the next arc.
		bool fresh = true;
	};

	// A body moving on rails in the current step.
	struct RailedBody {
		uint32_t body = 0;
		core::UUID owner;
		bool fields = true;
		bool plane = false;
		float planeZ = 0.f;
		// World state at the start of the step.
		math::OrbitState start;
		RailsTrack* track = nullptr;
		bool moved = false;
		// The group this entry moves, by its mass centre; `body` is then its heaviest body.
		RailsGroup* group = nullptr;
	};

	// The railed body whose own source is a railed body not moved yet, which must move first; none when it can move.
	[[nodiscard]] auto waitsFor(const std::vector<RailedBody>& iRailed,
								const std::unordered_map<uint64_t, size_t>& iByOwner, const RailedBody& iBody) const
			-> std::optional<size_t> {
		if (!iBody.track->arc.source)
			return std::nullopt;
		const auto it = iByOwner.find(static_cast<uint64_t>(iBody.track->source));
		if (it == iByOwner.end() || iRailed[it->second].moved)
			return std::nullopt;
		return it->second;
	}

	// State of the source of a railed body at the start or the end of the step: its track, else the gathered sources.
	[[nodiscard]] auto sourceState(const std::vector<RailedBody>& iRailed,
								   const std::unordered_map<uint64_t, size_t>& iByOwner, const size_t iIndex,
								   const bool iEnd) const -> math::OrbitState {
		const auto& track = *iRailed[iIndex].track;
		if (const auto it = iByOwner.find(static_cast<uint64_t>(track.source));
			it != iByOwner.end() && it->second != iIndex)
			return iEnd && iRailed[it->second].moved ? iRailed[it->second].track->world : iRailed[it->second].start;
		const auto& source = fieldSources[*track.arc.source];
		if (!iEnd)
			return {.position = source.previousPosition, .velocity = source.previousVelocity};
		return {.position = source.position, .velocity = source.velocity};
	}

	// Starts a new arc when the body has none, was moved, changed source or felt another pull.
	void prepareTrack(std::vector<RailedBody>& ioRailed, const std::unordered_map<uint64_t, size_t>& iByOwner,
					  const size_t iIndex, const RailsArc& iArc) const {
		auto& railed = ioRailed[iIndex];
		auto& track = *railed.track;
		const core::UUID source = iArc.source ? fieldSources[*iArc.source].owner : core::UUID{0};
		// The very same arc, bit for bit: any change of pull starts a new one.
		const bool same = track.elapsed > 0.0 && track.source == source &&
						  track.arc.source.has_value() == iArc.source.has_value() &&
						  std::bit_cast<uint64_t>(track.arc.gravitationalParameter) ==
								  std::bit_cast<uint64_t>(iArc.gravitationalParameter) &&
						  track.arc.acceleration == iArc.acceleration;
		track.arc = iArc;
		if (same)
			return;
		track.source = source;
		track.elapsed = 0.0;
		track.landed = false;
		track.epoch = railed.start;
		if (iArc.source) {
			const auto origin = sourceState(ioRailed, iByOwner, iIndex, false);
			track.epoch = {.position = railed.start.position - origin.position,
						   .velocity = railed.start.velocity - origin.velocity};
			track.elements = math::toOrbitElements(track.epoch, iArc.gravitationalParameter);
			track.relative = track.epoch.position;
			track.lift = liftOf(railed.body, track.epoch.position);
		}
	}

	// Height of a body's centre over the ground it rests on, along a direction: its bounds seen along it.
	[[nodiscard]] auto liftOf(const uint32_t iBody, const math::vec3d& iUp) const -> double {
		const auto [centre, half] = jolt->getBounds(iBody);
		const double norm = iUp.norm();
		if (norm <= 0.0)
			return static_cast<double>(half.norm());
		const math::vec3d up = iUp / norm;
		return std::abs(static_cast<double>(half.x()) * up.x()) + std::abs(static_cast<double>(half.y()) * up.y()) +
			   std::abs(static_cast<double>(half.z()) * up.z());
	}

	// Below this height over its resting place and this speed over the ground, a body starting an arc stays put.
	static constexpr double g_restHeight = 0.05;
	static constexpr double g_restSpeed = 0.5;

	// A body rests on the ground at a point of its arc: it stays there, in the frame of its source, turned as it was.
	void land(RailsTrack& ioTrack, const uint32_t iBody, const RailsGround& iGround, const math::vec3d& iRelative,
			  const double iBeforeEnd, const double iLift) const {
		math::vec3d local = iGround.toLocal(iRelative, iBeforeEnd);
		if (const double norm = local.norm(); norm > 0.0)
			local *= (iGround.radiusAt(local) + iLift) / norm;
		ioTrack.landed = true;
		ioTrack.landedLocal = local;
		const auto axes = rotationFrame(jolt->getSpacePose(iBody).rotation);
		ioTrack.landedAxes = {.axisX = iGround.toLocal(axes.axisX, iBeforeEnd),
							  .axisY = iGround.toLocal(axes.axisY, iBeforeEnd),
							  .axisZ = iGround.toLocal(axes.axisZ, iBeforeEnd)};
	}

	// Moves a railed body, carried along with its source when that source is a railed body that already moved.
	void moveOnRails(std::vector<RailedBody>& ioRailed, const std::unordered_map<uint64_t, size_t>& iByOwner,
					 const size_t iIndex, const double iSeconds) const {
		auto& railed = ioRailed[iIndex];
		auto& track = *railed.track;
		const double from = track.elapsed;
		track.elapsed += iSeconds;
		if (!track.arc.source) {
			track.world = followArc(track.arc, fieldSources, track.epoch, track.elapsed);
		} else {
			const auto& ground = railsGrounds[*track.arc.source];
			if (!track.landed) {
				const double lift = track.lift;
				const auto resting = [&]() -> bool {
					const math::vec3d groundVelocity = ground.angularVelocity ^ track.epoch.position;
					const double rest = ground.radiusAt(ground.toLocal(track.epoch.position, track.elapsed)) + lift;
					return track.epoch.position.norm() <= rest + g_restHeight &&
						   (track.epoch.velocity - groundVelocity).norm() <= g_restSpeed;
				};
				const auto moved = followArc(track.arc, fieldSources, track.epoch, track.elapsed);
				const bool stopped = moved.velocity.normSq() == 0.0;
				const RailsSpan span{.from = from,
									 .to = track.elapsed,
									 .fromDistance = track.relative.norm(),
									 .toDistance = stopped ? 0.0 : moved.position.norm()};
				track.relative = moved.position;
				if (from == 0.0 && resting()) {
					land(track, railed.body, ground, track.epoch.position, track.elapsed, lift);
				} else if (const auto hit = findLanding(track.arc, track.epoch, track.elements, span, ground, lift)) {
					land(track, railed.body, ground,
						 math::propagateKepler(track.epoch, track.arc.gravitationalParameter, *hit).position,
						 track.elapsed - *hit, lift);
				} else if (stopped) {
					// Stopped on the sphere of the source: it rests there.
					land(track, railed.body, ground, moved.position, 0.0, lift);
				} else {
					const auto origin = sourceState(ioRailed, iByOwner, iIndex, true);
					track.world = {.position = origin.position + moved.position,
								   .velocity = origin.velocity + moved.velocity};
				}
			}
			if (track.landed) {
				const auto origin = sourceState(ioRailed, iByOwner, iIndex, true);
				const math::vec3d relative = ground.toWorld(track.landedLocal);
				track.world = {.position = origin.position + relative,
							   .velocity = origin.velocity + (ground.angularVelocity ^ relative)};
			}
		}
		if (railed.plane)
			track.world.velocity.z() = 0.0;
		railed.moved = true;
	}

	// Sources first, so a moon carries its satellites; a cycle of sources moves in body order.
	void moveAllOnRails(std::vector<RailedBody>& ioRailed, const std::unordered_map<uint64_t, size_t>& iByOwner,
						const double iSeconds) const {
		size_t left = ioRailed.size();
		while (left > 0) {
			bool progress = false;
			for (size_t index = 0; index < ioRailed.size(); ++index) {
				if (ioRailed[index].moved)
					continue;
				if (const auto other = waitsFor(ioRailed, iByOwner, ioRailed[index]); other && *other != index)
					continue;
				moveOnRails(ioRailed, iByOwner, index, iSeconds);
				progress = true;
				--left;
			}
			if (progress)
				continue;
			for (size_t index = 0; index < ioRailed.size(); ++index)
				if (!ioRailed[index].moved) {
					moveOnRails(ioRailed, iByOwner, index, iSeconds);
					--left;
					break;
				}
		}
	}

	[[nodiscard]] static auto toDouble(const math::vec3f& iVector) -> math::vec3d {
		return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
	}

	[[nodiscard]] static auto toFloat(const math::vec3d& iVector) -> math::vec3f {
		return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
	}

	// The world state of a body for a step on rails: the exact one of its track when nothing moved it since.
	[[nodiscard]] auto railsStart(const scene::Scene& iScene, std::unordered_map<uint32_t, RailsTrack>& ioTracks,
								  const uint32_t iBody, const math::vec3f& iVelocity) const -> math::OrbitState {
		const math::vec3f local = jolt->getSpacePose(iBody).position;
		if (const auto it = ioTracks.find(iBody); it != ioTracks.end()) {
			if (it->second.written == local)
				return it->second.world;
			ioTracks.erase(it);
		}
		return {.position = toWorld(iScene, local), .velocity = toDouble(iVelocity)};
	}

	// The world state of a body: the exact one of its arc while it is on rails, else its Jolt state.
	[[nodiscard]] auto exactState(const scene::Scene& iScene, const uint32_t iBody) const -> math::OrbitState {
		const math::vec3f local = jolt->getSpacePose(iBody).position;
		for (const auto* tracks: {&railsTracks, &heldTracks})
			if (const auto it = tracks->find(iBody); it != tracks->end() && it->second.written == local)
				return it->second.world;
		for (const auto& group: railsGroups | std::views::values)
			if (const auto it = std::ranges::find(group.members, iBody, &RailsMember::body);
				!group.held && it != group.members.end() && it->written == local)
				return it->world;
		return {.position = toWorld(iScene, local), .velocity = toDouble(jolt->getSpaceVelocity(iBody))};
	}

	// Writes the world state of a track back to its Jolt body, relative to the scene origin.
	void writeTrack(const scene::Scene& iScene, const uint32_t iBody, RailsTrack& ioTrack, const bool iPlane,
					const float iPlaneZ, const math::vec3f& iVelocity) const {
		math::vec3f local = toFloat(ioTrack.world.position - originOf(iScene));
		if (iPlane)
			local.z() = iPlaneZ;
		jolt->setSpaceMotion(iBody, local, iVelocity);
		ioTrack.written = jolt->getSpacePose(iBody).position;
	}

	// The bodies each body is joined to, none for the world.
	using JointNeighbours = std::map<uint32_t, std::vector<std::optional<uint32_t>>>;

	// The group of a loose body: all it reaches through the joints, held by what is not loose.
	[[nodiscard]] auto joinRailsGroup(const uint32_t iBody, const JointNeighbours& iNeighbours,
									  const std::map<uint32_t, bool>& iLoose, const std::set<uint32_t>& iAlone) const
			-> RailsGroup {
		RailsGroup group;
		group.members.emplace_back().body = iBody;
		for (size_t next = 0; next < group.members.size(); ++next) {
			const auto neighbours = iNeighbours.find(group.members[next].body);
			if (neighbours == iNeighbours.end())
				continue;
			for (const auto& other: neighbours->second) {
				if (!other) {
					// The world holds more firmly than a body.
					group.held = true;
					group.anchor.reset();
				} else if (iLoose.contains(*other)) {
					if (!std::ranges::contains(group.members, *other, &RailsMember::body))
						group.members.emplace_back().body = *other;
				} else if (!iAlone.contains(*other) && !group.held) {
					group.held = true;
					group.anchor = other;
				}
			}
		}
		const auto heaviest = std::ranges::max_element(
				group.members, {}, [this](const RailsMember& iMember) -> float { return jolt->getMass(iMember.body); });
		std::iter_swap(group.members.begin(), heaviest);
		group.fields = iLoose.at(group.members.front().body);
		return group;
	}

	// Whether a group goes on from the last step on rails: the same bodies, none of them moved since.
	[[nodiscard]] auto isSameGroup(const RailsGroup& iKept, const RailsGroup& iGroup) const -> bool {
		return iKept.held == iGroup.held && iKept.anchor == iGroup.anchor &&
			   std::ranges::equal(iKept.members, iGroup.members, {}, &RailsMember::body, &RailsMember::body) &&
			   std::ranges::all_of(iKept.members, [this](const RailsMember& iMember) -> bool {
				   return iMember.written == jolt->getSpacePose(iMember.body).position;
			   });
	}

	// Reads the places of the members of a new group: from its mass centre, or in the frame of its anchor.
	void startGroup(const scene::Scene& iScene, RailsGroup& ioGroup) const {
		for (auto& member: ioGroup.members) member.written = jolt->getSpacePose(member.body).position;
		if (ioGroup.held) {
			if (!ioGroup.anchor)
				return;
			ioGroup.anchorPose = jolt->getSpacePose(*ioGroup.anchor);
			const math::vec4f back = conjugate(ioGroup.anchorPose.rotation);
			const math::vec3f velocity = jolt->getSpaceVelocity(*ioGroup.anchor);
			const math::vec3f spin = jolt->getSpaceAngularVelocity(*ioGroup.anchor);
			const math::vec3f centre = jolt->getCenterOfMass(*ioGroup.anchor);
			for (auto& member: ioGroup.members) {
				const auto pose = jolt->getSpacePose(member.body);
				const math::vec3f carried = velocity + (spin ^ (jolt->getCenterOfMass(member.body) - centre));
				member.offset = toDouble(rotate(back, pose.position - ioGroup.anchorPose.position));
				member.rotation = multiply(back, pose.rotation);
				member.velocity = toDouble(rotate(back, jolt->getSpaceVelocity(member.body) - carried));
				member.angularVelocity = rotate(back, jolt->getSpaceAngularVelocity(member.body) - spin);
			}
			return;
		}
		double mass = 0.0;
		double weight = 0.0;
		for (const auto& member: ioGroup.members) {
			const auto share = static_cast<double>(jolt->getMass(member.body));
			mass += share;
			weight += share * static_cast<double>(jolt->getGravityFactor(member.body));
			ioGroup.start.position += toWorld(iScene, jolt->getCenterOfMass(member.body)) * share;
			ioGroup.start.velocity += toDouble(jolt->getSpaceVelocity(member.body)) * share;
		}
		if (mass <= 0.0)
			return;
		ioGroup.start.position *= 1.0 / mass;
		ioGroup.start.velocity *= 1.0 / mass;
		ioGroup.gravityFactor = static_cast<float>(weight / mass);
	}

	// Gathers the 3D bodies joined by joints before anything moves in a step on rails.
	void gatherRailsGroups(const scene::Scene& iScene) {
		JointNeighbours neighbours;
		for (const auto& [body, other]: jolt->getJointLinks()) {
			if (body)
				neighbours[*body].push_back(other);
			if (other)
				neighbours[*other].push_back(body);
		}
		if (neighbours.empty()) {
			railsGroups.clear();
			return;
		}
		const auto& registry = scene::RegistryAccess::get(iScene);
		std::map<uint32_t, bool> loose;
		// A source of gravity and a body of the plane follow their own arc.
		std::set<uint32_t> alone;
		for (const auto& tracked: synced) {
			if (!neighbours.contains(tracked.body))
				continue;
			const auto* sbody = isFree(iScene, tracked);
			if (sbody == nullptr)
				continue;
			if (tracked.space && !registry.all_of<scene::component::GravitySource>(tracked.entity))
				loose[tracked.body] = sbody->gravityFields;
			else
				alone.insert(tracked.body);
		}
		std::map<uint32_t, RailsGroup> groups;
		std::set<uint32_t> seen;
		for (const uint32_t body: loose | std::views::keys) {
			if (seen.contains(body))
				continue;
			auto group = joinRailsGroup(body, neighbours, loose, alone);
			for (const auto& member: group.members) seen.insert(member.body);
			if (group.members.size() == 1 && !group.held)
				continue;
			const uint32_t leader = group.members.front().body;
			if (const auto it = railsGroups.find(leader); it != railsGroups.end() && isSameGroup(it->second, group)) {
				it->second.start = it->second.track.world;
				groups.insert(railsGroups.extract(it));
				continue;
			}
			startGroup(iScene, group);
			groups.emplace(leader, std::move(group));
		}
		railsGroups = std::move(groups);
	}

	// Legs on a slope hold the centre of a group higher or lower than its bounds say, up to this height.
	static constexpr double g_groupRestHeight = 0.25;

	// A group starting an arc: where its bodies are around its mass centre, and how high that centre rests.
	void fitGroup(const scene::Scene& iScene, RailsGroup& ioGroup, const double iSeconds) const {
		auto& track = ioGroup.track;
		if (std::exchange(ioGroup.fresh, false))
			for (auto& member: ioGroup.members) {
				const auto pose = jolt->getSpacePose(member.body);
				member.offset = toWorld(iScene, pose.position) - ioGroup.start.position;
				member.rotation = pose.rotation;
				member.velocity = toDouble(jolt->getSpaceVelocity(member.body)) - ioGroup.start.velocity;
			}
		const double norm = track.epoch.position.norm();
		if (!track.arc.source || norm <= 0.0)
			return;
		const math::vec3d up = track.epoch.position / norm;
		double lift = 0.0;
		for (const auto& member: ioGroup.members) {
			const math::vec3d centre = toWorld(iScene, jolt->getBounds(member.body).first);
			lift = std::max(lift, (ioGroup.start.position - centre) * up + liftOf(member.body, up));
		}
		const auto& ground = railsGrounds[*track.arc.source];
		const double height = norm - ground.radiusAt(ground.toLocal(track.epoch.position, iSeconds));
		const double speed = (track.epoch.velocity - (ground.angularVelocity ^ track.epoch.position)).norm();
		const bool resting = std::abs(height - lift) <= g_groupRestHeight && speed <= g_restSpeed;
		track.lift = resting ? height : lift;
	}

	// Writes the bodies of a group around its mass centre: turned with the ground once it rests on it.
	void writeGroup(const scene::Scene& iScene, RailsGroup& ioGroup) const {
		const auto& track = ioGroup.track;
		const bool landed = track.landed && track.arc.source.has_value();
		math::vec4f turn{0.f, 0.f, 0.f, 1.f};
		math::vec3d spin{0.0, 0.0, 0.0};
		if (landed) {
			const auto& ground = railsGrounds[*track.arc.source];
			const scene::component::PlanetFrame axes{.axisX = ground.toWorld(track.landedAxes.axisX),
													 .axisY = ground.toWorld(track.landedAxes.axisY),
													 .axisZ = ground.toWorld(track.landedAxes.axisZ)};
			turn = multiply(frameRotation(axes), conjugate(ioGroup.members.front().rotation));
			spin = ground.angularVelocity;
		}
		for (auto& member: ioGroup.members) {
			member.world = {.position = track.world.position + member.offset,
							.velocity = track.world.velocity + member.velocity};
			if (landed) {
				member.world.position = track.world.position + toDouble(rotate(turn, toFloat(member.offset)));
				jolt->setSpacePose(member.body, {.position = toFloat(member.world.position - originOf(iScene)),
												 .rotation = multiply(turn, member.rotation)});
				const math::vec3d centre = toWorld(iScene, jolt->getCenterOfMass(member.body));
				member.world.velocity = track.world.velocity + (spin ^ (centre - track.world.position));
				jolt->setSpaceAngularVelocity(member.body, toFloat(spin));
			}
			jolt->setSpaceMotion(member.body, toFloat(member.world.position - originOf(iScene)),
								 toFloat(member.world.velocity));
			member.written = jolt->getSpacePose(member.body).position;
		}
	}

	// A held group follows the body it is joined to, when that one moved.
	void carryGroup(const scene::Scene& iScene, RailsGroup& ioGroup) const {
		if (!ioGroup.anchor)
			return;
		const auto pose = jolt->getSpacePose(*ioGroup.anchor);
		if (pose.position == ioGroup.anchorPose.position && pose.rotation == ioGroup.anchorPose.rotation)
			return;
		ioGroup.anchorPose = pose;
		const scene::Entity ground = iScene.findEntityByUUID(groundUnder(iScene, *ioGroup.anchor));
		math::vec3f spin = jolt->getSpaceAngularVelocity(*ioGroup.anchor);
		if (ground)
			spin = ground.hasComponent<scene::component::Spin>()
						   ? toFloat(ground.getComponent<scene::component::Spin>().getAngularVelocity())
						   : math::vec3f{0.f, 0.f, 0.f};
		const math::vec3f velocity = jolt->getSpaceVelocity(*ioGroup.anchor);
		const math::vec3f anchorCentre = jolt->getCenterOfMass(*ioGroup.anchor);
		for (auto& member: ioGroup.members) {
			jolt->setSpacePose(member.body, {.position = pose.position + rotate(pose.rotation, toFloat(member.offset)),
											 .rotation = multiply(pose.rotation, member.rotation)});
			const math::vec3f centre = jolt->getCenterOfMass(member.body);
			const math::vec3f carried =
					ground ? toFloat(scene::component::getCarriedVelocity(iScene, ground, toWorld(iScene, centre)))
						   : velocity + (spin ^ (centre - anchorCentre));
			jolt->setSpaceVelocity(member.body, carried + rotate(pose.rotation, toFloat(member.velocity)));
			jolt->setSpaceAngularVelocity(member.body, spin + rotate(pose.rotation, member.angularVelocity));
			member.written = jolt->getSpacePose(member.body).position;
		}
	}

	// A move of the origin moves no body of a group: what was written last is read again.
	void rereadGroups(const std::set<uint32_t>& iUnmoved) {
		for (auto& group: railsGroups | std::views::values) {
			if (group.anchor)
				group.anchorPose = jolt->getSpacePose(*group.anchor);
			for (auto& member: group.members)
				if (iUnmoved.contains(member.body))
					member.written = jolt->getSpacePose(member.body).position;
		}
	}

	// The bodies of the groups still where the last step on rails wrote them.
	[[nodiscard]] auto unmovedMembers() const -> std::set<uint32_t> {
		std::set<uint32_t> unmoved;
		for (const auto& group: railsGroups | std::views::values)
			for (const auto& member: group.members)
				if (member.written == jolt->getSpacePose(member.body).position)
					unmoved.insert(member.body);
		return unmoved;
	}

	// The solver stops; the awake dynamic bodies follow their arcs for the warped duration of the step.
	void railsStep(const scene::Scene& iScene, const double iSeconds) {
		gatherSources(iScene);
		gatherRailsGrounds(iScene, fieldSources, railsGrounds);
		const math::vec3f worldGravity = settings.gravity;
		std::vector<RailedBody> railed;
		std::unordered_map<uint64_t, size_t> byOwner;
		std::unordered_map<uint32_t, RailsTrack> kept;
		std::set<uint32_t> grouped;
		for (auto& [leader, group]: railsGroups) {
			for (const auto& member: group.members) grouped.insert(member.body);
			if (group.held) {
				carryGroup(iScene, group);
				continue;
			}
			railed.push_back({.body = leader,
							  .owner = ownerOf(leader).value_or(core::UUID{0}),
							  .fields = group.fields,
							  .plane = false,
							  .planeZ = 0.f,
							  .start = group.start,
							  .track = &group.track,
							  .moved = false,
							  .group = &group});
		}
		for (const auto& tracked: synced) {
			const auto* sbody = isFree(iScene, tracked);
			if (sbody == nullptr || grouped.contains(tracked.body))
				continue;
			const auto owner = ownerOf(tracked.body).value_or(core::UUID{0});
			const auto start = railsStart(iScene, railsTracks, tracked.body, jolt->getSpaceVelocity(tracked.body));
			if (const auto it = railsTracks.find(tracked.body); it != railsTracks.end())
				kept.insert(railsTracks.extract(it));
			byOwner[static_cast<uint64_t>(owner)] = railed.size();
			railed.push_back({.body = tracked.body,
							  .owner = owner,
							  .fields = sbody->gravityFields,
							  .plane = sbody->dimension == scene::SceneBody::Dimension::Plane,
							  .planeZ = jolt->getSpacePose(tracked.body).position.z(),
							  .start = start,
							  .track = &kept[tracked.body],
							  .moved = false});
		}
		for (size_t index = 0; index < railed.size(); ++index) {
			const auto& body = railed[index];
			const float factor = body.group != nullptr ? body.group->gravityFactor : jolt->getGravityFactor(body.body);
			const bool landed = body.track->landed;
			prepareTrack(railed, byOwner, index,
						 railsArc(fieldSources, worldGravity, body.start.position, body.owner, factor, body.fields));
			if (body.group == nullptr || body.track->elapsed > 0.0)
				continue;
			// The places of its bodies turned with the ground it leaves.
			body.group->fresh = body.group->fresh || landed;
			fitGroup(iScene, *body.group, iSeconds);
		}
		moveAllOnRails(railed, byOwner, iSeconds);
		for (const auto& body: railed) {
			if (body.group != nullptr) {
				writeGroup(iScene, *body.group);
				continue;
			}
			if (const auto& track = *body.track; track.landed && track.arc.source && !body.plane) {
				// A resting body turns with its ground.
				const auto& ground = railsGrounds[*track.arc.source];
				const scene::component::PlanetFrame axes{.axisX = ground.toWorld(track.landedAxes.axisX),
														 .axisY = ground.toWorld(track.landedAxes.axisY),
														 .axisZ = ground.toWorld(track.landedAxes.axisZ)};
				jolt->setSpacePose(body.body, {.position = jolt->getSpacePose(body.body).position,
											   .rotation = frameRotation(axes)});
				jolt->setSpaceAngularVelocity(body.body, toFloat(ground.angularVelocity));
			}
			writeTrack(iScene, body.body, *body.track, body.plane, body.planeZ, toFloat(body.track->world.velocity));
		}
		// A body out of the solver or gone has no arc to keep.
		railsTracks = std::move(kept);
	}

	// A held body woken by a contact goes back to sleep.
	void holdBodies() const {
		for (const uint32_t body: heldBodies)
			if (jolt->isAwake(body))
				jolt->sleep(body);
	}

	uint64_t nextId = 1;
	std::unordered_map<uint64_t, uint32_t> bodies;
	std::unordered_map<entt::entity, uint64_t> tilemapBodies;
	// The sensor of each `Trigger` without a body of its own, and the world transform it was last placed at.
	std::unordered_map<entt::entity, std::pair<uint64_t, math::Transform>> triggerSensors;
	// UUIDs of the entities whose `Trigger` is a sensor: their contacts report no event.
	std::unordered_set<uint64_t> triggerOwners;
	std::vector<entt::entity> pendingBodies;
	std::unordered_map<uint32_t, core::UUID> bodyOwners;
	std::map<BodyContact, TrackedContact> contacts;
	std::multimap<uint32_t, BodyContact> dormantByBody;
	std::set<BodyContact> waking;
	std::map<std::pair<uint64_t, uint64_t>, uint32_t> touching;
	std::unordered_set<uint32_t> sensorBodies;
	std::unordered_set<uint64_t> sensorOwners;
	// Bodies in space (`SceneBody::Dimension::Space`), shifted in z too by a move of the world origin.
	std::unordered_set<uint32_t> spaceBodies;
	std::vector<PhysicCommand::CollisionEvent> collisionEvents;
	// A contact that began: its bodies by owner and collider of their assembly, where and how hard.
	struct FrameHit {
		core::UUID ownerA;
		core::UUID ownerB;
		std::optional<uint32_t> colliderA;
		std::optional<uint32_t> colliderB;
		math::vec3f point;
		math::vec3f normal;
		float speed;
		float impulse;
	};
	// Contacts begun by the steps since the last transform write.
	std::vector<FrameHit> pendingHits;
	// Contacts begun by the steps of the last frame.
	std::vector<FrameHit> frameHits;
	// Where an anchored body stands in the frame of its anchor.
	struct AnchorHold {
		core::UUID anchor{0};
		math::vec3d local{0.0, 0.0, 0.0};
		math::vec4f rotation{0.f, 0.f, 0.f, 1.f};
		scene::component::PlanetFrame frame;
		bool moving = false;
	};
	// The anchored bodies, by entity.
	std::unordered_map<entt::entity, AnchorHold> anchored;
	std::vector<entt::entity> pendingJoints;
	// Vehicles waiting for their body.
	std::vector<entt::entity> pendingVehicles;
	// Fluids of the step, reused from step to step.
	std::vector<FluidSource> fluidSources;
	// Built vehicles by id (driven in id order, deterministic).
	std::map<uint32_t, entt::entity> vehicles;
	// Characters waiting to be built.
	std::vector<entt::entity> pendingCharacters;
	// Built characters by id (walked in id order, deterministic).
	std::map<uint32_t, entt::entity> characters;
	size_t frameEventsStart = 0;
	// Gravity sources of the step, reused from step to step.
	std::vector<FieldSource> fieldSources;
	// Atmospheres of the step, reused from step to step.
	std::vector<AirSource> airSources;
	// Grounds of the gravity sources on a step on rails, in the order of the sources.
	std::vector<RailsGround> railsGrounds;
	// Arcs of the bodies on rails during a time warp, by Jolt body; cleared by a step in the solver.
	std::unordered_map<uint32_t, RailsTrack> railsTracks;
	// Bodies on rails joined by joints, by their heaviest body; cleared by a step in the solver.
	std::map<uint32_t, RailsGroup> railsGroups;
	// Arcs of the held bodies moved by `followRails`, by Jolt body; dropped when the body is simulated again.
	std::unordered_map<uint32_t, RailsTrack> heldTracks;
	// Bodies held out of the simulation (`PhysicCommand::setSimulated`).
	std::set<uint32_t> heldBodies;
	// The last step ran on rails.
	bool onRails = false;
	// Bodies at rest on a ground that moves, by Jolt body.
	std::map<uint32_t, GroundRest> rests;
	// Parts merged into each root body, in UUID order.
	std::map<entt::entity, std::vector<entt::entity>> partsOf;
	// Root body of each merged part.
	std::unordered_map<entt::entity, entt::entity> partRoot;
	// Relative speed of the air below which it has no direction, in metres per second.
	static constexpr double g_stillAir = 1e-3;
	// Shape and heat of the assemblies that need them, by root.
	std::map<entt::entity, AssemblyExposure> exposures;
	std::map<entt::entity, AssemblyHeat> heats;
	ExposureRaster exposureRaster;
	// Surfaces of the assembly being summed and the index of their part, reused from body to body.
	std::vector<AeroPart> aeroParts;
	std::vector<size_t> aeroIndices;
	std::vector<AeroLoad> aeroShares;
	// Assemblies whose loads are read, by root, and whether the contacts of some are kept.
	std::map<entt::entity, LoadWatch> loadWatches;
	bool loadsWatched = false;
	// Assembly being measured, reused from one to the next: index of each part (sorted), colliders, parts, supports.
	std::vector<std::pair<entt::entity, uint32_t>> loadIndices;
	std::vector<ColliderMass> loadColliders;
	std::vector<LoadNode> loadNodes;
	std::vector<LoadSupport> loadSupports;
	LoadSolver loadSolver;
	// Region: 0 for the primary world (the one the scene keeps), the id of the region for the others.
	uint32_t regionId = 0;
	// Region: world position of the origin of its Jolt world, fixed.
	math::vec3d regionOrigin{0.0, 0.0, 0.0};
	// Primary: the other worlds, by region id.
	std::map<uint32_t, shared<PhysicsWorld>> regions;
	// Primary: the region of each body that is not in the primary world.
	std::unordered_map<entt::entity, uint32_t> regionOf;
	// Primary: id of the next automatic region.
	uint32_t nextRegion = g_firstAutoRegion;
	// Mass set by `PhysicCommand::setPartMass`, in kilograms, for a part or a root.
	std::unordered_map<entt::entity, float> partMass;
	// Roots that lost a part inside a destruction signal, rebuilt before the next step.
	std::vector<entt::entity> reshapedRoots;
	// Built joints with a break threshold, by joint id (checked in id order, deterministic).
	std::map<uint32_t, entt::entity> breakableJoints;
	// Joints broken since the last `takeJointBreaks`.
	std::vector<PhysicCommand::JointBreak> jointBreaks;
	// Bodies frozen for a pose that is not finite since the last `takeInvalidBodies`, and those already logged.
	std::vector<core::UUID> invalidBodies;
	std::unordered_set<uint64_t> reportedInvalid;

	std::vector<SyncedBody> synced;
	std::unordered_map<uint64_t, size_t> syncedIndex;
	PhysicsSettings settings;
	uint32_t stepsSinceWrite = 0;
	uint32_t lastStepCount = 0;
	float alpha = 1.f;
	// Terrain patches of the planets, and the bodies asking for them in the current step.
	PlanetColliders planetColliders;
	std::vector<BodyProbe> planetProbes;
	// Primary: the trajectory predictions, cancelled with the world.
	TrajectoryQueue trajectories;
	// Declared before the Jolt world, which runs its jobs on it: destroyed after it.
	uniq<SolverTaskPool> taskPool;
	uniq<JoltWorld> jolt;
};

PhysicsWorld::~PhysicsWorld() = default;

namespace {

auto worldOf(const scene::Entity& iEntity) -> PhysicsWorld* {
	if (!iEntity)
		return nullptr;
	auto* const primary = iEntity.getScene()->getPhysicsWorld();
	return primary != nullptr ? primary->regionWorldOf(static_cast<entt::entity>(iEntity)) : nullptr;
}

auto runningWorld(const scene::Entity& iEntity, const char* iFunc) -> PhysicsWorld* {
	if (!iEntity) {
		logNullEntity(iFunc);
		return nullptr;
	}
	auto* const world = worldOf(iEntity);
	if (world == nullptr)
		logNotInitialized(iFunc);
	return world;
}

template<typename T>
void appendValue(std::vector<uint8_t>& ioBytes, const T iValue) {
	const auto bytes = std::bit_cast<std::array<uint8_t, sizeof(T)>>(iValue);
	ioBytes.insert(ioBytes.end(), bytes.begin(), bytes.end());
}

template<typename T>
auto readValue(const std::span<const uint8_t> iBytes, size_t& ioOffset) -> std::optional<T> {
	if (sizeof(T) > iBytes.size() - ioOffset)
		return std::nullopt;
	std::array<uint8_t, sizeof(T)> bytes{};
	std::ranges::copy(iBytes.subspan(ioOffset, sizeof(T)), bytes.begin());
	ioOffset += sizeof(T);
	return std::bit_cast<T>(bytes);
}

// The rests of `PhysicCommand::saveState`, none when the bytes stop before their end.
auto readRests(const std::span<const uint8_t> iState, size_t& ioOffset)
		-> std::optional<std::map<uint32_t, PhysicsWorld::GroundRest>> {
	std::map<uint32_t, PhysicsWorld::GroundRest> rests;
	const auto count = readValue<uint64_t>(iState, ioOffset);
	if (!count)
		return std::nullopt;
	for (uint64_t i = 0; i < *count; ++i) {
		const auto body = readValue<uint32_t>(iState, ioOffset);
		const auto steps = readValue<uint32_t>(iState, ioOffset);
		const auto flags = readValue<uint32_t>(iState, ioOffset);
		const auto ground = readValue<uint64_t>(iState, ioOffset);
		const auto local = readValue<std::array<double, 3>>(iState, ioOffset);
		const auto rotation = readValue<std::array<float, 4>>(iState, ioOffset);
		if (!body || !steps || !flags || !ground || !local || !rotation)
			return std::nullopt;
		rests[*body] = {.ground = core::UUID{*ground},
						.local = {(*local)[0], (*local)[1], (*local)[2]},
						.rotation = {(*rotation)[0], (*rotation)[1], (*rotation)[2], (*rotation)[3]},
						.steps = *steps,
						.frozen = (*flags & 1u) != 0,
						.asking = (*flags & 2u) != 0};
	}
	return rests;
}

// The entity has a 3D PhysicBody.
auto isInSpace(const scene::Entity& iEntity) -> bool {
	return iEntity && iEntity.hasComponent<scene::component::PhysicBody>() &&
		   iEntity.getComponent<scene::component::PhysicBody>().body.dimension == scene::SceneBody::Dimension::Space;
}

// The Jolt body of an entity's PhysicBody, when it is not static.
auto movingBody(const PhysicsWorld& iWorld, const scene::Entity& iEntity) -> std::optional<uint32_t> {
	if (!iEntity.hasComponent<scene::component::PhysicBody>())
		return std::nullopt;
	const auto& [body] = iEntity.getComponent<scene::component::PhysicBody>();
	if (body.type == scene::SceneBody::BodyType::Static)
		return std::nullopt;
	return iWorld.find(body.bodyId);
}

// The moving body whose motion an entity reads: its own, or its assembly's for a merged part.
auto readBody(const PhysicsWorld& iWorld, const scene::Entity& iEntity) -> std::optional<uint32_t> {
	const auto it = iWorld.partRoot.find(static_cast<entt::entity>(iEntity));
	if (it == iWorld.partRoot.end())
		return movingBody(iWorld, iEntity);
	return movingBody(iWorld, scene::Entity{it->second, iEntity.getScene()});
}

// Linear velocity of an entity's body; for a merged part, the velocity of its assembly at the part's place.
auto readVelocity(const PhysicsWorld& iWorld, const scene::Entity& iEntity) -> math::vec3f {
	const auto body = readBody(iWorld, iEntity);
	if (!body)
		return {0.f, 0.f, 0.f};
	if (!iWorld.partRoot.contains(static_cast<entt::entity>(iEntity)))
		return iWorld.jolt->getSpaceVelocity(*body);
	return iWorld.jolt->getPointVelocity(*body, iWorld.regionTransform(*iEntity.getScene(), iEntity).translation());
}

}// namespace

void PhysicCommand::init(scene::Scene& ioScene) {
	if (isInitialized(ioScene))
		destroy(ioScene);
	if (isCpuUnsupported()) {
		OWL_CORE_WARN("Physics: Jolt is built with SSE4.2, which this CPU lacks; physics disabled.")
		return;
	}
	const auto world = mkShared<PhysicsWorld>();
	ioScene.m_physicsWorld = world;
	world->settings = ioScene.getPhysicsSettings().clamped();
	uint32_t dynamicBodies = 0;
	for (const auto [e, body]: ioScene.view<scene::component::PhysicBody>().each())
		if (body.body.type == scene::SceneBody::BodyType::Dynamic)
			++dynamicBodies;
	if (const uint32_t workers = world->settings.getEffectiveWorkerCount(dynamicBodies); workers > 1) {
		// The workers of the task scheduler when the scene has one: one thread pool for the whole engine.
		if (auto* scheduler = ioScene.getTaskScheduler(); scheduler != nullptr)
			world->taskPool = mkUniq<SolverTaskPool>(scheduler->getImplementation().executor, workers);
		else
			world->taskPool = mkUniq<SolverTaskPool>(workers);
	}
	world->jolt = mkUniq<JoltWorld>(world->taskPool.get());
	world->jolt->setGravity(world->settings.gravity);
	world->jolt->setSolverIterations(world->settings.velocitySteps, world->settings.positionSteps);
	OWL_CORE_DEBUG("Physics: World created ({} workers).", getWorkerCount(ioScene))

	const auto& registry = scene::RegistryAccess::get(ioScene);
	const bool regional = world->settings.regionRadius > 0.0 ||
						  !registry.view<scene::component::PhysicsRegion>().empty() ||
						  !registry.view<scene::component::Subspace>().empty();
	if (!regional) {
		for (const auto e: ioScene.view<scene::component::PhysicBody, scene::component::Transform>())
			world->createPhysicBody(ioScene, e);
	} else {
		for (const bool parts: {false, true})
			for (const auto e: ioScene.view<scene::component::PhysicBody, scene::component::Transform>())
				if (registry.get<scene::component::PhysicBody>(e).body.part == parts)
					world->routeFor(ioScene, e).createPhysicBody(ioScene, e);
	}
	for (const auto e: ioScene.view<scene::component::Tilemap, scene::component::Transform>())
		world->createTilemapBody(ioScene, e);
	world->createTriggerSensors(ioScene);
	for (const auto view = ioScene.view<scene::component::RaycastDoor, scene::component::Transform>();
		 const auto e: view) {
		const scene::Entity entity{e, &ioScene};
		if (entity.hasComponent<scene::component::PhysicBody>())
			continue;// designer-managed body, leave it alone
		auto& door = view.get<scene::component::RaycastDoor>(e);
		using OD = scene::component::RaycastDoor::OpeningDirection;
		const bool slideAlongY = (door.openingDirection == OD::North || door.openingDirection == OD::South);
		constexpr float kPlateHalfThickness = 0.05f;// matches the renderer's lateral bias
		const math::vec2f half{slideAlongY ? kPlateHalfThickness : 0.5f, slideAlongY ? 0.5f : kPlateHalfThickness};
		// A door loaded open (a save) gets its plate where it slid to.
		math::Transform plate = ioScene.getWorldTransform(entity);
		const math::vec2 axis = door.getSlideAxis();
		plate.translation().x() += axis.x() * door.currentOffset;
		plate.translation().y() += axis.y() * door.currentOffset;
		door.bodyId = world->create(PhysicsWorld::movedBlock(plate, half), entity);
	}
	for (const auto view = ioScene.view<scene::component::RaycastPushWall, scene::component::Transform>();
		 const auto e: view) {
		const scene::Entity entity{e, &ioScene};
		if (entity.hasComponent<scene::component::PhysicBody>())
			continue;
		// Pushwall footprint: full 1×1 block — same as the rendered cube.
		view.get<scene::component::RaycastPushWall>(e).bodyId =
				world->create(PhysicsWorld::movedBlock(ioScene.getWorldTransform(entity), {0.5f, 0.5f}), entity);
	}
	for (const auto e: ioScene.view<scene::component::PhysicJoint>()) world->pendingJoints.push_back(e);
	world->createPendingJoints(ioScene);
	for (const auto e: ioScene.view<scene::component::WheeledVehicle>()) world->pendingVehicles.push_back(e);
	world->createPendingVehicles(ioScene);
	for (const auto [e, character]: ioScene.view<scene::component::CharacterController>().each()) {
		character.m_characterId = 0;
		world->pendingCharacters.push_back(e);
	}
	world->createPendingCharacters(ioScene);
	// No step yet: the planets are read where they stand.
	world->planetColliders.trackPlanets(ioScene, *world, ioScene.getSimulationClock().getStepSeconds(), true);
	// Bodies follow their components from now on: added ones are created, removed ones destroyed.
	world->connect(scene::RegistryAccess::get(ioScene));
}

void PhysicCommand::destroy(scene::Scene& ioScene) {
	const auto world = std::exchange(ioScene.m_physicsWorld, nullptr);
	if (!world)
		return;
	world->disconnect(scene::RegistryAccess::get(ioScene));
	for (const auto& region: world->regions | std::views::values) {
		region->jolt.reset();
		region->bodies.clear();
	}
	world->regions.clear();
	world->jolt.reset();
	world->bodies.clear();
}

auto PhysicCommand::isInitialized(const scene::Scene& iScene) -> bool { return iScene.getPhysicsWorld() != nullptr; }

namespace {

// One step of a world: the primary one, or a region.
void stepWorld(scene::Scene& ioScene, PhysicsWorld& impl, const double iRailsFactor) {
	if (impl.regionId == 0)
		impl.placeTriggerSensors(ioScene);
	impl.holdBodies();
	if (impl.settings.interpolate)
		impl.capturePrevious();
	const double stepSeconds = ioScene.getSimulationClock().getStepSeconds();
	impl.onRails = iRailsFactor > 1.0;
	if (impl.onRails)
		impl.gatherRailsGroups(ioScene);
	impl.rideGround(ioScene, stepSeconds, impl.onRails);
	impl.streamPlanetPatches(ioScene, stepSeconds, impl.onRails);
	impl.followAnchors(ioScene, stepSeconds, impl.onRails);
	impl.stepHeat(ioScene, stepSeconds * std::max(iRailsFactor, 1.0));
	if (impl.onRails) {
		impl.railsStep(ioScene, stepSeconds * iRailsFactor);
		for (auto& watch: impl.loadWatches | std::views::values) watch.pushes.clear();
	} else {
		impl.railsTracks.clear();
		impl.railsGroups.clear();
		impl.applyGravityFields(ioScene);
		impl.applyDrag(ioScene, stepSeconds);
		impl.applyAirSurfaces(ioScene, stepSeconds);
		impl.applyFluids(ioScene, stepSeconds);
		impl.driveVehicles(ioScene);
		impl.beginLoads(ioScene);
		impl.jolt->step(static_cast<float>(stepSeconds), impl.settings.solverSubSteps);
		impl.endLoads(ioScene, stepSeconds);
		impl.stepCharacters(ioScene, static_cast<float>(stepSeconds));
		impl.readVehicles(ioScene);
		impl.collectContactEvents();
		if (!impl.breakableJoints.empty())
			impl.breakOverloadedJoints(ioScene, static_cast<float>(stepSeconds) /
														static_cast<float>(std::max(impl.settings.solverSubSteps, 1u)));
		impl.judgeRests(ioScene, stepSeconds);
	}
	if (!impl.captureCurrent())
		impl.freezeInvalidBodies(ioScene);
	++impl.stepsSinceWrite;
}

}// namespace

void PhysicCommand::step(scene::Scene& ioScene) {
	OWL_PROFILE_FUNCTION()

	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr) {
		logNotInitialized("step");
		return;
	}
	world->createPendingBodies(ioScene);
	world->migrateBodies(ioScene);
	stepWorld(ioScene, *world, ioScene.getRailsFactor());
	for (const auto& [id, region]: world->regions)
		if (id < PhysicsWorld::g_firstSubspaceRegion)
			stepWorld(ioScene, *region, ioScene.getRailsFactor());
	world->dropEmptyRegions();
}

void PhysicCommand::stepSubspace(scene::Scene& ioScene, const uint32_t iSubspace) {
	OWL_PROFILE_FUNCTION()

	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr) {
		logNotInitialized("stepSubspace");
		return;
	}
	world->createPendingBodies(ioScene);
	world->migrateBodies(ioScene);
	if (const auto region = world->regions.find(PhysicsWorld::g_firstSubspaceRegion + iSubspace);
		region != world->regions.end()) {
		stepWorld(ioScene, *region->second, ioScene.getSubspaceRailsFactor(iSubspace));
		region->second->lastStepCount = std::exchange(region->second->stepsSinceWrite, 0);
		region->second->writeRegionTransforms(ioScene, 1.f);
		ioScene.syncWorldPositions();
	}
	world->dropEmptyRegions();
}

void PhysicCommand::writeFrameTransforms(scene::Scene& ioScene) {
	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr) {
		logNotInitialized("writeFrameTransforms");
		return;
	}
	auto& impl = *world;
	impl.lastStepCount = std::exchange(impl.stepsSinceWrite, 0);
	impl.frameHits = std::exchange(impl.pendingHits, {});
	// On rails a tick spans seconds of warped time: a blended pose would lag far behind the moved sources.
	impl.alpha = impl.settings.interpolate && !impl.onRails ? ioScene.getSimulationClock().getAlpha() : 1.f;
	if (impl.lastStepCount > 0 || impl.settings.interpolate)
		impl.writeTransforms(ioScene, impl.alpha);
	if (impl.regions.empty())
		return;
	for (const auto& [id, region]: impl.regions) {
		if (id >= PhysicsWorld::g_firstSubspaceRegion)
			continue;
		region->lastStepCount = std::exchange(region->stepsSinceWrite, 0);
		region->frameHits = std::exchange(region->pendingHits, {});
		region->alpha = impl.alpha;
		if (region->lastStepCount > 0 || region->settings.interpolate)
			region->writeRegionTransforms(ioScene, region->alpha);
	}
	ioScene.syncWorldPositions();
}

void PhysicCommand::frame(scene::Scene& ioScene, const core::Timestep& iTimestep) {
	OWL_PROFILE_FUNCTION()

	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr) {
		logNotInitialized("frame");
		return;
	}
	world->createPendingBodies(ioScene);
	world->frameEventsStart = world->collisionEvents.size();
	const uint32_t steps = ioScene.getSimulationClock().advance(iTimestep);
	for (uint32_t i = 0; i < steps; ++i) step(ioScene);
	writeFrameTransforms(ioScene);
}

auto PhysicCommand::getSettings(const scene::Scene& iScene) -> PhysicsSettings {
	const auto* const world = iScene.getPhysicsWorld();
	return world != nullptr ? world->settings : PhysicsSettings{};
}

auto PhysicCommand::getWorkerCount(const scene::Scene& iScene) -> uint32_t {
	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr)
		return 0;
	return world->taskPool != nullptr ? world->taskPool->getWorkerCount() : 1;
}

auto PhysicCommand::getLastFrameStepCount(const scene::Scene& iScene) -> uint32_t {
	const auto* const world = iScene.getPhysicsWorld();
	return world != nullptr ? world->lastStepCount : 0;
}

auto PhysicCommand::getInterpolationAlpha(const scene::Scene& iScene) -> float {
	const auto* const world = iScene.getPhysicsWorld();
	return world != nullptr ? world->alpha : 1.f;
}

void PhysicCommand::syncSimulatedTransforms(scene::Scene& ioScene) {
	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr)
		return;
	world->writeTransforms(ioScene, 1.f);
	if (world->regions.empty())
		return;
	for (const auto& [id, region]: world->regions)
		if (id < PhysicsWorld::g_firstSubspaceRegion)
			region->writeRegionTransforms(ioScene, 1.f);
	ioScene.syncWorldPositions();
}

void PhysicCommand::shiftOrigin(scene::Scene& ioScene, const math::vec3f& iShift) {
	OWL_PROFILE_FUNCTION()

	if (auto* const world = ioScene.getPhysicsWorld(); world != nullptr)
		world->shiftOrigin(iShift);
}

namespace {

// The entity a collider of an assembly stands for: the root for its own collider, else the part.
auto colliderEntity(const scene::Scene& iScene, const PhysicsWorld& iWorld, const core::UUID iOwner,
					const std::optional<uint32_t> iCollider) -> scene::Entity {
	const scene::Entity owner = iScene.findEntityByUUID(iOwner);
	if (!owner || !iCollider || *iCollider == 0)
		return owner;
	const auto parts = iWorld.partsOf.find(static_cast<entt::entity>(owner));
	if (parts == iWorld.partsOf.end() || *iCollider > parts->second.size())
		return owner;
	return {parts->second[*iCollider - 1], const_cast<scene::Scene*>(&iScene)};
}

}// namespace

auto PhysicCommand::getContacts(const scene::Scene& iScene, const scene::Entity& iEntity) -> std::vector<Contact> {
	const auto* world = iScene.getPhysicsWorld();
	if (world == nullptr || !iEntity)
		return {};
	std::vector<Contact> contacts;
	const auto collect = [&](const PhysicsWorld& iWorld) -> void {
		for (const auto& hit: iWorld.frameHits) {
			const auto partA = colliderEntity(iScene, iWorld, hit.ownerA, hit.colliderA);
			const auto partB = colliderEntity(iScene, iWorld, hit.ownerB, hit.colliderB);
			const bool first = iEntity.getUUID() == hit.ownerA || (partA && partA.getUUID() == iEntity.getUUID());
			const bool second = iEntity.getUUID() == hit.ownerB || (partB && partB.getUUID() == iEntity.getUUID());
			if (!first && !second)
				continue;
			const bool flip = !first;
			contacts.push_back({.part = flip ? partB : partA,
								.other = flip ? partA : partB,
								.point = hit.point,
								.normal = flip ? hit.normal * -1.f : hit.normal,
								.speed = hit.speed,
								.impulse = hit.impulse});
		}
	};
	collect(*world);
	for (const auto& region: world->regions | std::views::values) collect(*region);
	return contacts;
}

auto PhysicCommand::takeCollisionEvents(scene::Scene& ioScene) -> std::vector<CollisionEvent> {
	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr)
		return {};
	world->frameEventsStart = 0;
	auto events = std::exchange(world->collisionEvents, {});
	for (const auto& region: world->regions | std::views::values) {
		region->frameEventsStart = 0;
		const auto more = std::exchange(region->collisionEvents, {});
		events.insert(events.end(), more.begin(), more.end());
	}
	return events;
}

auto PhysicCommand::saveState(const scene::Scene& iScene) -> std::vector<uint8_t> {
	OWL_PROFILE_FUNCTION()

	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr)
		return {};
	const auto simulation = world->jolt->saveState();
	std::vector<uint8_t> state;
	appendValue(state, static_cast<uint64_t>(simulation.size()));
	state.insert(state.end(), simulation.begin(), simulation.end());
	appendValue(state, static_cast<uint64_t>(world->contacts.size()));
	for (const auto& [contact, tracked]: world->contacts) {
		for (const uint32_t value: {contact.bodyA, contact.shapeA, contact.bodyB, contact.shapeB, tracked.awakeSteps,
									tracked.dormant ? 1u : 0u})
			appendValue(state, value);
		appendValue(state, static_cast<uint64_t>(tracked.pair.first));
		appendValue(state, static_cast<uint64_t>(tracked.pair.second));
	}
	appendValue(state, static_cast<uint64_t>(world->rests.size()));
	for (const auto& [body, rest]: world->rests) {
		appendValue(state, body);
		appendValue(state, rest.steps);
		appendValue(state, (rest.frozen ? 1u : 0u) | (rest.asking ? 2u : 0u));
		appendValue(state, static_cast<uint64_t>(rest.ground));
		for (const double value: {rest.local.x(), rest.local.y(), rest.local.z()}) appendValue(state, value);
		for (const float value: {rest.rotation.x(), rest.rotation.y(), rest.rotation.z(), rest.rotation.w()})
			appendValue(state, value);
	}
	return state;
}

auto PhysicCommand::restoreState(scene::Scene& ioScene, const std::span<const uint8_t> iState) -> bool {
	OWL_PROFILE_FUNCTION()

	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr) {
		logNotInitialized("restoreState");
		return false;
	}
	size_t offset = 0;
	const auto simulationSize = readValue<uint64_t>(iState, offset);
	if (!simulationSize || *simulationSize > iState.size() - offset) {
		OWL_CORE_WARN("Physics: State of {} bytes is truncated, not restored.", iState.size())
		return false;
	}
	const auto simulation = iState.subspan(offset, static_cast<size_t>(*simulationSize));
	offset += simulation.size();
	std::map<BodyContact, PhysicsWorld::TrackedContact> contacts;
	const auto contactCount = readValue<uint64_t>(iState, offset);
	for (uint64_t i = 0; contactCount && i < *contactCount; ++i) {
		std::array<uint32_t, 6> values{};
		bool complete = true;
		for (auto& value: values) {
			const auto read = readValue<uint32_t>(iState, offset);
			complete = complete && read.has_value();
			value = read.value_or(0);
		}
		const auto first = readValue<uint64_t>(iState, offset);
		const auto second = readValue<uint64_t>(iState, offset);
		if (!complete || !first || !second) {
			OWL_CORE_WARN("Physics: State of {} bytes is truncated, not restored.", iState.size())
			return false;
		}
		contacts[{.bodyA = values[0], .shapeA = values[1], .bodyB = values[2], .shapeB = values[3]}] = {
				.pair = {core::UUID{*first}, core::UUID{*second}},
				.dormant = values[5] != 0,
				.awakeSteps = values[4]};
	}
	const auto rests = readRests(iState, offset);
	if (!contactCount || !rests || offset != iState.size()) {
		OWL_CORE_WARN("Physics: State of {} bytes is malformed, not restored.", iState.size())
		return false;
	}
	// The state of Jolt does not say which bodies are out of the solver.
	for (const auto& [body, rest]: world->rests)
		if (rest.frozen)
			world->jolt->unfreeze(body);
	world->rests = *rests;
	for (const auto& [body, rest]: world->rests)
		if (rest.frozen)
			world->jolt->freeze(body);
	if (!world->jolt->restoreState(simulation)) {
		OWL_CORE_WARN("Physics: State saved with other bodies than the world holds, not restored.")
		return false;
	}
	std::ignore = world->jolt->takeActivatedBodies();
	world->touching.clear();
	world->dormantByBody.clear();
	world->waking.clear();
	for (const auto& [contact, tracked]: contacts) {
		++world->touching[PhysicsWorld::ordered(tracked.pair)];
		if (!tracked.dormant)
			continue;
		world->linkDormant(contact);
		if (tracked.awakeSteps > 0)
			world->waking.insert(contact);
	}
	world->contacts = std::move(contacts);
	world->collisionEvents.clear();
	world->frameEventsStart = 0;
	world->captureCurrent();
	world->capturePrevious();
	return true;
}

void PhysicCommand::destroyBody(const scene::Entity& iEntity) {
	auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return;
	auto& registry = scene::RegistryAccess::get(*iEntity.getScene());
	const auto handle = static_cast<entt::entity>(iEntity);
	if (iEntity.hasComponent<scene::component::PhysicBody>())
		world->onPhysicBodyRemoved(registry, handle);
	if (iEntity.hasComponent<scene::component::Tilemap>())
		world->onTilemapRemoved(registry, handle);
	if (iEntity.hasComponent<scene::component::RaycastDoor>())
		world->onDoorRemoved(registry, handle);
	if (iEntity.hasComponent<scene::component::RaycastPushWall>())
		world->onPushWallRemoved(registry, handle);
	world->forgetContacts(iEntity.getUUID(), world->sensorOwners.contains(static_cast<uint64_t>(iEntity.getUUID())));
}

void PhysicCommand::rebuildTilemapBody(const scene::Entity& iEntity) {
	auto* const world = worldOf(iEntity);
	if (world == nullptr || !iEntity.hasComponent<scene::component::Tilemap>())
		return;
	const auto handle = static_cast<entt::entity>(iEntity);
	world->onTilemapRemoved(scene::RegistryAccess::get(*iEntity.getScene()), handle);
	world->createTilemapBody(*iEntity.getScene(), handle);
}

void PhysicCommand::rebuildCollider(const scene::Entity& iEntity) {
	auto* const world = worldOf(iEntity);
	if (world == nullptr || !iEntity.hasComponent<scene::component::PhysicBody>())
		return;
	auto& scene = *iEntity.getScene();
	const auto handle = static_cast<entt::entity>(iEntity);
	const auto owner = world->partRoot.contains(handle) ? world->partRoot.at(handle) : handle;
	if (!world->find(scene::RegistryAccess::get(scene).get<scene::component::PhysicBody>(owner).body.bodyId))
		return;
	world->rebuildAssembly(scene, owner);
}

void PhysicCommand::impulse(const scene::Entity& iEntity, const math::vec2f& iImpulse) {
	auto* const world = runningWorld(iEntity, "impulse");
	if (world == nullptr)
		return;
	if (const auto body = movingBody(*world, iEntity); body) {
		world->disturb(*body);
		world->jolt->addImpulse(*body, iImpulse);
	}
}

auto PhysicCommand::getVelocity(const scene::Entity& iEntity) -> math::vec2f {
	const auto* const world = runningWorld(iEntity, "getVelocity");
	if (world == nullptr)
		return {0.0f, 0.0f};
	if (!world->partRoot.contains(static_cast<entt::entity>(iEntity))) {
		const auto body = movingBody(*world, iEntity);
		return body ? world->jolt->getLinearVelocity(*body) : math::vec2f{0.0f, 0.0f};
	}
	const auto velocity = readVelocity(*world, iEntity);
	return {velocity.x(), velocity.y()};
}

void PhysicCommand::setTransform(const scene::Entity& iEntity, const math::vec2f& iPosition, const float iRotation) {
	auto* const world = runningWorld(iEntity, "setTransform");
	if (world == nullptr)
		return;
	const BodyPose pose{.position = iPosition, .angle = iRotation};
	// Explicit `PhysicBody` takes priority — that's the designer-authored body.
	if (iEntity.hasComponent<scene::component::PhysicBody>()) {
		auto& [body] = iEntity.getComponent<scene::component::PhysicBody>();
		if (const auto handle = world->find(body.bodyId); handle) {
			world->disturb(*handle);
			if (body.dimension == scene::SceneBody::Dimension::Space) {
				auto spacePose = world->jolt->getSpacePose(*handle);
				auto euler = JoltWorld::toEuler(spacePose.rotation);
				euler.z() = iRotation;
				spacePose.position = {iPosition.x(), iPosition.y(), spacePose.position.z()};
				spacePose.rotation = JoltWorld::toRotation(euler);
				world->jolt->setSpacePose(*handle, spacePose);
			} else
				world->jolt->setPose(*handle, pose);
			world->snapBody(body.bodyId);
		}
		return;
	}
	// Otherwise fall back to the auto-created kinematic body for raycast doors / pushwalls.
	uint64_t bodyId = 0;
	if (iEntity.hasComponent<scene::component::RaycastDoor>())
		bodyId = iEntity.getComponent<scene::component::RaycastDoor>().bodyId;
	else if (iEntity.hasComponent<scene::component::RaycastPushWall>())
		bodyId = iEntity.getComponent<scene::component::RaycastPushWall>().bodyId;
	if (const auto handle = world->find(bodyId); handle)
		world->jolt->setPose(*handle, pose);
}

void PhysicCommand::setVelocity(const scene::Entity& iEntity, const math::vec2f& iVelocity) {
	auto* const world = runningWorld(iEntity, "setVelocity");
	if (world == nullptr)
		return;
	const auto body = movingBody(*world, iEntity);
	if (!body)
		return;
	world->disturb(*body);
	if (isInSpace(iEntity))
		world->jolt->setSpaceVelocity(*body, {iVelocity.x(), iVelocity.y(), world->jolt->getSpaceVelocity(*body).z()});
	else
		world->jolt->setLinearVelocity(*body, iVelocity);
}

void PhysicCommand::impulse3D(const scene::Entity& iEntity, const math::vec3f& iImpulse) {
	auto* const world = runningWorld(iEntity, "impulse3D");
	if (world == nullptr)
		return;
	if (const auto body = movingBody(*world, iEntity); body) {
		world->disturb(*body);
		world->jolt->addSpaceImpulse(*body,
									 isInSpace(iEntity) ? iImpulse : math::vec3f{iImpulse.x(), iImpulse.y(), 0.f});
	}
}

auto PhysicCommand::getVelocity3D(const scene::Entity& iEntity) -> math::vec3f {
	const auto* const world = runningWorld(iEntity, "getVelocity3D");
	if (world == nullptr)
		return {0.f, 0.f, 0.f};
	return readVelocity(*world, iEntity);
}

void PhysicCommand::setVelocity3D(const scene::Entity& iEntity, const math::vec3f& iVelocity) {
	auto* const world = runningWorld(iEntity, "setVelocity3D");
	if (world == nullptr)
		return;
	if (const auto body = movingBody(*world, iEntity); body) {
		world->disturb(*body);
		world->jolt->setSpaceVelocity(*body,
									  isInSpace(iEntity) ? iVelocity : math::vec3f{iVelocity.x(), iVelocity.y(), 0.f});
	}
}

auto PhysicCommand::getAngularVelocity3D(const scene::Entity& iEntity) -> math::vec3f {
	const auto* const world = runningWorld(iEntity, "getAngularVelocity3D");
	if (world == nullptr)
		return {0.f, 0.f, 0.f};
	const auto body = readBody(*world, iEntity);
	if (!body)
		return {0.f, 0.f, 0.f};
	const auto velocity = world->jolt->getSpaceAngularVelocity(*body);
	return isInSpace(iEntity) ? velocity : math::vec3f{0.f, 0.f, velocity.z()};
}

void PhysicCommand::setAngularVelocity3D(const scene::Entity& iEntity, const math::vec3f& iVelocity) {
	auto* const world = runningWorld(iEntity, "setAngularVelocity3D");
	if (world == nullptr)
		return;
	if (const auto body = movingBody(*world, iEntity); body) {
		world->disturb(*body);
		world->jolt->setSpaceAngularVelocity(*body,
											 isInSpace(iEntity) ? iVelocity : math::vec3f{0.f, 0.f, iVelocity.z()});
	}
}

void PhysicCommand::setTransform3D(const scene::Entity& iEntity, const math::vec3f& iPosition,
								   const math::vec3f& iRotation) {
	if (!isInSpace(iEntity)) {
		setTransform(iEntity, {iPosition.x(), iPosition.y()}, iRotation.z());
		return;
	}
	auto* const world = runningWorld(iEntity, "setTransform3D");
	if (world == nullptr)
		return;
	const auto& [body] = iEntity.getComponent<scene::component::PhysicBody>();
	if (const auto handle = world->find(body.bodyId); handle) {
		world->disturb(*handle);
		world->jolt->setSpacePose(*handle, {.position = iPosition + world->sceneOffset(*iEntity.getScene()),
											.rotation = JoltWorld::toRotation(iRotation)});
		world->snapBody(body.bodyId);
	}
}

auto PhysicCommand::setIslandTransform(const scene::Entity& iEntity, const math::vec3f& iPosition,
									   const math::vec3f& iRotation, const math::vec3f& iVelocity) -> size_t {
	auto* const world = runningWorld(iEntity, "setIslandTransform");
	if (world == nullptr || !isInSpace(iEntity))
		return 0;
	auto& scene = *iEntity.getScene();
	const auto& registry = scene::RegistryAccess::get(scene);
	// The entity owning the body an entity moves: its assembly root, its joint owner, itself.
	const auto ownerOf = [&](const entt::entity iMember) -> std::optional<entt::entity> {
		const auto owner = PhysicsWorld::jointOwnerOf(scene, iMember);
		if (!owner)
			return std::nullopt;
		if (const auto root = world->partRoot.find(*owner); root != world->partRoot.end())
			return root->second;
		return owner;
	};
	const auto start = ownerOf(static_cast<entt::entity>(iEntity));
	if (!start)
		return 0;
	std::multimap<entt::entity, entt::entity> links;
	for (const auto [handle, joint]: registry.view<scene::component::PhysicJoint>().each()) {
		if (joint.joint.connected == core::UUID{0})
			continue;
		const scene::Entity other = scene.findEntityByUUID(joint.joint.connected);
		const auto first = ownerOf(handle);
		const auto second = other ? ownerOf(static_cast<entt::entity>(other)) : std::nullopt;
		if (!first || !second || *first == *second)
			continue;
		links.emplace(*first, *second);
		links.emplace(*second, *first);
	}
	std::vector<entt::entity> group{*start};
	for (size_t next = 0; next < group.size(); ++next) {
		const auto [first, last] = links.equal_range(group[next]);
		for (auto it = first; it != last; ++it)
			if (!std::ranges::contains(group, it->second))
				group.push_back(it->second);
	}
	const auto startBody = world->bodyOf(scene, *start);
	if (!startBody)
		return 0;
	const SpacePose from = world->jolt->getSpacePose(*startBody);
	const math::vec3f to = iPosition + world->sceneOffset(scene);
	const math::vec4f target = JoltWorld::toRotation(iRotation);
	const math::vec4f turn = PhysicsWorld::multiply(target, conjugate(from.rotation));
	size_t moved = 0;
	for (const auto member: group) {
		const auto body = world->bodyOf(scene, member);
		if (!body)
			continue;
		world->disturb(*body);
		const SpacePose pose = world->jolt->getSpacePose(*body);
		world->jolt->setSpacePose(*body, {.position = to + rotate(turn, pose.position - from.position),
										  .rotation = PhysicsWorld::multiply(turn, pose.rotation)});
		world->jolt->setSpaceVelocity(*body, iVelocity);
		world->jolt->setSpaceAngularVelocity(*body, rotate(turn, world->jolt->getSpaceAngularVelocity(*body)));
		world->snapBody(registry.get<scene::component::PhysicBody>(member).body.bodyId);
		++moved;
	}
	return moved;
}

void PhysicCommand::setGravityScale(const scene::Entity& iEntity, const float iScale) {
	auto* const world = runningWorld(iEntity, "setGravityScale");
	if (world == nullptr || !iEntity.hasComponent<scene::component::PhysicBody>())
		return;
	if (iEntity.getComponent<scene::component::PhysicBody>().body.type != scene::SceneBody::BodyType::Dynamic)
		return;
	if (const auto body = movingBody(*world, iEntity); body) {
		world->disturb(*body);
		world->jolt->setGravityFactor(*body, iScale);
	}
}

auto PhysicCommand::getSnapshot(const scene::Entity& iEntity) -> PhysicsSnapshot {
	PhysicsSnapshot snapshot;
	const auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return snapshot;
	const auto body = movingBody(*world, iEntity);
	if (!body)
		return snapshot;
	snapshot.linearVelocity = world->jolt->getSpaceVelocity(*body);
	snapshot.angularVelocity = world->jolt->getSpaceAngularVelocity(*body);
	snapshot.awake = world->jolt->isAwake(*body);
	return snapshot;
}

void PhysicCommand::applySnapshot(const scene::Entity& iEntity, const PhysicsSnapshot& iSnapshot) {
	auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return;
	const auto body = movingBody(*world, iEntity);
	if (!body)
		return;
	world->disturb(*body);
	world->jolt->setSpaceVelocity(*body, iSnapshot.linearVelocity);
	world->jolt->setSpaceAngularVelocity(*body, iSnapshot.angularVelocity);
	if (iSnapshot.awake)
		world->jolt->wake(*body);
}


auto PhysicCommand::getGravityAt(const scene::Scene& iScene, const math::vec3f& iPoint) -> math::vec3f {
	std::vector<FieldSource> sources;
	gatherFieldSources(iScene, {}, sources);
	const auto settings = iScene.getPhysicsSettings().clamped();
	return settings.gravity + fieldAcceleration(sources, PhysicsWorld::toWorldPoint(iScene, iPoint), core::UUID{0},
												settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched);
}

auto PhysicCommand::predictTrajectory(const scene::Entity& iEntity, const uint32_t iSteps) -> std::vector<math::vec3f> {
	if (!iEntity || !iEntity.hasComponent<scene::component::PhysicBody>())
		return {};
	const auto& sbody = iEntity.getComponent<scene::component::PhysicBody>().body;
	if (sbody.type != scene::SceneBody::BodyType::Dynamic)
		return {};
	const auto& scene = *iEntity.getScene();
	const auto* world = scene.getPhysicsWorld();
	const auto body = world != nullptr ? world->find(sbody.bodyId) : std::nullopt;
	std::vector<FieldSource> sources;
	if (world != nullptr)
		gatherFieldSources(
				scene,
				[world, &scene](const core::UUID iOwner) -> math::vec3f { return world->velocityOf(scene, iOwner); },
				sources);
	else
		gatherFieldSources(scene, {}, sources);
	const auto settings = world != nullptr ? world->settings : scene.getPhysicsSettings().clamped();
	const PathSettings path{.worldGravity = settings.gravity,
							.gravityScale = body ? world->jolt->getGravityFactor(*body) : sbody.gravityScale,
							.fields = sbody.gravityFields,
							.plane = sbody.dimension == scene::SceneBody::Dimension::Plane,
							.stepSeconds = static_cast<float>(scene.getSimulationClock().getStepSeconds()),
							.subSteps = settings.solverSubSteps,
							.patched = settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched,
							.self = iEntity.getUUID(),
							.origin = scene.getWorldOrigin()};
	const math::vec3f position =
			body ? world->jolt->getSpacePose(*body).position : scene.getWorldTransform(iEntity).translation();
	const math::vec3f velocity = body ? world->jolt->getSpaceVelocity(*body) : math::vec3f{0.f, 0.f, 0.f};
	return predictPath(sources, path, position, velocity, std::min(iSteps, maxPredictionSteps));
}

auto PhysicCommand::requestTrajectory(scene::Scene& ioScene, const scene::Entity& iEntity,
									  const TrajectorySettings& iSettings) -> uint64_t {
	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr) {
		logNotInitialized("requestTrajectory");
		return 0;
	}
	if (!iEntity && !iSettings.start) {
		OWL_CORE_WARN("Physics: Trajectory refused, neither an entity nor a start is given.")
		return 0;
	}
	std::vector<FieldSource> sources;
	gatherFieldSources(
			ioScene,
			[world, &ioScene](const core::UUID iOwner) -> math::vec3f { return world->velocityOf(ioScene, iOwner); },
			sources);
	auto snapshot = captureTrajectory(ioScene, std::move(sources), iSettings);
	if (!snapshot)
		return 0;
	snapshot->worldGravity = PhysicsWorld::toDouble(world->settings.gravity);
	snapshot->patched = world->settings.gravityModel == scene::PhysicsSettings::GravityModel::Patched;
	if (iEntity) {
		snapshot->self = iEntity.getUUID();
		snapshot->start.position = ioScene.getEntityWorldPosition(iEntity);
		if (iEntity.hasComponent<scene::component::Orbit>())
			snapshot->start.velocity = iEntity.getComponent<scene::component::Orbit>().m_velocity;
		if (iEntity.hasComponent<scene::component::PhysicBody>()) {
			const auto& sbody = iEntity.getComponent<scene::component::PhysicBody>().body;
			snapshot->fields = sbody.gravityFields;
			snapshot->plane = sbody.dimension == scene::SceneBody::Dimension::Plane;
			snapshot->gravityScale = static_cast<double>(sbody.gravityScale);
			snapshot->dragArea = static_cast<double>(sbody.dragArea);
		}
		if (const auto* const own = worldOf(iEntity); own != nullptr) {
			if (const auto body = readBody(*own, iEntity); body) {
				snapshot->start = own->exactState(ioScene, *body);
				snapshot->mass = static_cast<double>(own->jolt->getMass(*body));
				snapshot->gravityScale = static_cast<double>(own->jolt->getGravityFactor(*body));
			}
		}
	}
	if (iSettings.start)
		snapshot->start = *iSettings.start;
	if (iSettings.mass > 0.0)
		snapshot->mass = iSettings.mass;
	if (iSettings.dragArea)
		snapshot->dragArea = *iSettings.dragArea;
	return world->trajectories.push(std::move(*snapshot), ioScene.getTaskScheduler());
}

auto PhysicCommand::takeTrajectory(scene::Scene& ioScene, const uint64_t iRequest, Trajectory& oTrajectory)
		-> TrajectoryStatus {
	auto* const world = ioScene.getPhysicsWorld();
	return world != nullptr ? world->trajectories.take(iRequest, oTrajectory) : TrajectoryStatus::Unknown;
}

auto PhysicCommand::cancelTrajectory(scene::Scene& ioScene, const uint64_t iRequest) -> bool {
	auto* const world = ioScene.getPhysicsWorld();
	return world != nullptr && world->trajectories.cancel(iRequest);
}

auto PhysicCommand::getOrbit(const scene::Entity& iEntity) -> std::optional<OrbitInfo> {
	if (!iEntity)
		return std::nullopt;
	const auto& scene = *iEntity.getScene();
	const auto* world = scene.getPhysicsWorld();
	std::vector<FieldSource> sources;
	math::OrbitState state{.position = scene.getEntityWorldPosition(iEntity), .velocity = {0.0, 0.0, 0.0}};
	float scale = 1.f;
	if (iEntity.hasComponent<scene::component::PhysicBody>())
		scale = iEntity.getComponent<scene::component::PhysicBody>().body.gravityScale;
	if (world != nullptr) {
		gatherFieldSources(
				scene,
				[world, &scene](const core::UUID iOwner) -> math::vec3f { return world->velocityOf(scene, iOwner); },
				sources);
		if (iEntity.hasComponent<scene::component::PhysicBody>())
			if (const auto body = world->find(iEntity.getComponent<scene::component::PhysicBody>().body.bodyId); body) {
				state = world->exactState(scene, *body);
				scale = world->jolt->getGravityFactor(*body);
			}
	} else
		gatherFieldSources(scene, {}, sources);
	return describeOrbit(iEntity, sources, state, scale);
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

namespace {

// Gravitational parameter of the central field of an entity; 0 without an enabled one.
auto railsParameterOf(const scene::Entity& iReference) -> double {
	if (!iReference || !iReference.hasComponent<scene::component::GravitySource>())
		return 0.0;
	const auto& source = iReference.getComponent<scene::component::GravitySource>();
	if (!source.enabled || source.type == scene::component::GravitySource::Type::Uniform ||
		source.type == scene::component::GravitySource::Type::Axial)
		return 0.0;
	return source.getGravitationalParameter();
}

// An ellipse with a positive axis or a hyperbola with a negative one; a parabola is refused.
auto isConic(const math::OrbitElements& iElements) -> bool {
	return iElements.eccentricity >= 0.0 && iElements.eccentricity != 1.0 &&
		   (iElements.eccentricity < 1.0 ? iElements.semiMajorAxis > 0.0 : iElements.semiMajorAxis < 0.0);
}

}// namespace

auto PhysicCommand::setRailsOrbit(scene::Scene& ioScene, const uint64_t iId, const scene::RailsOrbit& iOrbit) -> bool {
	const auto& elements = iOrbit.elements;
	if (!isConic(elements)) {
		OWL_CORE_WARN("Physics: Rails orbit {} refused, eccentricity {} does not fit semi-major axis {}.", iId,
					  elements.eccentricity, elements.semiMajorAxis)
		return false;
	}
	ioScene.getRailsOrbits()[iId] = iOrbit;
	return true;
}

namespace {

// A reference of rails orbits looked up once per read: its mu (0 without a central field), place and velocity now.
struct RailsReference {
	core::UUID uuid{0};
	double mu = 0.0;
	math::vec3d position{0.0, 0.0, 0.0};
	math::vec3d velocity{0.0, 0.0, 0.0};
};

auto lookupRailsReference(const scene::Scene& iScene, const core::UUID iUuid) -> RailsReference {
	RailsReference found{.uuid = iUuid};
	const scene::Entity reference = iScene.findEntityByUUID(iUuid);
	found.mu = railsParameterOf(reference);
	if (found.mu <= 0.0)
		return found;
	found.position = iScene.getEntityWorldPosition(reference);
	if (reference.hasComponent<scene::component::Orbit>())
		found.velocity = reference.getComponent<scene::component::Orbit>().m_velocity;
	else if (const auto* world = iScene.getPhysicsWorld(); world != nullptr)
		found.velocity = PhysicsWorld::toDouble(world->velocityOf(iScene, iUuid));
	return found;
}

// The record carried to a rails time, placed on its looked-up reference.
auto railsStateAt(const scene::RailsOrbit& iRecord, const RailsReference& iReference, const double iTime)
		-> PhysicCommand::RailsState {
	PhysicCommand::RailsState state{.reference = iRecord.reference,
									.elements = iRecord.getElementsAt(iReference.mu, iTime),
									.relative = {},
									.position = iReference.position,
									.velocity = iReference.velocity};
	state.relative = math::toOrbitState(state.elements, iReference.mu);
	state.position = iReference.position + state.relative.position;
	state.velocity = iReference.velocity + state.relative.velocity;
	return state;
}

}// namespace

auto PhysicCommand::getRailsOrbit(const scene::Scene& iScene, const uint64_t iId) -> std::optional<RailsState> {
	const auto it = iScene.getRailsOrbits().find(iId);
	if (it == iScene.getRailsOrbits().end())
		return std::nullopt;
	const auto reference = lookupRailsReference(iScene, it->second.reference);
	if (reference.mu <= 0.0)
		return std::nullopt;
	return railsStateAt(it->second, reference, iScene.getRailsTime());
}

void PhysicCommand::readRailsOrbits(const scene::Scene& iScene, const std::span<const uint64_t> iIds,
									const std::optional<double> iTime,
									std::vector<std::optional<RailsState>>& oStates) {
	thread_local std::vector<RailsReference> references;
	references.clear();
	const double time = iTime.value_or(iScene.getRailsTime());
	oStates.assign(iIds.size(), std::nullopt);
	for (size_t index = 0; index < iIds.size(); ++index) {
		const auto it = iScene.getRailsOrbits().find(iIds[index]);
		if (it == iScene.getRailsOrbits().end())
			continue;
		auto found = std::ranges::find(references, it->second.reference, &RailsReference::uuid);
		if (found == references.end()) {
			references.push_back(lookupRailsReference(iScene, it->second.reference));
			found = references.end() - 1;
		}
		if (found->mu > 0.0)
			oStates[index] = railsStateAt(it->second, *found, time);
	}
}

auto PhysicCommand::readRailsPath(const scene::Scene& iScene, const uint64_t iId, const std::span<const double> iTimes,
								  std::vector<math::OrbitState>& oStates) -> bool {
	oStates.assign(iTimes.size(), math::OrbitState{});
	const auto it = iScene.getRailsOrbits().find(iId);
	if (it == iScene.getRailsOrbits().end())
		return false;
	const auto reference = lookupRailsReference(iScene, it->second.reference);
	if (reference.mu <= 0.0)
		return false;
	// A burn is integrated once along growing times, from the record again when they go back.
	scene::RailsOrbit record = it->second;
	for (size_t index = 0; index < iTimes.size(); ++index) {
		if (index > 0 && iTimes[index] < iTimes[index - 1])
			record = it->second;
		record.advanceThrust(reference.mu, iTimes[index]);
		oStates[index] = math::toOrbitState(record.getElementsAt(reference.mu, iTimes[index]), reference.mu);
	}
	return true;
}

auto PhysicCommand::setRailsThrust(scene::Scene& ioScene, const uint64_t iId, const math::vec3d& iAcceleration,
								   const std::optional<double> iEnd) -> bool {
	const auto it = ioScene.getRailsOrbits().find(iId);
	if (it == ioScene.getRailsOrbits().end() || !std::isfinite(iAcceleration.normSq()))
		return false;
	auto& record = it->second;
	const double mu = railsParameterOf(ioScene.findEntityByUUID(record.reference));
	if (mu <= 0.0)
		return false;
	const double now = ioScene.getRailsTime();
	record.elements = record.getElementsAt(mu, now);
	record.epoch = now;
	record.thrust = iAcceleration;
	record.thrustEnd = iEnd.value_or(std::numeric_limits<double>::infinity());
	return true;
}

auto PhysicCommand::solveTransferGrid(const scene::Scene& iScene, const uint64_t iFrom, const uint64_t iTo,
									  const std::span<const double> iDepartures,
									  const std::span<const double> iDurations) -> std::optional<TransferGrid> {
	const auto& records = iScene.getRailsOrbits();
	const auto from = records.find(iFrom);
	const auto to = records.find(iTo);
	if (from == records.end() || to == records.end() || from->second.reference != to->second.reference) {
		OWL_CORE_WARN("Physics: No transfer from rails orbit {} to {}: unknown, or around two references.", iFrom, iTo)
		return std::nullopt;
	}
	const double mu = railsParameterOf(iScene.findEntityByUUID(from->second.reference));
	if (mu <= 0.0 || (!iDurations.empty() && iDepartures.size() > maxTransferCells / iDurations.size())) {
		OWL_CORE_WARN("Physics: Transfer grid refused: no central field, or more than {} transfers.",
					  size_t{maxTransferCells})
		return std::nullopt;
	}
	return solveTransfers(from->second, to->second, mu, iDepartures, iDurations, iScene.getTaskScheduler());
}

auto PhysicCommand::removeRailsOrbit(scene::Scene& ioScene, const uint64_t iId) -> bool {
	return ioScene.getRailsOrbits().erase(iId) > 0;
}

auto PhysicCommand::saveToRails(const scene::Entity& iEntity, const uint64_t iId) -> bool {
	const auto orbit = getOrbit(iEntity);
	if (!orbit) {
		OWL_CORE_WARN("Physics: '{}' follows no orbit, nothing kept on rails.", iEntity ? iEntity.getName() : "?")
		return false;
	}
	auto& scene = *iEntity.getScene();
	return setRailsOrbit(scene, iId,
						 {.reference = orbit->source, .elements = orbit->elements, .epoch = scene.getRailsTime()});
}

auto PhysicCommand::spawnFromRails(const scene::Entity& iEntity, const uint64_t iId) -> bool {
	if (!iEntity)
		return false;
	auto& scene = *iEntity.getScene();
	const auto state = getRailsOrbit(scene, iId);
	if (!state) {
		OWL_CORE_WARN("Physics: Rails orbit {} is unknown or has no central field, entity not placed.", iId)
		return false;
	}
	if (iEntity.getComponent<scene::component::Hierarchy>().parentId != core::UUID{0}) {
		OWL_CORE_WARN("Physics: '{}' is not a root entity, it cannot take a rails orbit.", iEntity.getName())
		return false;
	}
	const math::vec3f local = PhysicsWorld::toFloat(state->position - scene.getWorldOrigin());
	if (iEntity.hasComponent<scene::component::WorldPosition>()) {
		iEntity.getComponent<scene::component::WorldPosition>().position = state->position;
		scene.syncWorldPositions();
	} else {
		iEntity.getComponent<scene::component::Transform>().transform.translation() = local;
	}
	if (iEntity.hasComponent<scene::component::PhysicBody>() && worldOf(iEntity) != nullptr) {
		const auto rotation = scene.getWorldTransform(iEntity).rotation();
		setTransform3D(iEntity, local, rotation);
		setVelocity3D(iEntity, PhysicsWorld::toFloat(state->velocity));
	}
	scene.getRailsOrbits().erase(iId);
	return true;
}

auto PhysicCommand::setOrbit(const scene::Entity& iEntity, const scene::RailsOrbit& iOrbit) -> bool {
	if (!iEntity)
		return false;
	auto& scene = *iEntity.getScene();
	const scene::Entity reference = scene.findEntityByUUID(iOrbit.reference);
	const double mu = railsParameterOf(reference);
	if (mu <= 0.0 || !isConic(iOrbit.elements) || reference == iEntity) {
		OWL_CORE_WARN("Physics: Orbit of '{}' refused: no central field to orbit, or the elements are no conic.",
					  iEntity.getName())
		return false;
	}
	if (iEntity.getComponent<scene::component::Hierarchy>().parentId != core::UUID{0}) {
		OWL_CORE_WARN("Physics: '{}' is not a root entity, it cannot take an orbit.", iEntity.getName())
		return false;
	}
	const auto elements = iOrbit.getElementsAt(mu, scene.getRailsTime());
	scene::Entity entity = iEntity;
	auto& orbit = entity.hasComponent<scene::component::Orbit>() ? entity.getComponent<scene::component::Orbit>()
																 : entity.addComponent<scene::component::Orbit>();
	orbit.enabled = true;
	orbit.parent = iOrbit.reference;
	orbit.setElements(elements);
	// Placed now, without a blend from where the entity was.
	const auto state = math::toOrbitState(elements, mu);
	const math::vec3d referenceVelocity = reference.hasComponent<scene::component::Orbit>()
												  ? reference.getComponent<scene::component::Orbit>().m_velocity
												  : math::vec3d{0.0, 0.0, 0.0};
	orbit.m_position = scene.getEntityWorldPosition(reference) + state.position;
	orbit.m_velocity = referenceVelocity + state.velocity;
	orbit.m_previousPosition = orbit.m_position;
	orbit.m_previousVelocity = orbit.m_velocity;
	orbit.m_placed = true;
	if (!entity.hasComponent<scene::component::WorldPosition>())
		entity.addComponent<scene::component::WorldPosition>();
	entity.getComponent<scene::component::WorldPosition>().position = orbit.m_position;
	scene.syncWorldPositions();
	return true;
}

auto PhysicCommand::getRegion(const scene::Entity& iEntity) -> uint32_t {
	const auto* const world = worldOf(iEntity);
	return world != nullptr ? world->regionId : 0;
}

auto PhysicCommand::getRegionCount(const scene::Scene& iScene) -> uint32_t {
	const auto* const world = iScene.getPhysicsWorld();
	return world != nullptr ? static_cast<uint32_t>(world->regions.size()) : 0;
}

auto PhysicCommand::getRegionOrigin(const scene::Scene& iScene, const uint32_t iRegion) -> std::optional<math::vec3d> {
	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr)
		return std::nullopt;
	if (iRegion == 0)
		return iScene.getWorldOrigin();
	if (const auto it = world->regions.find(iRegion); it != world->regions.end())
		return it->second->regionOrigin;
	return std::nullopt;
}

auto PhysicCommand::getFluidAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> std::optional<FluidSample> {
	std::vector<PhysicsWorld::FluidSource> fluids;
	PhysicsWorld::gatherFluids(iScene, fluids);
	const auto found = PhysicsWorld::fluidAt(fluids, iScene, iPoint);
	if (!found)
		return std::nullopt;
	const auto& [index, depth, surface] = *found;
	return FluidSample{.source = fluids[index].owner,
					   .density = static_cast<double>(fluids[index].fluid.density),
					   .depth = depth,
					   .surfaceHeight = surface};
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
							.pressure = source.air.getPressure(found->second, source.surfaceGravity),
							.temperature = source.air.getTemperature(found->second),
							.speedOfSound = source.air.getSpeedOfSound(found->second)};
}

auto PhysicCommand::getWindAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> math::vec3d {
	return windAt(iScene, iPoint);
}

auto PhysicCommand::isOnRails(const scene::Scene& iScene) -> bool {
	const auto* const world = iScene.getPhysicsWorld();
	return world != nullptr && world->onRails;
}

void PhysicCommand::setSimulated(const scene::Entity& iEntity, const bool iSimulated, const math::vec3f& iVelocity) {
	auto* const world = runningWorld(iEntity, "setSimulated");
	if (world == nullptr)
		return;
	const auto body = movingBody(*world, iEntity);
	if (!body || iEntity.getComponent<scene::component::PhysicBody>().body.type != scene::SceneBody::BodyType::Dynamic)
		return;
	if (iSimulated) {
		if (world->heldBodies.erase(*body) == 0)
			return;
		world->heldTracks.erase(*body);
		world->jolt->wake(*body);
		world->jolt->setSpaceVelocity(*body,
									  isInSpace(iEntity) ? iVelocity : math::vec3f{iVelocity.x(), iVelocity.y(), 0.f});
		return;
	}
	if (!world->heldBodies.insert(*body).second)
		return;
	world->disturb(*body);
	world->jolt->setSpaceVelocity(*body, {0.f, 0.f, 0.f});
	world->jolt->setSpaceAngularVelocity(*body, {0.f, 0.f, 0.f});
	world->jolt->sleep(*body);
}

auto PhysicCommand::isSimulated(const scene::Entity& iEntity) -> bool {
	const auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return true;
	const auto body = movingBody(*world, iEntity);
	return !body || !world->heldBodies.contains(*body);
}

auto PhysicCommand::isFrozen(const scene::Entity& iEntity) -> bool {
	const auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return false;
	const auto body = readBody(*world, iEntity);
	if (!body)
		return false;
	if (world->isFrozen(*body))
		return true;
	// On a still ground, the sleep of the solver does it.
	const auto part = world->partRoot.find(static_cast<entt::entity>(iEntity));
	const auto& sbody = scene::RegistryAccess::get(*iEntity.getScene())
								.get<scene::component::PhysicBody>(part != world->partRoot.end()
																		   ? part->second
																		   : static_cast<entt::entity>(iEntity))
								.body;
	return sbody.freezeAtRest && sbody.type == scene::SceneBody::BodyType::Dynamic &&
		   !world->heldBodies.contains(*body) && !world->jolt->isAwake(*body);
}

auto PhysicCommand::followRails(const scene::Entity& iEntity, const math::vec3f& iVelocity, const float iSeconds)
		-> math::vec3f {
	auto* const world = runningWorld(iEntity, "followRails");
	if (world == nullptr)
		return iVelocity;
	const auto body = movingBody(*world, iEntity);
	if (!body || !world->heldBodies.contains(*body))
		return iVelocity;
	const auto& scene = *iEntity.getScene();
	const auto& sbody = iEntity.getComponent<scene::component::PhysicBody>().body;
	world->gatherSources(scene);
	gatherRailsGrounds(scene, world->fieldSources, world->railsGrounds);
	const bool plane = sbody.dimension == scene::SceneBody::Dimension::Plane;
	const float planeZ = world->jolt->getSpacePose(*body).position.z();
	std::vector<PhysicsWorld::RailedBody> railed{
			{.body = *body,
			 .owner = iEntity.getUUID(),
			 .fields = sbody.gravityFields,
			 .plane = plane,
			 .planeZ = planeZ,
			 .start = world->railsStart(scene, world->heldTracks, *body, iVelocity),
			 .track = &world->heldTracks[*body],
			 .moved = false}};
	const std::unordered_map<uint64_t, size_t> byOwner{{static_cast<uint64_t>(iEntity.getUUID()), 0}};
	world->prepareTrack(railed, byOwner, 0,
						railsArc(world->fieldSources, world->settings.gravity, railed[0].start.position,
								 iEntity.getUUID(), world->jolt->getGravityFactor(*body), sbody.gravityFields));
	world->moveOnRails(railed, byOwner, 0, static_cast<double>(iSeconds));
	auto& track = *railed[0].track;
	world->writeTrack(scene, *body, track, plane, planeZ, {0.f, 0.f, 0.f});
	world->snapBody(sbody.bodyId);
	return PhysicsWorld::toFloat(track.world.velocity);
}

namespace {

auto toQueryVolume(const PhysicCommand::QueryShape& iShape) -> QueryVolume {
	return {.sphere = iShape.sphere,
			.halfExtents = iShape.halfExtents,
			.rotation = JoltWorld::toRotation(iShape.rotation)};
}

auto normalized(const math::vec3f& iVector) -> std::optional<math::vec3f> {
	const float length = std::sqrt(iVector.x() * iVector.x() + iVector.y() * iVector.y() + iVector.z() * iVector.z());
	if (length <= 0.f || !std::isfinite(length))
		return std::nullopt;
	return iVector / length;
}

auto toHit(const PhysicsWorld& iWorld, const std::optional<QueryHit>& iHit) -> std::optional<PhysicCommand::QueryHit> {
	if (!iHit)
		return std::nullopt;
	const auto owner = iWorld.ownerOf(iHit->body);
	if (!owner)
		return std::nullopt;
	return PhysicCommand::QueryHit{.entity = *owner,
								   .point = iHit->point,
								   .normal = iHit->normal,
								   .distance = iHit->distance};
}

auto jointOf(const scene::Entity& iEntity, const char* iFunc) -> std::optional<std::pair<PhysicsWorld*, uint32_t>> {
	auto* const world = runningWorld(iEntity, iFunc);
	if (world == nullptr || !iEntity.hasComponent<scene::component::PhysicJoint>())
		return std::nullopt;
	const uint64_t id = iEntity.getComponent<scene::component::PhysicJoint>().joint.jointId;
	if (id == 0)
		return std::nullopt;
	return std::pair{world, static_cast<uint32_t>(id)};
}

}// namespace

auto PhysicCommand::raycast(const scene::Scene& iScene, const math::vec3f& iOrigin, const math::vec3f& iDirection,
							const float iDistance, const uint8_t iMask) -> std::optional<QueryHit> {
	const auto* const world = iScene.getPhysicsWorld();
	const auto direction = normalized(iDirection);
	if (world == nullptr || !direction || !(iDistance > 0.f))
		return std::nullopt;
	auto hit = toHit(*world, world->jolt->castRay(iOrigin, *direction, iDistance, iMask));
	// The terrain collides on layer 0, also where no body asked for its patches.
	if ((iMask & 1u) == 0 || !world->planetColliders.hasPlanets())
		return hit;
	if (const auto ground = world->planetColliders.castRay(iScene, iOrigin, *direction, iDistance);
		ground && (!hit || static_cast<double>(hit->distance) > ground->distance))
		hit = QueryHit{.entity = ground->planet,
					   .point = ground->point,
					   .normal = ground->normal,
					   .distance = static_cast<float>(ground->distance)};
	return hit;
}

auto PhysicCommand::getPlanetPatches(const scene::Scene& iScene, const scene::Entity& iPlanet)
		-> std::vector<PlanetPatchKey> {
	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr || !iPlanet)
		return {};
	return world->planetColliders.getPatches(iPlanet.getUUID());
}

auto PhysicCommand::getRegionAt(const scene::Scene& iScene, const math::vec3d& iPoint) -> uint32_t {
	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr)
		return 0;
	uint32_t best = 0;
	double bestDistance = (iPoint - iScene.getWorldOrigin()).norm();
	for (const auto& [id, region]: world->regions)
		if (const double distance = (iPoint - region->regionOrigin).norm(); distance < bestDistance) {
			best = id;
			bestDistance = distance;
		}
	return best;
}

auto PhysicCommand::raycastInRegion(const scene::Scene& iScene, const uint32_t iRegion, const math::vec3d& iOrigin,
									const math::vec3f& iDirection, const float iDistance, const uint8_t iMask)
		-> std::optional<RegionHit> {
	const auto* const primary = iScene.getPhysicsWorld();
	const auto direction = normalized(iDirection);
	if (primary == nullptr || !direction || !(iDistance > 0.f))
		return std::nullopt;
	const PhysicsWorld* world = primary;
	if (iRegion != 0) {
		const auto found = primary->regions.find(iRegion);
		if (found == primary->regions.end()) {
			OWL_CORE_WARN("Physics: No region {} to cast a ray in.", iRegion)
			return std::nullopt;
		}
		world = found->second.get();
	}
	const math::vec3d start = world->originOf(iScene);
	std::optional<RegionHit> result;
	if (const auto hit = toHit(
				*world, world->jolt->castRay(PhysicsWorld::toFloat(iOrigin - start), *direction, iDistance, iMask));
		hit)
		result = RegionHit{.entity = hit->entity,
						   .point = iOrigin + PhysicsWorld::toDouble(*direction) * static_cast<double>(hit->distance),
						   .normal = hit->normal,
						   .distance = hit->distance};
	if ((iMask & 1u) == 0 || !world->planetColliders.hasPlanets())
		return result;
	if (const auto ground = world->planetColliders.castWorldRay(iOrigin, *direction, iDistance);
		ground && (!result || static_cast<double>(result->distance) > ground->distance))
		result = RegionHit{.entity = ground->planet,
						   .point = iOrigin + PhysicsWorld::toDouble(ground->point),
						   .normal = ground->normal,
						   .distance = static_cast<float>(ground->distance)};
	return result;
}

auto PhysicCommand::shapeCast(const scene::Scene& iScene, const QueryShape& iShape, const math::vec3f& iOrigin,
							  const math::vec3f& iDirection, const float iDistance, const uint8_t iMask)
		-> std::optional<QueryHit> {
	const auto* const world = iScene.getPhysicsWorld();
	const auto direction = normalized(iDirection);
	if (world == nullptr || !direction || !(iDistance > 0.f))
		return std::nullopt;
	return toHit(*world, world->jolt->castVolume(toQueryVolume(iShape), iOrigin, *direction, iDistance, iMask));
}

auto PhysicCommand::overlap(const scene::Scene& iScene, const QueryShape& iShape, const math::vec3f& iCentre,
							const uint8_t iMask) -> std::vector<core::UUID> {
	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr)
		return {};
	std::vector<core::UUID> entities;
	for (const auto body: world->jolt->overlap(toQueryVolume(iShape), iCentre, iMask))
		if (const auto owner = world->ownerOf(body); owner && !std::ranges::contains(entities, *owner))
			entities.push_back(*owner);
	return entities;
}

void PhysicCommand::setJointTarget(const scene::Entity& iEntity, const float iTarget, const float iGain) {
	const auto joint = jointOf(iEntity, "setJointTarget");
	if (joint && joint->first->jolt->setJointTarget(joint->second, iTarget, iGain))
		joint->first->disturbJoint(joint->second);
}

void PhysicCommand::setJointMotor(const scene::Entity& iEntity, const bool iEnabled, const float iSpeed) {
	const auto joint = jointOf(iEntity, "setJointMotor");
	if (joint && joint->first->jolt->setJointMotor(joint->second, iEnabled, iSpeed))
		joint->first->disturbJoint(joint->second);
}

auto PhysicCommand::getJointPosition(const scene::Entity& iEntity) -> float {
	const auto joint = jointOf(iEntity, "getJointPosition");
	return joint ? joint->first->jolt->getJointPosition(joint->second) : 0.f;
}

auto PhysicCommand::getJointPose(const scene::Entity& iEntity) -> std::array<float, 6> {
	const auto joint = jointOf(iEntity, "getJointPose");
	return joint ? joint->first->jolt->getJointPose(joint->second) : std::array<float, 6>{};
}

auto PhysicCommand::getJointLoad(const scene::Entity& iEntity) -> std::pair<float, float> {
	const auto joint = jointOf(iEntity, "getJointLoad");
	if (!joint || iEntity.getScene() == nullptr)
		return {0.f, 0.f};
	const double stepSeconds = iEntity.getScene()->getSimulationClock().getStepSeconds();
	const auto subSteps = static_cast<float>(std::max(joint->first->settings.solverSubSteps, 1u));
	return joint->first->jolt->getJointLoad(joint->second, static_cast<float>(stepSeconds) / subSteps);
}


namespace {

// The body an entity moves and whether it may be pushed: its own or its assembly's, never a static one.
auto pushedBody(const scene::Entity& iEntity, const char* iFunc) -> std::optional<std::pair<PhysicsWorld*, uint32_t>> {
	auto* const world = runningWorld(iEntity, iFunc);
	if (world == nullptr || !iEntity.hasComponent<scene::component::PhysicBody>())
		return std::nullopt;
	const auto body = world->bodyOf(*iEntity.getScene(), static_cast<entt::entity>(iEntity));
	if (!body)
		return std::nullopt;
	const auto it = world->partRoot.find(static_cast<entt::entity>(iEntity));
	const auto& owner =
			it != world->partRoot.end()
					? scene::RegistryAccess::get(*iEntity.getScene()).get<scene::component::PhysicBody>(it->second).body
					: iEntity.getComponent<scene::component::PhysicBody>().body;
	if (owner.type == scene::SceneBody::BodyType::Static)
		return std::nullopt;
	return std::pair{world, *body};
}

// A force on the body of an entity, at its centre of mass without a point, noted for the loads of its assembly.
void pushPart(const scene::Entity& iEntity, PhysicsWorld& ioWorld, const uint32_t iBody, const math::vec3f& iForce,
			  const std::optional<math::vec3f>& iPoint) {
	if (iForce.normSq() > 0.f)
		ioWorld.disturb(iBody);
	ioWorld.jolt->addForce(iBody, iForce, iPoint);
	if (ioWorld.loadWatches.empty())
		return;
	const math::vec3f torque =
			iPoint ? (*iPoint - ioWorld.jolt->getCenterOfMass(iBody)) ^ iForce : math::vec3f{0.f, 0.f, 0.f};
	ioWorld.recordPush(static_cast<entt::entity>(iEntity), iForce, torque);
}

// The joints on an entity or linked to it are built again, on the body it moves now.
void rebindJoints(PhysicsWorld& ioWorld, scene::Scene& ioScene, const scene::Entity& iEntity) {
	const core::UUID uuid = iEntity.getUUID();
	for (const auto [handle, component]: ioScene.view<scene::component::PhysicJoint>().each()) {
		if (handle != static_cast<entt::entity>(iEntity) && component.joint.connected != uuid)
			continue;
		if (component.joint.jointId != 0) {
			ioWorld.breakableJoints.erase(static_cast<uint32_t>(component.joint.jointId));
			ioWorld.disturbJoint(static_cast<uint32_t>(component.joint.jointId));
			ioWorld.jolt->destroyJoint(static_cast<uint32_t>(component.joint.jointId));
			component.joint.jointId = 0;
		}
		if (!std::ranges::contains(ioWorld.pendingJoints, handle))
			ioWorld.pendingJoints.push_back(handle);
	}
	ioWorld.createPendingJoints(ioScene);
}

}// namespace

auto PhysicCommand::takeJointBreaks(scene::Scene& ioScene) -> std::vector<JointBreak> {
	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr)
		return {};
	auto breaks = std::exchange(world->jointBreaks, {});
	for (const auto& region: world->regions | std::views::values) {
		const auto more = std::exchange(region->jointBreaks, {});
		breaks.insert(breaks.end(), more.begin(), more.end());
	}
	return breaks;
}

auto PhysicCommand::takeInvalidBodies(scene::Scene& ioScene) -> std::vector<core::UUID> {
	auto* const world = ioScene.getPhysicsWorld();
	if (world == nullptr)
		return {};
	auto invalid = std::exchange(world->invalidBodies, {});
	for (const auto& region: world->regions | std::views::values) {
		const auto more = std::exchange(region->invalidBodies, {});
		invalid.insert(invalid.end(), more.begin(), more.end());
	}
	return invalid;
}

void PhysicCommand::addForce(const scene::Entity& iEntity, const math::vec3f& iForce) {
	const auto pushed = pushedBody(iEntity, "addForce");
	if (!pushed)
		return;
	const auto& [world, body] = *pushed;
	std::optional<math::vec3f> point;
	if (world->partRoot.contains(static_cast<entt::entity>(iEntity)))
		point = iEntity.getScene()->getWorldTransform(iEntity).translation();
	pushPart(iEntity, *world, body, iForce, point);
}

void PhysicCommand::addForceAtPoint(const scene::Entity& iEntity, const math::vec3f& iForce,
									const math::vec3f& iPoint) {
	if (const auto pushed = pushedBody(iEntity, "addForceAtPoint"); pushed)
		pushPart(iEntity, *pushed->first, pushed->second, iForce, iPoint);
}

void PhysicCommand::addForceAtWorldPoint(const scene::Entity& iEntity, const math::vec3f& iForce,
										 const math::vec3d& iPoint) {
	if (const auto pushed = pushedBody(iEntity, "addForceAtWorldPoint"); pushed)
		pushPart(iEntity, *pushed->first, pushed->second, iForce,
				 PhysicsWorld::toFloat(iPoint - pushed->first->originOf(*iEntity.getScene())));
}

void PhysicCommand::addTorque(const scene::Entity& iEntity, const math::vec3f& iTorque) {
	if (const auto pushed = pushedBody(iEntity, "addTorque"); pushed) {
		if (iTorque.normSq() > 0.f)
			pushed->first->disturb(pushed->second);
		pushed->first->jolt->addTorque(pushed->second, iTorque);
		pushed->first->recordPush(static_cast<entt::entity>(iEntity), {0.f, 0.f, 0.f}, iTorque);
	}
}

auto PhysicCommand::attach(const scene::Entity& iEntity) -> bool {
	if (!iEntity || !iEntity.hasComponent<scene::component::PhysicBody>())
		return false;
	auto& sbody = iEntity.getComponent<scene::component::PhysicBody>().body;
	auto* const world = worldOf(iEntity);
	if (world == nullptr) {
		sbody.part = true;
		return false;
	}
	if (world->partRoot.contains(static_cast<entt::entity>(iEntity)))
		return true;
	auto& scene = *iEntity.getScene();
	sbody.part = true;
	const auto root = PhysicsWorld::assemblyRootOf(scene, iEntity);
	if (!root) {
		OWL_CORE_WARN("Physics: Part '{}' has no ancestor body to join, it keeps its own body.", iEntity.getName())
		sbody.part = false;
		return false;
	}
	world->release(sbody.bodyId);
	world->forgetAssembly(static_cast<entt::entity>(iEntity));
	world->joinPart(scene, static_cast<entt::entity>(iEntity), *root);
	rebindJoints(*world, scene, iEntity);
	return true;
}

void PhysicCommand::detach(const scene::Entity& iEntity) {
	if (!iEntity || !iEntity.hasComponent<scene::component::PhysicBody>())
		return;
	auto* const world = worldOf(iEntity);
	if (world == nullptr || !world->partRoot.contains(static_cast<entt::entity>(iEntity))) {
		iEntity.getComponent<scene::component::PhysicBody>().body.part = false;
		return;
	}
	auto& scene = *iEntity.getScene();
	world->leavePart(scene, static_cast<entt::entity>(iEntity), true);
	rebindJoints(*world, scene, iEntity);
}

void PhysicCommand::detach(const scene::Entity& iEntity, const DetachOptions& iOptions) {
	if (!iOptions.subtree) {
		detach(iEntity);
		return;
	}
	if (!iEntity || !iEntity.hasComponent<scene::component::PhysicBody>())
		return;
	auto* const world = worldOf(iEntity);
	if (world == nullptr || !world->partRoot.contains(static_cast<entt::entity>(iEntity))) {
		iEntity.getComponent<scene::component::PhysicBody>().body.part = false;
		return;
	}
	auto& scene = *iEntity.getScene();
	const auto handle = static_cast<entt::entity>(iEntity);
	world->moveSubtreeParts(scene, handle);
	world->leavePart(scene, handle, true);
	rebindJoints(*world, scene, iEntity);
	if (const auto it = world->partsOf.find(handle); it != world->partsOf.end())
		for (const auto part: std::vector{it->second}) rebindJoints(*world, scene, scene::Entity{part, &scene});
}

void PhysicCommand::detach(const std::span<const DetachRequest> iRequests) {
	struct LeftBehind {
		PhysicsWorld* world;
		scene::Scene* scene;
		std::vector<entt::entity> roots;
	};
	std::vector<LeftBehind> leftBehind;
	std::vector<std::pair<PhysicsWorld*, const DetachRequest*>> released;
	for (const auto& request: iRequests) {
		const auto& part = request.part;
		if (!part || !part.hasComponent<scene::component::PhysicBody>())
			continue;
		auto* const world = worldOf(part);
		const auto handle = static_cast<entt::entity>(part);
		if (world == nullptr || !world->partRoot.contains(handle)) {
			part.getComponent<scene::component::PhysicBody>().body.part = false;
			continue;
		}
		auto& scene = *part.getScene();
		auto entry = std::ranges::find(leftBehind, world, &LeftBehind::world);
		if (entry == leftBehind.end())
			entry = leftBehind.insert(leftBehind.end(), {.world = world, .scene = &scene, .roots = {}});
		if (request.options.subtree)
			world->moveSubtreeParts(scene, handle);
		world->leavePart(scene, handle, true, &entry->roots);
		released.emplace_back(world, &request);
	}
	for (auto& [world, scene, roots]: leftBehind)
		for (const auto root: roots) world->rebuildAssembly(*scene, root);
	for (const auto& [world, request]: released) {
		auto& scene = *request->part.getScene();
		rebindJoints(*world, scene, request->part);
		if (!request->options.subtree)
			continue;
		if (const auto it = world->partsOf.find(static_cast<entt::entity>(request->part)); it != world->partsOf.end())
			for (const auto part: std::vector{it->second}) rebindJoints(*world, scene, scene::Entity{part, &scene});
	}
}

auto PhysicCommand::getAssemblyRoot(const scene::Entity& iEntity) -> core::UUID {
	const auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return core::UUID{0};
	const auto it = world->partRoot.find(static_cast<entt::entity>(iEntity));
	return it != world->partRoot.end() ? scene::Entity{it->second, iEntity.getScene()}.getUUID() : core::UUID{0};
}

auto PhysicCommand::getMass(const scene::Entity& iEntity) -> float {
	const auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return 0.f;
	const auto body = world->bodyOf(*iEntity.getScene(), static_cast<entt::entity>(iEntity));
	return body ? world->jolt->getMass(*body) : 0.f;
}

auto PhysicCommand::setPartMass(const scene::Entity& iEntity, const float iMass) -> bool {
	if (!iEntity || !iEntity.hasComponent<scene::component::PhysicBody>())
		return false;
	if (!(iMass > 0.f)) {
		OWL_CORE_WARN("Physics: Mass {} of '{}' refused, it must be above zero.", iMass, iEntity.getName())
		return false;
	}
	auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return false;
	const auto handle = static_cast<entt::entity>(iEntity);
	auto& scene = *iEntity.getScene();
	world->partMass[handle] = iMass;
	const auto it = world->partRoot.find(handle);
	const entt::entity root = it != world->partRoot.end() ? it->second : handle;
	if (const auto body = world->bodyOf(scene, root); body)
		world->disturb(*body);
	if (!world->setAssemblyMasses(scene, root))
		world->rebuildAssembly(scene, root);
	return true;
}

auto PhysicCommand::getCenterOfMass(const scene::Entity& iEntity) -> math::vec3f {
	const auto* const world = worldOf(iEntity);
	if (world == nullptr)
		return {0.f, 0.f, 0.f};
	const auto body = world->bodyOf(*iEntity.getScene(), static_cast<entt::entity>(iEntity));
	return body ? world->jolt->getCenterOfMass(*body) : math::vec3f{0.f, 0.f, 0.f};
}

auto PhysicCommand::getWorldCenterOfMass(const scene::Entity& iEntity) -> math::vec3d {
	if (!iEntity)
		return {0.0, 0.0, 0.0};
	const auto& scene = *iEntity.getScene();
	const auto* const world = worldOf(iEntity);
	const auto body = world != nullptr ? world->bodyOf(scene, static_cast<entt::entity>(iEntity)) : std::nullopt;
	if (!body)
		return scene.getEntityWorldPosition(iEntity);
	return world->toWorld(scene, world->jolt->getCenterOfMass(*body));
}

namespace {
// The root of the assembly of an entity and its parts, none without a body.
auto assemblyOf(const PhysicsWorld& iWorld, const scene::Entity& iEntity)
		-> std::optional<std::pair<entt::entity, std::span<const entt::entity>>> {
	if (!iEntity.hasComponent<scene::component::PhysicBody>())
		return std::nullopt;
	const auto it = iWorld.partRoot.find(static_cast<entt::entity>(iEntity));
	const entt::entity root = it != iWorld.partRoot.end() ? it->second : static_cast<entt::entity>(iEntity);
	const auto parts = iWorld.partsOf.find(root);
	return std::pair{root, parts != iWorld.partsOf.end() ? std::span<const entt::entity>{parts->second}
														 : std::span<const entt::entity>{}};
}

// Where a part stands in the frame of the physics world holding its assembly.
auto placeInWorld(const PhysicsWorld& iWorld, const math::Transform& iWorldTransform, const math::vec3d& iPosition)
		-> math::vec3f {
	return iWorld.regionId == 0 ? iWorldTransform.translation()
								: PhysicsWorld::toFloat(iPosition - iWorld.regionOrigin);
}
}// namespace

auto PhysicCommand::getAssemblyParts(const scene::Entity& iEntity) -> std::vector<scene::Entity> {
	std::vector<scene::Entity> parts;
	const auto* const world = worldOf(iEntity);
	const auto assembly = world != nullptr ? assemblyOf(*world, iEntity) : std::nullopt;
	if (!assembly)
		return parts;
	auto* const scene = iEntity.getScene();
	parts.reserve(assembly->second.size() + 1);
	parts.emplace_back(assembly->first, scene);
	for (const auto part: assembly->second) parts.emplace_back(part, scene);
	return parts;
}

void PhysicCommand::readAssembly(const scene::Entity& iEntity, const bool iAir, std::vector<PartState>& oStates) {
	oStates.clear();
	const auto* const world = worldOf(iEntity);
	const auto assembly = world != nullptr ? assemblyOf(*world, iEntity) : std::nullopt;
	if (!assembly)
		return;
	auto* const scene = iEntity.getScene();
	const scene::Entity root{assembly->first, scene};
	const auto body = movingBody(*world, root);
	oStates.reserve(assembly->second.size() + 1);
	// The body's motion read once: the velocity of a part is v + w x (p - c), as Jolt gives it at a point.
	const math::vec3f linear = body ? world->jolt->getSpaceVelocity(*body) : math::vec3f{0.f, 0.f, 0.f};
	const math::vec3f angular = body ? world->jolt->getSpaceAngularVelocity(*body) : math::vec3f{0.f, 0.f, 0.f};
	const math::vec3f centre = body ? world->jolt->getCenterOfMass(*body) : math::vec3f{0.f, 0.f, 0.f};
	const math::Transform rootTransform = scene->getWorldTransform(root);
	const math::vec3d rootPosition = scene->getEntityWorldPosition(root);
	const auto read = [&](const scene::Entity& iPart, const bool iRoot) -> void {
		auto& state = oStates.emplace_back();
		state.part = iPart;
		const math::Transform transform = iRoot ? rootTransform : scene->getWorldTransform(iPart);
		// A part is placed from the root's world position in double and its offset from the root.
		state.position =
				iRoot ? rootPosition
					  : rootPosition + PhysicsWorld::toDouble(transform.translation() - rootTransform.translation());
		state.orientation = math::quat{transform.rotation()};
		if (body) {
			state.placeVelocity = linear + (angular ^ (placeInWorld(*world, transform, state.position) - centre));
			state.velocity = iRoot ? linear : state.placeVelocity;
		}
		if (!iAir)
			return;
		if (const auto air = getAtmosphereAt(*scene, state.position); air) {
			state.airDensity = air->density;
			state.wind = getWindAt(*scene, state.position);
		}
	};
	read(root, true);
	for (const auto part: assembly->second) read(scene::Entity{part, scene}, false);
}

void PhysicCommand::addAssemblyForces(const scene::Entity& iEntity, const std::span<const math::vec3f> iForces,
									  const std::span<const math::vec3f> iTorques) {
	const auto* const found = worldOf(iEntity);
	const auto assembly = found != nullptr ? assemblyOf(*found, iEntity) : std::nullopt;
	if (!assembly)
		return;
	auto* const scene = iEntity.getScene();
	const scene::Entity root{assembly->first, scene};
	const auto pushed = pushedBody(root, "addAssemblyForces");
	if (!pushed)
		return;
	const auto& [world, body] = *pushed;
	const bool space = isInSpace(root);
	const math::vec3f centre = world->jolt->getCenterOfMass(body);
	math::vec3f force{0.f, 0.f, 0.f};
	math::vec3f torque{0.f, 0.f, 0.f};
	// One force and one torque on the body: the sum of each part's force at its place, as Jolt sums them.
	const auto push = [&](const entt::entity iPart, const size_t iIndex) -> void {
		math::vec3f partTorque{0.f, 0.f, 0.f};
		math::vec3f partForce{0.f, 0.f, 0.f};
		if (iIndex < iForces.size()) {
			partForce = iForces[iIndex];
			if (!space)
				partForce.z() = 0.f;
			if (partForce.normSq() > 0.f) {
				const scene::Entity part{iPart, scene};
				const math::Transform transform = scene->getWorldTransform(part);
				const math::vec3d position =
						world->regionId == 0 ? math::vec3d{0.0, 0.0, 0.0} : scene->getEntityWorldPosition(part);
				force += partForce;
				partTorque = (placeInWorld(*world, transform, position) - centre) ^ partForce;
				torque += partTorque;
			}
		}
		if (iIndex < iTorques.size()) {
			torque += iTorques[iIndex];
			partTorque += iTorques[iIndex];
		}
		world->recordPush(iPart, partForce, partTorque);
	};
	push(assembly->first, 0);
	for (size_t index = 0; index < assembly->second.size(); ++index) push(assembly->second[index], index + 1);
	if (force.normSq() > 0.f || torque.normSq() > 0.f)
		world->disturb(body);
	world->jolt->addForce(body, force, std::nullopt);
	world->jolt->addTorque(body, space ? torque : math::vec3f{0.f, 0.f, torque.z()});
}

auto PhysicCommand::readLoads(const scene::Entity& iEntity, std::vector<PartLoad>& oLoads) -> bool {
	oLoads.clear();
	auto* const world = worldOf(iEntity);
	const auto assembly = world != nullptr ? assemblyOf(*world, iEntity) : std::nullopt;
	if (!assembly)
		return false;
	auto& watch = world->loadWatches[assembly->first];
	watch.unread = 0;
	const size_t count = assembly->second.size() + 1;
	const bool measured = watch.measured && watch.links.size() == count;
	oLoads.reserve(count);
	for (size_t index = 0; index < count; ++index) {
		auto& load = oLoads.emplace_back();
		load.part = scene::Entity{index == 0 ? assembly->first : assembly->second[index - 1], iEntity.getScene()};
		if (!measured)
			continue;
		load.parent = watch.parents[index];
		load.force = PhysicsWorld::toFloat(watch.links[index].force);
		load.torque = PhysicsWorld::toFloat(watch.links[index].torque);
	}
	return measured;
}

void PhysicCommand::readExposedAreas(const scene::Entity& iEntity, const math::vec3f& iDirection,
									 std::vector<PartExposure>& oAreas) {
	oAreas.clear();
	auto* const world = worldOf(iEntity);
	const auto assembly = world != nullptr ? assemblyOf(*world, iEntity) : std::nullopt;
	const math::vec3d direction = PhysicsWorld::toDouble(iDirection);
	const double length = direction.norm();
	if (!assembly || !(length > 0.0))
		return;
	auto* const scene = iEntity.getScene();
	const scene::Entity root{assembly->first, scene};
	const auto body = world->find(root.getComponent<scene::component::PhysicBody>().body.bodyId);
	if (!body)
		return;
	const auto areas = world->areasAlong(*scene, world->exposureOf(*scene, assembly->first), *body, direction / length);
	oAreas.reserve(areas.size());
	for (size_t index = 0; index < areas.size(); ++index)
		oAreas.push_back({.part = index == 0 ? root : scene::Entity{assembly->second[index - 1], scene},
						  .area = static_cast<float>(areas[index].area),
						  .silhouette = static_cast<float>(areas[index].silhouette)});
}

namespace {
// Calls back with the index in the assembly and the `ThermalPart` of each part, null for a part without one.
template<typename Visit>
void visitThermalParts(const scene::Entity& iEntity, const Visit& iVisit) {
	const auto* const world = worldOf(iEntity);
	const auto assembly = world != nullptr ? assemblyOf(*world, iEntity) : std::nullopt;
	if (!assembly)
		return;
	auto* const scene = iEntity.getScene();
	auto& registry = scene::RegistryAccess::get(*scene);
	iVisit(size_t{0}, scene::Entity{assembly->first, scene},
		   registry.try_get<scene::component::ThermalPart>(assembly->first));
	for (size_t index = 0; index < assembly->second.size(); ++index) {
		const auto part = assembly->second[index];
		iVisit(index + 1, scene::Entity{part, scene}, registry.try_get<scene::component::ThermalPart>(part));
	}
}
}// namespace

void PhysicCommand::readHeat(const scene::Entity& iEntity, std::vector<PartHeat>& oHeats) {
	oHeats.clear();
	visitThermalParts(iEntity,
					  [&oHeats](const size_t /*iIndex*/, const scene::Entity& iPart,
								const scene::component::ThermalPart* iThermal) -> void {
						  auto& heat = oHeats.emplace_back();
						  heat.part = iPart;
						  if (iThermal == nullptr)
							  return;
						  heat.thermal = true;
						  heat.temperature = iThermal->temperature;
						  heat.power = static_cast<double>(iThermal->power);
					  });
}

void PhysicCommand::setTemperatures(const scene::Entity& iEntity, const std::span<const double> iTemperatures) {
	visitThermalParts(
			iEntity,
			[&iTemperatures](const size_t iIndex, const scene::Entity& /*iPart*/,
							 scene::component::ThermalPart* ioThermal) -> void {
				if (ioThermal == nullptr || iIndex >= iTemperatures.size())
					return;
				if (const double temperature = iTemperatures[iIndex]; std::isfinite(temperature) && temperature > 0.0)
					ioThermal->temperature = std::min(temperature, scene::component::ThermalPart::maxTemperature);
			});
}

void PhysicCommand::setHeatPowers(const scene::Entity& iEntity, const std::span<const double> iPowers) {
	visitThermalParts(iEntity,
					  [&iPowers](const size_t iIndex, const scene::Entity& /*iPart*/,
								 scene::component::ThermalPart* ioThermal) -> void {
						  if (ioThermal == nullptr || iIndex >= iPowers.size())
							  return;
						  if (const auto power = static_cast<float>(iPowers[iIndex]); std::isfinite(power))
							  ioThermal->power = power;
					  });
}

void PhysicCommand::setPartLooks(const scene::Entity& iEntity, const std::span<const float> iGlows,
								 const std::span<const float> iSoots, const std::span<const float> iFrosts) {
	using scene::component::PartLook;
	const auto* const world = worldOf(iEntity);
	const auto assembly = world != nullptr ? assemblyOf(*world, iEntity) : std::nullopt;
	if (!assembly)
		return;
	auto& registry = scene::RegistryAccess::get(*iEntity.getScene());
	const auto valueAt = [](const std::span<const float> iValues, const size_t iIndex) -> std::optional<float> {
		if (iIndex >= iValues.size() || !std::isfinite(iValues[iIndex]))
			return std::nullopt;
		return std::clamp(iValues[iIndex], 0.f, 1.f);
	};
	const auto write = [&](const entt::entity iPart, const size_t iIndex) -> void {
		const auto glow = valueAt(iGlows, iIndex);
		const auto soot = valueAt(iSoots, iIndex);
		const auto frost = valueAt(iFrosts, iIndex);
		auto* look = registry.try_get<PartLook>(iPart);
		if (look == nullptr) {
			if (std::max({glow.value_or(0.f), soot.value_or(0.f), frost.value_or(0.f)}) <= 0.f)
				return;
			look = &registry.emplace<PartLook>(iPart);
		}
		look->glow = glow.value_or(look->glow);
		look->soot = soot.value_or(look->soot);
		look->frost = frost.value_or(look->frost);
	};
	write(assembly->first, 0);
	for (size_t index = 0; index < assembly->second.size(); ++index) write(assembly->second[index], index + 1);
}

}// namespace owl::physics

namespace owl::physics {

auto PhysicCommand::isTouching(const scene::Scene& iScene, const scene::Entity& iFirst, const scene::Entity& iSecond)
		-> bool {
	const auto* const world = iScene.getPhysicsWorld();
	if (world == nullptr || !iFirst || !iSecond)
		return false;
	return world->touching.contains(PhysicsWorld::ordered({iFirst.getUUID(), iSecond.getUUID()}));
}

auto PhysicCommand::hasTriggerSensor(const scene::Scene& iScene, const scene::Entity& iEntity) -> bool {
	const auto* const world = iScene.getPhysicsWorld();
	return world != nullptr && iEntity && world->triggerSensors.contains(static_cast<entt::entity>(iEntity));
}

}// namespace owl::physics
