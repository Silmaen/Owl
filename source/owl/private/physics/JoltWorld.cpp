/**
 * @file JoltWorld.cpp
 * @author Silmaen
 * @date 04/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "JoltWorld.h"
#include "SolverTaskPool.h"
#include "core/external/jolt.h"
#include "core/external/taskflow.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace owl::physics {

namespace {

constexpr uint32_t g_MaxBodies = 65536;
// Highest speed of a body, in metres per second: well above the escape speed of a star.
constexpr float g_MaxLinearVelocity = 100'000.f;
constexpr uint32_t g_MaxBodyPairs = 65536;
constexpr uint32_t g_MaxContactConstraints = 32768;
constexpr uint32_t g_TempAllocatorBytes = 32u * 1024u * 1024u;
// A 2D collider is a slab of unit depth: its mass is the density times its area, as in a plane.
constexpr float g_HalfDepth = 0.5f;
constexpr float g_MinHalfExtent = 0.005f;
constexpr float g_MinDensity = 1e-3f;
constexpr float g_WakeMargin = 0.05f;
// Mass of the car the engine and clutch of Jolt are tuned for, and the share of a vehicle's mass a wheel weighs.
constexpr float g_ReferenceVehicleMass = 1500.f;
constexpr float g_WheelMassShare = 0.01f;

// An object layer packs the collision layer of a body (bits 0-2), whether it moves (bit 3) and its mask (bits 4-11).
constexpr uint32_t g_LayerBits = 3;
constexpr JPH::ObjectLayer g_MovingBit = 1u << g_LayerBits;
constexpr uint32_t g_MaskShift = g_LayerBits + 1;

constexpr auto toObjectLayer(const uint8_t iLayer, const bool iMoving, const uint8_t iMask) -> JPH::ObjectLayer {
	return static_cast<JPH::ObjectLayer>((iLayer & (scene::SceneBody::layerCount - 1)) | (iMoving ? g_MovingBit : 0u) |
										 (static_cast<uint32_t>(iMask) << g_MaskShift));
}

constexpr auto layerOf(const JPH::ObjectLayer iLayer) -> uint32_t { return iLayer & (g_MovingBit - 1); }

constexpr auto isMoving(const JPH::ObjectLayer iLayer) -> bool { return (iLayer & g_MovingBit) != 0; }

constexpr auto maskOf(const JPH::ObjectLayer iLayer) -> uint32_t { return (iLayer >> g_MaskShift) & 0xffu; }

constexpr auto hasLayer(const uint32_t iMask, const JPH::ObjectLayer iLayer) -> bool {
	return ((iMask >> layerOf(iLayer)) & 1u) != 0;
}

// Two broad-phase trees: the bodies that never move, and the others.
class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
	[[nodiscard]] auto GetNumBroadPhaseLayers() const -> JPH::uint override { return 2; }

	[[nodiscard]] auto GetBroadPhaseLayer(const JPH::ObjectLayer iLayer) const -> JPH::BroadPhaseLayer override {
		return JPH::BroadPhaseLayer(isMoving(iLayer) ? 1 : 0);
	}

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
	[[nodiscard]] auto GetBroadPhaseLayerName(const JPH::BroadPhaseLayer iLayer) const -> const char* override {
		return iLayer.GetValue() == 0 ? "Static" : "Moving";
	}
#endif
};

// A body that never moves only looks for the moving ones.
class BroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
	[[nodiscard]] auto ShouldCollide(const JPH::ObjectLayer iLayer, const JPH::BroadPhaseLayer iTree) const
			-> bool override {
		return isMoving(iLayer) || iTree.GetValue() == 1;
	}
};

// Two bodies collide when one moves and each one's mask holds the other's layer.
class LayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
	[[nodiscard]] auto ShouldCollide(const JPH::ObjectLayer iFirst, const JPH::ObjectLayer iSecond) const
			-> bool override {
		return (isMoving(iFirst) || isMoving(iSecond)) && hasLayer(maskOf(iFirst), iSecond) &&
			   hasLayer(maskOf(iSecond), iFirst);
	}
};

// A query sees the bodies whose layer is in its mask.
class QueryLayerFilter final : public JPH::ObjectLayerFilter {
public:
	explicit QueryLayerFilter(const uint8_t iMask) : m_mask{iMask} {}

	[[nodiscard]] auto ShouldCollide(const JPH::ObjectLayer iLayer) const -> bool override {
		return hasLayer(m_mask, iLayer);
	}

private:
	// Layers looked at.
	uint32_t m_mask;
};

// A query goes through the sensors.
class SolidBodyFilter final : public JPH::BodyFilter {
public:
	[[nodiscard]] auto ShouldCollideLocked(const JPH::Body& iBody) const -> bool override { return !iBody.IsSensor(); }
};

// Jolt's type registry and allocator are process-wide: the first world sets them up, the last one tears them down.
class JoltRuntime final {
public:
	JoltRuntime(const JoltRuntime&) = delete;

	JoltRuntime(JoltRuntime&&) = delete;

	auto operator=(const JoltRuntime&) -> JoltRuntime& = delete;

	auto operator=(JoltRuntime&&) -> JoltRuntime& = delete;

	JoltRuntime() { acquire(); }

	~JoltRuntime() { release(); }

private:
	static void acquire() {
		const std::scoped_lock<std::mutex> lock(s_mutex);
		if (s_users++ > 0 || JPH::Factory::sInstance != nullptr)
			return;
		JPH::RegisterDefaultAllocator();
		s_factory = mkUniq<JPH::Factory>();
		JPH::Factory::sInstance = s_factory.get();
		JPH::RegisterTypes();
	}

	static void release() {
		const std::scoped_lock<std::mutex> lock(s_mutex);
		if (--s_users > 0 || !s_factory)
			return;
		JPH::UnregisterTypes();
		JPH::Factory::sInstance = nullptr;
		s_factory.reset();
	}

	static inline std::mutex s_mutex;
	static inline uint32_t s_users = 0;
	static inline uniq<JPH::Factory> s_factory;
};

// Jolt's jobs run on the world's Taskflow executor; the stepping thread runs jobs too while it waits on a barrier.
class TaskflowJobSystem final : public JPH::JobSystemWithBarrier {
public:
	TaskflowJobSystem(const TaskflowJobSystem&) = delete;

	TaskflowJobSystem(TaskflowJobSystem&&) = delete;

	auto operator=(const TaskflowJobSystem&) -> TaskflowJobSystem& = delete;

	auto operator=(TaskflowJobSystem&&) -> TaskflowJobSystem& = delete;

	explicit TaskflowJobSystem(SolverTaskPool& ioPool)
		: JobSystemWithBarrier(JPH::cMaxPhysicsBarriers), m_executor{ioPool.getExecutor()},
		  m_concurrency{static_cast<int>(ioPool.getWorkerCount()) + 1},
		  mp_pending{mkShared<Pending>(JPH::cMaxPhysicsJobs)} {
		m_jobs.Init(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsJobs);
	}

	// The stepping thread ran every job on its barriers: release the ones no worker started, wait for the running.
	~TaskflowJobSystem() override {
		mp_pending->alive.store(false);
		reclaim();
		std::unique_lock<std::mutex> lock{mp_pending->mutex};
		mp_pending->idle.wait(lock, [this]() -> bool { return mp_pending->running.load() == 0; });
	}

	// After a step every job ran: release those whose task never started, or busy workers let the storage fill up.
	void reclaim() {
		const uint32_t used = m_slotsUsed.load();
		for (uint32_t slot = 0; slot < used; ++slot) {
			auto& state = mp_pending->states[slot];
			if (uint8_t queued = g_Queued; state.load() == g_Queued && state.compare_exchange_strong(queued, g_Free))
				m_jobs.Get(slot).Release();
		}
	}

	[[nodiscard]] auto GetMaxConcurrency() const -> int override { return m_concurrency; }

	auto CreateJob(const char* iName, const JPH::ColorArg iColor, const JobFunction& iFunction,
				   const JPH::uint32 iDependencies) -> JobHandle override {
		uint32_t index = Jobs::cInvalidObjectIndex;
		while (index == Jobs::cInvalidObjectIndex)
			index = m_jobs.ConstructObject(iName, iColor, this, iFunction, iDependencies);
		SlotJob* job = &m_jobs.Get(index);
		job->slot = index;
		for (uint32_t used = m_slotsUsed.load();
			 index >= used && !m_slotsUsed.compare_exchange_weak(used, index + 1);) {}
		JobHandle handle(job);
		if (iDependencies == 0)
			QueueJob(job);
		return handle;
	}

	void CreateJobs(const char* iName, const JPH::ColorArg iColor, const JobFunction& iFunction, JobHandle* oJobs,
					const JPH::uint32 iCount, const JPH::uint32 iDependencies) override {
		for (JPH::uint32 i = 0; i < iCount; ++i) oJobs[i] = CreateJob(iName, iColor, iFunction, iDependencies);
	}

protected:
	// Lock-free: a task runs its job only if it claims the job's slot first, else it touches the shared states only.
	void QueueJob(Job* iJob) override {
		iJob->AddRef();
		const uint32_t slot = static_cast<SlotJob*>(iJob)->slot;
		mp_pending->states[slot].store(g_Queued);
		m_executor.silent_async([pending = mp_pending, iJob, slot]() -> void {
			pending->running.fetch_add(1);
			if (uint8_t queued = g_Queued; pending->states[slot].compare_exchange_strong(queued, g_Free)) {
				iJob->Execute();
				iJob->Release();
			}
			if (pending->running.fetch_sub(1) == 1 && !pending->alive.load()) {
				const std::scoped_lock<std::mutex> lock{pending->mutex};
				pending->idle.notify_all();
			}
		});
	}

	void QueueJobs(Job** iJobs, const JPH::uint iCount) override {
		for (JPH::uint i = 0; i < iCount; ++i) QueueJob(iJobs[i]);
	}

	void FreeJob(Job* iJob) override { m_jobs.DestructObject(static_cast<SlotJob*>(iJob)); }

private:
	// A job that knows its index in the storage, the slot of its state.
	struct SlotJob final : Job {
		using Job::Job;
		uint32_t slot = 0;
	};
	using Jobs = JPH::FixedSizeFreeList<SlotJob>;
	static constexpr uint8_t g_Free = 0;
	static constexpr uint8_t g_Queued = 1;
	// The state of every job slot, shared with the tasks: a task starting after the job system is gone does nothing.
	struct Pending {
		explicit Pending(const uint32_t iSlots) : states(iSlots) {}
		std::vector<std::atomic<uint8_t>> states;
		std::atomic<uint32_t> running{0};
		std::atomic<bool> alive{true};
		// Taken only to wake the destructor.
		std::mutex mutex;
		std::condition_variable idle;
	};
	// Executor of the world's pool.
	tf::Executor& m_executor;
	// Workers plus the stepping thread.
	int m_concurrency;
	// Storage of the jobs.
	Jobs m_jobs;
	// One past the highest slot a job took: `reclaim` reads no further.
	std::atomic<uint32_t> m_slotsUsed{0};
	// The jobs queued on the executor.
	shared<Pending> mp_pending;
};

// Contacts arrive from Jolt's jobs in any order; they are sorted after the step.
class ContactCollector final : public JPH::ContactListener {
public:
	struct Entry {
		JPH::uint32 bodyA;
		JPH::uint32 shapeA;
		JPH::uint32 bodyB;
		JPH::uint32 shapeB;

		auto operator<=>(const Entry&) const = default;
	};

	void OnContactAdded(const JPH::Body& iBodyA, const JPH::Body& iBodyB, const JPH::ContactManifold& iManifold,
						JPH::ContactSettings& /*ioSettings*/) override {
		const Entry entry{.bodyA = iBodyA.GetID().GetIndexAndSequenceNumber(),
						  .shapeA = iManifold.mSubShapeID1.GetValue(),
						  .bodyB = iBodyB.GetID().GetIndexAndSequenceNumber(),
						  .shapeB = iManifold.mSubShapeID2.GetValue()};
		const JPH::RVec3 point = iManifold.mRelativeContactPointsOn1.empty()
										 ? iManifold.mBaseOffset
										 : iManifold.GetWorldSpaceContactPointOn1(0);
		const JPH::Vec3 normal = iManifold.mWorldSpaceNormal;
		const float speed = (iBodyA.GetPointVelocity(point) - iBodyB.GetPointVelocity(point)).Dot(normal);
		const auto inverseMass = [](const JPH::Body& iBody) -> float {
			return iBody.IsDynamic() ? iBody.GetMotionPropertiesUnchecked()->GetInverseMass() : 0.f;
		};
		const float inverse = inverseMass(iBodyA) + inverseMass(iBodyB);
		const Hit hit{.entry = entry,
					  .point = {static_cast<float>(point.GetX()), static_cast<float>(point.GetY()),
								static_cast<float>(point.GetZ())},
					  .normal = {normal.GetX(), normal.GetY(), normal.GetZ()},
					  .speed = speed,
					  .impulse = speed > 0.f && inverse > 0.f ? speed / inverse : 0.f};
		{
			const std::scoped_lock<std::mutex> lock(m_mutex);
			m_begins.push_back(entry);
			m_hits.push_back(hit);
		}
		keepPoints(iBodyA, iBodyB, iManifold);
	}

	void OnContactPersisted(const JPH::Body& iBodyA, const JPH::Body& iBodyB, const JPH::ContactManifold& iManifold,
							JPH::ContactSettings& /*ioSettings*/) override {
		keepPoints(iBodyA, iBodyB, iManifold);
	}

	void OnContactRemoved(const JPH::SubShapeIDPair& iPair) override {
		const Entry entry{.bodyA = iPair.GetBody1ID().GetIndexAndSequenceNumber(),
						  .shapeA = iPair.GetSubShapeID1().GetValue(),
						  .bodyB = iPair.GetBody2ID().GetIndexAndSequenceNumber(),
						  .shapeB = iPair.GetSubShapeID2().GetValue()};
		const std::scoped_lock<std::mutex> lock(m_mutex);
		m_ends.push_back(entry);
		m_touches.erase(entry);
	}

	// The bodies whose contact points are kept; called between two steps.
	void watch(std::vector<uint32_t> iBodies) {
		m_watched = std::move(iBodies);
		std::ranges::sort(m_watched);
		m_touches.clear();
	}

	// The contact points of a watched body from its centre of mass; those not touching yet when none does.
	[[nodiscard]] auto getArms(const uint32_t iBody) const -> std::vector<math::vec3f> {
		std::vector<math::vec3f> touching;
		std::vector<math::vec3f> close;
		for (const auto& [entry, touch]: m_touches) {
			if (entry.bodyA != iBody && entry.bodyB != iBody)
				continue;
			const auto& arms = entry.bodyA == iBody ? touch.armsA : touch.armsB;
			auto& list = touch.depth > -g_TouchDistance ? touching : close;
			list.insert(list.end(), arms.begin(), arms.end());
		}
		return touching.empty() ? close : touching;
	}

	[[nodiscard]] auto take() -> BodyContacts {
		const auto convert = [](std::vector<Entry>& ioEntries) -> std::vector<BodyContact> {
			std::ranges::sort(ioEntries);
			std::vector<BodyContact> contacts;
			contacts.reserve(ioEntries.size());
			for (const auto& entry: ioEntries)
				contacts.push_back(
						{.bodyA = entry.bodyA, .shapeA = entry.shapeA, .bodyB = entry.bodyB, .shapeB = entry.shapeB});
			ioEntries.clear();
			return contacts;
		};
		std::ranges::sort(m_hits, {}, &Hit::entry);
		std::vector<BodyHit> hits;
		hits.reserve(m_hits.size());
		for (const auto& [entry, point, normal, speed, impulse]: m_hits)
			hits.push_back({.contact = {.bodyA = entry.bodyA,
										.shapeA = entry.shapeA,
										.bodyB = entry.bodyB,
										.shapeB = entry.shapeB},
							.point = point,
							.normal = normal,
							.speed = speed,
							.impulse = impulse});
		m_hits.clear();
		auto contacts = BodyContacts{.begins = convert(m_begins), .hits = std::move(hits), .ends = convert(m_ends)};
		return contacts;
	}

private:
	// Points of a contact from the centre of mass of each body, and how deep they are.
	struct Touch {
		float depth = 0.f;
		std::vector<math::vec3f> armsA;
		std::vector<math::vec3f> armsB;
	};

	// Jolt serialises the calls of a pair: the last collision step wins.
	void keepPoints(const JPH::Body& iBodyA, const JPH::Body& iBodyB, const JPH::ContactManifold& iManifold) {
		if (m_watched.empty() || iBodyA.IsSensor() || iBodyB.IsSensor())
			return;
		const Entry entry{.bodyA = iBodyA.GetID().GetIndexAndSequenceNumber(),
						  .shapeA = iManifold.mSubShapeID1.GetValue(),
						  .bodyB = iBodyB.GetID().GetIndexAndSequenceNumber(),
						  .shapeB = iManifold.mSubShapeID2.GetValue()};
		if (!std::ranges::binary_search(m_watched, entry.bodyA) && !std::ranges::binary_search(m_watched, entry.bodyB))
			return;
		const auto collect = [&iManifold](const JPH::Body& iBody, const auto& iPoints) -> std::vector<math::vec3f> {
			const auto base = JPH::Vec3(iManifold.mBaseOffset - iBody.GetCenterOfMassPosition());
			std::vector<math::vec3f> arms;
			arms.reserve(iPoints.size());
			for (const auto& point: iPoints) {
				const auto arm = base + point;
				arms.emplace_back(arm.GetX(), arm.GetY(), arm.GetZ());
			}
			return arms;
		};
		Touch touch{.depth = iManifold.mPenetrationDepth,
					.armsA = collect(iBodyA, iManifold.mRelativeContactPointsOn1),
					.armsB = collect(iBodyB, iManifold.mRelativeContactPointsOn2)};
		const std::scoped_lock<std::mutex> lock(m_mutex);
		m_touches.insert_or_assign(entry, std::move(touch));
	}

	// Gap under which two colliders touch, in metres.
	static constexpr float g_TouchDistance = 0.005f;
	// Bodies whose contact points are kept, sorted.
	std::vector<uint32_t> m_watched;
	// Contact points of the watched bodies.
	std::map<Entry, Touch> m_touches;
	// Guards the lists against concurrent jobs.
	std::mutex m_mutex;
	// Where and how hard a contact began.
	struct Hit {
		Entry entry;
		math::vec3f point;
		math::vec3f normal;
		float speed;
		float impulse;
	};

	// Begun contacts.
	std::vector<Entry> m_begins;
	// Where and how hard each begun contact began.
	std::vector<Hit> m_hits;
	// Ended contacts.
	std::vector<Entry> m_ends;
};

// Bodies woken up by Jolt's jobs, in any order; sorted when taken.
class ActivationCollector final : public JPH::BodyActivationListener {
public:
	void OnBodyActivated(const JPH::BodyID& iBody, const JPH::uint64 /*iUserData*/) override {
		const std::scoped_lock<std::mutex> lock(m_mutex);
		m_bodies.push_back(iBody.GetIndexAndSequenceNumber());
	}

	void OnBodyDeactivated(const JPH::BodyID& /*iBody*/, const JPH::uint64 /*iUserData*/) override {}

	[[nodiscard]] auto take() -> std::vector<uint32_t> {
		const std::scoped_lock<std::mutex> lock(m_mutex);
		auto bodies = std::exchange(m_bodies, {});
		std::ranges::sort(bodies);
		const auto [first, last] = std::ranges::unique(bodies);
		bodies.erase(first, last);
		return bodies;
	}

private:
	// Guards the list against concurrent jobs.
	std::mutex m_mutex;
	// Woken bodies.
	std::vector<uint32_t> m_bodies;
};

// A Jolt state as plain bytes: written by SaveState, read back by RestoreState.
class ByteRecorder final : public JPH::StateRecorder {
public:
	ByteRecorder() = default;

	explicit ByteRecorder(const std::span<const uint8_t> iBytes) : m_bytes{iBytes.begin(), iBytes.end()} {}

	void WriteBytes(const void* iData, const size_t iSize) override {
		const auto* bytes = static_cast<const uint8_t*>(iData);
		m_bytes.insert(m_bytes.end(), bytes, std::next(bytes, static_cast<std::ptrdiff_t>(iSize)));
	}

	void ReadBytes(void* oData, const size_t iSize) override {
		if (m_failed || iSize > m_bytes.size() - m_read) {
			m_failed = true;
			std::memset(oData, 0, iSize);
			return;
		}
		std::memcpy(oData, std::next(m_bytes.data(), static_cast<std::ptrdiff_t>(m_read)), iSize);
		m_read += iSize;
	}

	[[nodiscard]] auto IsEOF() const -> bool override { return m_read >= m_bytes.size(); }

	[[nodiscard]] auto IsFailed() const -> bool override { return m_failed; }

	[[nodiscard]] auto take() -> std::vector<uint8_t> { return std::move(m_bytes); }

private:
	// The state.
	std::vector<uint8_t> m_bytes;
	// Bytes read so far.
	size_t m_read = 0;
	// A read ran past the end.
	bool m_failed = false;
};

auto toBodyId(const uint32_t iBody) -> JPH::BodyID { return JPH::BodyID(iBody); }

auto toVec3(const math::vec2f& iVector) -> JPH::Vec3 { return {iVector.x(), iVector.y(), 0.f}; }

auto planeRotation(const float iAngle) -> JPH::Quat { return JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), iAngle); }

auto toAngle(const JPH::Quat& iRotation) -> float { return 2.f * JPH::ATan2(iRotation.GetZ(), iRotation.GetW()); }

auto toQuat(const math::vec4f& iRotation) -> JPH::Quat {
	return JPH::Quat(iRotation.x(), iRotation.y(), iRotation.z(), iRotation.w()).Normalized();
}

auto fromQuat(const JPH::Quat& iRotation) -> math::vec4f {
	return {iRotation.GetX(), iRotation.GetY(), iRotation.GetZ(), iRotation.GetW()};
}

auto wrapAngle(const float iAngle) -> float {
	if (iAngle > JPH::JPH_PI)
		return iAngle - 2.f * JPH::JPH_PI;
	if (iAngle < -JPH::JPH_PI)
		return iAngle + 2.f * JPH::JPH_PI;
	return iAngle;
}

auto makeBox(const BodyBox& iBox, const float iDensity) -> JPH::Ref<JPH::BoxShapeSettings> {
	const JPH::Vec3 half{std::max(iBox.halfExtents.x(), g_MinHalfExtent),
						 std::max(iBox.halfExtents.y(), g_MinHalfExtent), g_HalfDepth};
	auto settings = JPH::Ref<JPH::BoxShapeSettings>(
			new JPH::BoxShapeSettings(half, std::min(JPH::cDefaultConvexRadius, half.ReduceMin() * 0.5f)));
	settings->mDensity = iDensity;
	return settings.GetPtr();
}

// Jolt settings are reference counted: the Ref takes what `new` returns.
template<typename T, typename... Args>
auto makeConvex(Args&&... iArgs) -> JPH::Ref<JPH::ConvexShapeSettings> {
	return JPH::Ref<JPH::ConvexShapeSettings>(new T(std::forward<Args>(iArgs)...));
}

// Radius and half height of the cylinder part of a capsule; a capsule no taller than wide is a sphere (0).
auto capsuleOf(const math::vec3f& iSize) -> std::pair<float, float> {
	const float radius = std::max(iSize.x() * 0.5f, g_MinHalfExtent);
	return {radius, std::max(iSize.y() * 0.5f - radius, 0.f)};
}

auto makeMeshShape(const BodyDescription& iDescription) -> JPH::Ref<JPH::ShapeSettings> {
	JPH::VertexList vertices;
	vertices.reserve(iDescription.meshVertices.size());
	for (const auto& vertex: iDescription.meshVertices) vertices.push_back({vertex.x(), vertex.y(), vertex.z()});
	JPH::IndexedTriangleList triangles;
	triangles.reserve(iDescription.meshIndices.size() / 3);
	for (size_t i = 0; i + 2 < iDescription.meshIndices.size(); i += 3)
		triangles.push_back(JPH::IndexedTriangle(iDescription.meshIndices[i], iDescription.meshIndices[i + 1],
												 iDescription.meshIndices[i + 2]));
	auto settings =
			JPH::Ref<JPH::MeshShapeSettings>(new JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)));
	return settings.GetPtr();
}

auto makeHull(const BodyDescription& iDescription) -> JPH::Ref<JPH::ConvexShapeSettings> {
	JPH::Array<JPH::Vec3> points;
	points.reserve(iDescription.meshVertices.size());
	for (const auto& vertex: iDescription.meshVertices) points.push_back({vertex.x(), vertex.y(), vertex.z()});
	return makeConvex<JPH::ConvexHullShapeSettings>(points);
}

auto makeSingleShape(const BodyDescription& iDescription, const float iDensity) -> JPH::Ref<JPH::ShapeSettings> {
	const bool space = iDescription.dimension == scene::SceneBody::Dimension::Space;
	// Jolt has no mass for a triangle mesh: a dynamic body takes the hull of its mesh.
	if (iDescription.shape == scene::SceneBody::Shape::Mesh && iDescription.type != scene::SceneBody::BodyType::Dynamic)
		return makeMeshShape(iDescription);
	JPH::Ref<JPH::ConvexShapeSettings> settings;
	switch (iDescription.shape) {
		case scene::SceneBody::Shape::ConvexHull:
		case scene::SceneBody::Shape::Mesh:
			settings = makeHull(iDescription);
			break;
		case scene::SceneBody::Shape::Box:
			{
				const JPH::Vec3 half{std::max(iDescription.size.x() * 0.5f, g_MinHalfExtent),
									 std::max(iDescription.size.y() * 0.5f, g_MinHalfExtent),
									 space ? std::max(iDescription.size.z() * 0.5f, g_MinHalfExtent) : g_HalfDepth};
				settings = makeConvex<JPH::BoxShapeSettings>(
						half, std::min(JPH::cDefaultConvexRadius, half.ReduceMin() * 0.5f));
				break;
			}
		case scene::SceneBody::Shape::Sphere:
			settings = makeConvex<JPH::SphereShapeSettings>(std::max(iDescription.size.x() * 0.5f, g_MinHalfExtent));
			break;
		case scene::SceneBody::Shape::Capsule:
			{
				const auto [radius, halfHeight] = capsuleOf(iDescription.size);
				if (halfHeight > 0.f)
					settings = makeConvex<JPH::CapsuleShapeSettings>(halfHeight, radius);
				else
					settings = makeConvex<JPH::SphereShapeSettings>(radius);
				break;
			}
		case scene::SceneBody::Shape::Cylinder:
			{
				const float radius = std::max(iDescription.size.x() * 0.5f, g_MinHalfExtent);
				const float halfHeight = std::max(iDescription.size.y() * 0.5f, g_MinHalfExtent);
				settings = makeConvex<JPH::CylinderShapeSettings>(
						halfHeight, radius, std::min(JPH::cDefaultConvexRadius, std::min(radius, halfHeight) * 0.5f));
				break;
			}
	}
	settings->mDensity = iDensity;
	return settings.GetPtr();
}

// The collider of one body at a density, without its parts.
auto makeShapeAtDensity(const BodyDescription& iDescription, const float iDensity) -> JPH::Ref<JPH::ShapeSettings> {
	const float density = std::max(iDensity, g_MinDensity);
	if (iDescription.boxes.empty())
		return makeSingleShape(iDescription, density);
	if (iDescription.boxes.size() == 1 && iDescription.boxes.front().offset == math::vec2f{0.f, 0.f})
		return makeBox(iDescription.boxes.front(), density).GetPtr();
	auto compound = JPH::Ref<JPH::StaticCompoundShapeSettings>(new JPH::StaticCompoundShapeSettings);
	for (const auto& box: iDescription.boxes)
		compound->AddShape(toVec3(box.offset), JPH::Quat::sIdentity(), makeBox(box, density));
	return compound.GetPtr();
}

// The collider of one body, without its parts: an explicit mass scales the density of its natural shape.
auto makeOwnShape(const BodyDescription& iDescription) -> JPH::Ref<JPH::ShapeSettings> {
	if (!iDescription.mass || *iDescription.mass <= 0.f)
		return makeShapeAtDensity(iDescription, iDescription.density);
	const auto shape = makeShapeAtDensity(iDescription, iDescription.density)->Create();
	const float naturalMass = shape.IsValid() ? shape.Get()->GetMassProperties().mMass : 0.f;
	if (naturalMass <= 0.f)
		return makeShapeAtDensity(iDescription, iDescription.density);
	return makeShapeAtDensity(iDescription,
							  std::max(iDescription.density, g_MinDensity) * *iDescription.mass / naturalMass);
}

auto makeShape(const BodyDescription& iDescription) -> JPH::ShapeSettings::ShapeResult {
	if (iDescription.parts.empty())
		return makeOwnShape(iDescription)->Create();
	const bool space = iDescription.dimension == scene::SceneBody::Dimension::Space;
	JPH::StaticCompoundShapeSettings compound;
	compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), makeOwnShape(iDescription));
	for (const auto& part: iDescription.parts) {
		const auto& [position, rotation] = part.spacePose;
		compound.AddShape(space ? JPH::Vec3(position.x(), position.y(), position.z()) : toVec3(part.pose.position),
						  space ? toQuat(rotation) : planeRotation(part.pose.angle), makeOwnShape(part));
	}
	return compound.Create();
}

// A round 2D body weighs its density times its area, like a box of unit depth, not times its volume.
auto planeMass(const BodyDescription& iDescription) -> std::optional<float> {
	if (iDescription.mass && iDescription.parts.empty() && iDescription.dimension == scene::SceneBody::Dimension::Plane)
		return iDescription.mass;
	if (iDescription.dimension != scene::SceneBody::Dimension::Plane || !iDescription.boxes.empty() ||
		!iDescription.parts.empty() || iDescription.shape == scene::SceneBody::Shape::Box ||
		iDescription.shape == scene::SceneBody::Shape::ConvexHull ||
		iDescription.shape == scene::SceneBody::Shape::Mesh)
		return std::nullopt;
	if (iDescription.shape == scene::SceneBody::Shape::Cylinder)
		return std::max(iDescription.density, g_MinDensity) * std::max(iDescription.size.x(), 2.f * g_MinHalfExtent) *
			   std::max(iDescription.size.y(), 2.f * g_MinHalfExtent);
	const auto [radius, halfHeight] = iDescription.shape == scene::SceneBody::Shape::Capsule
											  ? capsuleOf(iDescription.size)
											  : std::pair{std::max(iDescription.size.x() * 0.5f, g_MinHalfExtent), 0.f};
	return std::max(iDescription.density, g_MinDensity) * (JPH::JPH_PI * radius * radius + 4.f * radius * halfHeight);
}

auto toMotionType(const scene::SceneBody::BodyType iType) -> JPH::EMotionType {
	switch (iType) {
		case scene::SceneBody::BodyType::Static:
			return JPH::EMotionType::Static;
		case scene::SceneBody::BodyType::Dynamic:
			return JPH::EMotionType::Dynamic;
		case scene::SceneBody::BodyType::Kinematic:
			return JPH::EMotionType::Kinematic;
	}
	return JPH::EMotionType::Static;
}

}// namespace

struct JoltWorld::Impl {
	Impl(const Impl&) = delete;

	Impl(Impl&&) = delete;

	auto operator=(const Impl&) -> Impl& = delete;

	auto operator=(Impl&&) -> Impl& = delete;

	explicit Impl(SolverTaskPool* ipPool) {
		system = mkUniq<JPH::PhysicsSystem>();
		system->Init(g_MaxBodies, 0, g_MaxBodyPairs, g_MaxContactConstraints, broadPhaseLayers, broadPhaseFilter,
					 pairFilter);
		system->SetGravity({0.f, -9.81f, 0.f});
		system->SetContactListener(&contacts);
		system->SetBodyActivationListener(&activations);
		if (ipPool != nullptr) {
			auto pooled = mkUniq<TaskflowJobSystem>(*ipPool);
			pooledJobs = pooled.get();
			jobs = std::move(pooled);
		} else
			jobs = mkUniq<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
	}

	~Impl() {
		characters.clear();
		for (const auto& vehicle: vehicles | std::views::values) removeVehicle(vehicle);
		for (const auto& joint: joints | std::views::values) system->RemoveConstraint(joint);
		auto& bodyInterface = system->GetBodyInterfaceNoLock();
		JPH::BodyIDVector ids;
		system->GetBodies(ids);
		for (const auto id: ids) {
			if (bodyInterface.IsAdded(id))
				bodyInterface.RemoveBody(id);
			bodyInterface.DestroyBody(id);
		}
	}

	[[nodiscard]] auto bodies() const -> JPH::BodyInterface& { return system->GetBodyInterfaceNoLock(); }

	// A vehicle: its constraint (also a step listener), the ray test of its wheels, its body and its forward.
	struct VehicleEntry {
		JPH::Ref<JPH::VehicleConstraint> constraint;
		JPH::Ref<JPH::VehicleCollisionTester> tester;
		JPH::BodyID body;
		JPH::Vec3 forward;
	};

	void removeVehicle(const VehicleEntry& iVehicle) const {
		system->RemoveStepListener(iVehicle.constraint);
		system->RemoveConstraint(iVehicle.constraint);
	}

	// Jolt registered for the whole life of the world: built first, destroyed last.
	JoltRuntime runtime;
	// Broad-phase tree of each object layer.
	BroadPhaseLayers broadPhaseLayers;
	// Which object layer meets which tree.
	BroadPhaseFilter broadPhaseFilter;
	// Which object layers collide.
	LayerPairFilter pairFilter;
	// Contacts reported during the steps.
	ContactCollector contacts;
	// Bodies woken up since the last step.
	ActivationCollector activations;
	// Scratch memory of a step.
	JPH::TempAllocatorImpl temp{g_TempAllocatorBytes};
	// Jobs of a step.
	uniq<JPH::JobSystem> jobs;
	// The same jobs when they run on a pool, null when the step runs alone.
	TaskflowJobSystem* pooledJobs = nullptr;
	// The simulated world, destroyed before the jobs and the listener it uses.
	uniq<JPH::PhysicsSystem> system;
	// The broad phase is built once, before the first step, over the bodies of the loaded scene.
	bool isFirstStep = true;
	// Joints by id, removed before the world.
	std::map<uint32_t, JPH::Ref<JPH::TwoBodyConstraint>> joints;
	// Id of the next joint.
	uint32_t nextJoint = 1;
	// Vehicles by id, removed before the joints and the bodies.
	std::map<uint32_t, VehicleEntry> vehicles;
	// Id of the next vehicle.
	uint32_t nextVehicle = 1;
	// Dynamic bodies taken out of the solver.
	std::unordered_set<uint32_t> frozen;
	// Characters by id, destroyed before the world.
	std::map<uint32_t, JPH::Ref<JPH::CharacterVirtual>> characters;
	// Id of the next character.
	uint32_t nextCharacter = 1;
};

JoltWorld::JoltWorld(SolverTaskPool* ipPool) : mp_impl{mkUniq<Impl>(ipPool)} {}

JoltWorld::~JoltWorld() = default;

auto JoltWorld::createBody(const BodyDescription& iDescription) -> std::optional<uint32_t> {
	const auto shape = makeShape(iDescription);
	if (shape.HasError()) {
		OWL_CORE_WARN("Physics: Invalid collider ({}), body not created.", shape.GetError().c_str())
		return std::nullopt;
	}
	const auto motion = toMotionType(iDescription.type);
	const bool space = iDescription.dimension == scene::SceneBody::Dimension::Space;
	const auto& [spacePosition, spaceRotation] = iDescription.spacePose;
	JPH::BodyCreationSettings settings(
			shape.Get(),
			space ? JPH::RVec3(spacePosition.x(), spacePosition.y(), spacePosition.z())
				  : JPH::RVec3(toVec3(iDescription.pose.position)),
			space ? toQuat(spaceRotation) : planeRotation(iDescription.pose.angle), motion,
			toObjectLayer(iDescription.layer, motion != JPH::EMotionType::Static, iDescription.mask));
	if (motion != JPH::EMotionType::Static) {
		constexpr auto planeTranslation = JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY;
		if (space)
			settings.mAllowedDOFs = iDescription.fixedRotation ? planeTranslation | JPH::EAllowedDOFs::TranslationZ
															   : JPH::EAllowedDOFs::All;
		else
			settings.mAllowedDOFs = iDescription.fixedRotation ? planeTranslation : JPH::EAllowedDOFs::Plane2D;
	}
	if (const auto mass = planeMass(iDescription); mass) {
		settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
		settings.mMassPropertiesOverride.mMass = *mass;
	}
	// Jolt has no mass for a triangle mesh; a kinematic body is never pushed, any mass will do.
	if (motion == JPH::EMotionType::Kinematic && iDescription.shape == scene::SceneBody::Shape::Mesh) {
		settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
		settings.mMassPropertiesOverride.mMass = 1.f;
		settings.mMassPropertiesOverride.mInertia = JPH::Mat44::sIdentity();
	}
	if (motion == JPH::EMotionType::Dynamic) {
		settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
		// A body sliding over a row of tilemap cells must not catch on the edges between two cells.
		settings.mEnhancedInternalEdgeRemoval = true;
	}
	settings.mIsSensor = iDescription.sensor;
	settings.mCollideKinematicVsNonDynamic = iDescription.sensor && iDescription.detectsAll;
	settings.mFriction = iDescription.friction;
	settings.mRestitution = iDescription.restitution;
	settings.mLinearDamping = 0.f;
	settings.mAngularDamping = 0.f;
	// Jolt caps a body at 500 m/s by default, below the speed of an orbit.
	settings.mMaxLinearVelocity = g_MaxLinearVelocity;
	const JPH::BodyID id = mp_impl->bodies().CreateAndAddBody(
			settings, motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
	if (id.IsInvalid()) {
		OWL_CORE_WARN("Physics: World full ({} bodies), body not created.", g_MaxBodies)
		return std::nullopt;
	}
	return id.GetIndexAndSequenceNumber();
}

void JoltWorld::destroyBody(const uint32_t iBody) {
	auto& bodies = mp_impl->bodies();
	const auto id = toBodyId(iBody);
	if (!bodies.IsAdded(id))
		return;
	mp_impl->frozen.erase(iBody);
	std::erase_if(mp_impl->vehicles, [this, id](const auto& iEntry) -> bool {
		if (iEntry.second.body != id)
			return false;
		mp_impl->removeVehicle(iEntry.second);
		return true;
	});
	std::erase_if(mp_impl->joints, [this, id](const auto& iEntry) -> bool {
		if (iEntry.second->GetBody1()->GetID() != id && iEntry.second->GetBody2()->GetID() != id)
			return false;
		mp_impl->system->RemoveConstraint(iEntry.second);
		return true;
	});
	// What rested on the body must fall once it is gone, as it would if its support moved.
	auto bounds = bodies.GetTransformedShape(id).GetWorldSpaceBounds();
	bounds.ExpandBy(JPH::Vec3::sReplicate(g_WakeMargin));
	bodies.ActivateBodiesInAABox(bounds, {}, {});
	bodies.RemoveBody(id);
	bodies.DestroyBody(id);
}

void JoltWorld::addForce(const uint32_t iBody, const math::vec3f& iForce, const std::optional<math::vec3f>& iPoint) {
	const JPH::Vec3 force{iForce.x(), iForce.y(), iForce.z()};
	if (iPoint)
		mp_impl->bodies().AddForce(toBodyId(iBody), force, JPH::RVec3(iPoint->x(), iPoint->y(), iPoint->z()));
	else
		mp_impl->bodies().AddForce(toBodyId(iBody), force);
}

void JoltWorld::addTorque(const uint32_t iBody, const math::vec3f& iTorque) {
	mp_impl->bodies().AddTorque(toBodyId(iBody), {iTorque.x(), iTorque.y(), iTorque.z()});
}

auto JoltWorld::getPointVelocity(const uint32_t iBody, const math::vec3f& iPoint) const -> math::vec3f {
	const auto velocity =
			mp_impl->bodies().GetPointVelocity(toBodyId(iBody), JPH::RVec3(iPoint.x(), iPoint.y(), iPoint.z()));
	return {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

auto JoltWorld::setShape(const uint32_t iBody, const BodyDescription& iDescription) -> bool {
	const auto shape = makeShape(iDescription);
	if (shape.HasError()) {
		OWL_CORE_WARN("Physics: Invalid collider ({}), body shape kept.", shape.GetError().c_str())
		return false;
	}
	const auto id = toBodyId(iBody);
	mp_impl->bodies().SetShape(id, shape.Get(), true, JPH::EActivation::Activate);
	if (const auto mass = planeMass(iDescription); mass) {
		const JPH::BodyLockWrite lock(mp_impl->system->GetBodyLockInterfaceNoLock(), id);
		if (lock.Succeeded() && lock.GetBody().IsDynamic()) {
			auto properties = shape.Get()->GetMassProperties();
			properties.ScaleToMass(*mass);
			auto* motion = lock.GetBody().GetMotionProperties();
			motion->SetMassProperties(motion->GetAllowedDOFs(), properties);
		}
	}
	return true;
}

auto JoltWorld::setColliderMasses(const uint32_t iBody, const std::span<const std::optional<float>> iMasses) -> bool {
	const auto id = toBodyId(iBody);
	JPH::RefConst<JPH::Shape> current;
	{
		const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), id);
		if (!lock.Succeeded() || !lock.GetBody().IsDynamic())
			return false;
		current = lock.GetBody().GetShape();
	}
	JPH::RefConst<JPH::Shape> inner = current;
	if (inner->GetSubType() == JPH::EShapeSubType::OffsetCenterOfMass)
		inner = static_cast<const JPH::OffsetCenterOfMassShape&>(*inner).GetInnerShape();
	JPH::MassProperties properties;
	JPH::Vec3 centre = JPH::Vec3::sZero();
	if (iMasses.size() == 1) {
		if (!iMasses.front() || !(*iMasses.front() > 0.f))
			return false;
		properties = inner->GetMassProperties();
		properties.ScaleToMass(*iMasses.front());
	} else {
		if (inner->GetSubType() != JPH::EShapeSubType::StaticCompound)
			return false;
		const auto& subShapes = static_cast<const JPH::CompoundShape&>(*inner).GetSubShapes();
		if (subShapes.size() != iMasses.size())
			return false;
		std::vector<JPH::MassProperties> children;
		children.reserve(subShapes.size());
		float total = 0.f;
		for (size_t i = 0; i < subShapes.size(); ++i) {
			auto child = subShapes[i].mShape->GetMassProperties();
			if (iMasses[i] && *iMasses[i] > 0.f)
				child.ScaleToMass(*iMasses[i]);
			total += child.mMass;
			centre += subShapes[i].GetPositionCOM() * child.mMass;
			children.push_back(child);
		}
		if (!(total > 0.f))
			return false;
		centre /= total;
		// Summed as `CompoundShape::GetMassProperties` does, around the new centre of mass.
		properties.mMass = total;
		properties.mInertia = JPH::Mat44::sZero();
		for (size_t i = 0; i < subShapes.size(); ++i) {
			children[i].Rotate(JPH::Mat44::sRotation(subShapes[i].GetRotation()));
			children[i].Translate(subShapes[i].GetPositionCOM() - centre);
			properties.mInertia += children[i].mInertia;
		}
		properties.mInertia.SetColumn4(3, JPH::Vec4(0.f, 0.f, 0.f, 1.f));
	}
	const JPH::RefConst<JPH::Shape> shape =
			centre.IsNearZero(0.f) ? inner : new JPH::OffsetCenterOfMassShape(inner, centre);
	mp_impl->bodies().SetShape(id, shape, false, JPH::EActivation::Activate);
	const JPH::BodyLockWrite lock(mp_impl->system->GetBodyLockInterfaceNoLock(), id);
	if (!lock.Succeeded())
		return false;
	auto* motion = lock.GetBody().GetMotionProperties();
	motion->SetMassProperties(motion->GetAllowedDOFs(), properties);
	return true;
}

namespace {

auto fromVec3(const JPH::Vec3& iVector) -> math::vec3f { return {iVector.GetX(), iVector.GetY(), iVector.GetZ()}; }

// The colliders of an assembly and the offset of its centre of mass, null for a body with a single collider.
auto findCompound(const JPH::Shape* iShape) -> std::pair<const JPH::CompoundShape*, JPH::Vec3> {
	JPH::Vec3 offset = JPH::Vec3::sZero();
	if (iShape->GetSubType() == JPH::EShapeSubType::OffsetCenterOfMass) {
		const auto& shifted = static_cast<const JPH::OffsetCenterOfMassShape&>(*iShape);
		offset = shifted.GetOffset();
		iShape = shifted.GetInnerShape();
	}
	if (iShape->GetSubType() != JPH::EShapeSubType::StaticCompound)
		return {nullptr, offset};
	return {static_cast<const JPH::CompoundShape*>(iShape), offset};
}

}// namespace

auto JoltWorld::readColliders(const uint32_t iBody, const std::span<const std::optional<float>> iMasses,
							  std::vector<ColliderMass>& oColliders) const -> bool {
	oColliders.clear();
	const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded())
		return false;
	const JPH::Quat turn = lock.GetBody().GetRotation();
	const auto [compound, offset] = findCompound(lock.GetBody().GetShape());
	if (compound == nullptr || compound->GetSubShapes().size() != iMasses.size())
		return false;
	oColliders.reserve(iMasses.size());
	for (size_t i = 0; i < iMasses.size(); ++i) {
		const auto& child = compound->GetSubShapes()[i];
		const JPH::Quat rotation = child.GetRotation();
		const JPH::Vec3 centre = child.GetPositionCOM() - offset;
		auto properties = child.mShape->GetMassProperties();
		if (iMasses[i] && *iMasses[i] > 0.f)
			properties.ScaleToMass(*iMasses[i]);
		properties.Rotate(JPH::Mat44::sRotation(turn * rotation));
		const auto& inertia = properties.mInertia;
		oColliders.push_back({.mass = properties.mMass,
							  .centre = fromVec3(turn * centre),
							  .place = fromVec3(turn * (centre - rotation * child.mShape->GetCenterOfMass())),
							  .inertia = {fromVec3(inertia.GetColumn3(0)), fromVec3(inertia.GetColumn3(1)),
										  fromVec3(inertia.GetColumn3(2))}});
	}
	return true;
}

auto JoltWorld::getPendingLoad(const uint32_t iBody) const -> PendingLoad {
	const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded() || !lock.GetBody().IsDynamic())
		return {};
	const auto& body = lock.GetBody();
	return {.force = fromVec3(body.GetAccumulatedForce()),
			.torque = fromVec3(body.GetAccumulatedTorque()),
			.gravity = fromVec3(mp_impl->system->GetGravity() * body.GetMotionProperties()->GetGravityFactor())};
}

void JoltWorld::watchContacts(std::vector<uint32_t> iBodies) { mp_impl->contacts.watch(std::move(iBodies)); }

auto JoltWorld::getContactArms(const uint32_t iBody) const -> std::vector<math::vec3f> {
	return mp_impl->contacts.getArms(iBody);
}

auto JoltWorld::getNearestCollider(const uint32_t iBody, const math::vec3f& iArm) const -> uint32_t {
	const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded())
		return 0;
	const auto [compound, offset] = findCompound(lock.GetBody().GetShape());
	if (compound == nullptr)
		return 0;
	const JPH::Vec3 point = lock.GetBody().GetRotation().Conjugated() * JPH::Vec3(iArm.x(), iArm.y(), iArm.z());
	uint32_t nearest = 0;
	float best = std::numeric_limits<float>::max();
	const auto& children = compound->GetSubShapes();
	for (uint32_t i = 0; i < static_cast<uint32_t>(children.size()); ++i) {
		const JPH::Vec3 place = point + offset - children[i].GetPositionCOM();
		const JPH::Vec3 local = children[i].GetRotation().Conjugated() * place;
		if (const float distance = children[i].mShape->GetLocalBounds().GetSqDistanceTo(local); distance < best) {
			best = distance;
			nearest = i;
		}
	}
	return nearest;
}

auto JoltWorld::getMass(const uint32_t iBody) const -> float {
	const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded() || (!lock.GetBody().IsDynamic() && !mp_impl->frozen.contains(iBody)))
		return 0.f;
	const float inverse = lock.GetBody().GetMotionPropertiesUnchecked()->GetInverseMassUnchecked();
	return inverse > 0.f ? 1.f / inverse : 0.f;
}

auto JoltWorld::getLargestInverseInertia(const uint32_t iBody) const -> float {
	const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded() || !lock.GetBody().IsDynamic())
		return 0.f;
	const auto inverse = lock.GetBody().GetMotionProperties()->GetInverseInertiaDiagonal();
	return std::max({inverse.GetX(), inverse.GetY(), inverse.GetZ()});
}

auto JoltWorld::getCenterOfMass(const uint32_t iBody) const -> math::vec3f {
	const auto centre = mp_impl->bodies().GetCenterOfMassPosition(toBodyId(iBody));
	return {static_cast<float>(centre.GetX()), static_cast<float>(centre.GetY()), static_cast<float>(centre.GetZ())};
}

auto JoltWorld::getBounds(const uint32_t iBody) const -> std::pair<math::vec3f, math::vec3f> {
	const auto bounds = mp_impl->bodies().GetTransformedShape(toBodyId(iBody)).GetWorldSpaceBounds();
	if (!bounds.IsValid())
		return {getSpacePose(iBody).position, {0.f, 0.f, 0.f}};
	const auto centre = bounds.GetCenter();
	const auto extent = bounds.GetExtent();
	return {{static_cast<float>(centre.GetX()), static_cast<float>(centre.GetY()), static_cast<float>(centre.GetZ())},
			{extent.GetX(), extent.GetY(), extent.GetZ()}};
}

void JoltWorld::setSolverIterations(const uint32_t iVelocitySteps, const uint32_t iPositionSteps) {
	auto settings = mp_impl->system->GetPhysicsSettings();
	settings.mNumVelocitySteps = std::max(iVelocitySteps, 1u);
	settings.mNumPositionSteps = std::max(iPositionSteps, 1u);
	mp_impl->system->SetPhysicsSettings(settings);
}

void JoltWorld::step(const float iSeconds, const uint32_t iCollisionSteps) {
	if (std::exchange(mp_impl->isFirstStep, false))
		mp_impl->system->OptimizeBroadPhase();
	const auto error = mp_impl->system->Update(iSeconds, static_cast<int>(std::max(iCollisionSteps, 1u)),
											   &mp_impl->temp, mp_impl->jobs.get());
	if (mp_impl->pooledJobs != nullptr)
		mp_impl->pooledJobs->reclaim();
	if (error != JPH::EPhysicsUpdateError::None)
		OWL_CORE_WARN_ONCE("Physics: Step overflowed the world limits (error {:#x}).", static_cast<uint32_t>(error))
}

auto JoltWorld::saveState() const -> std::vector<uint8_t> {
	ByteRecorder recorder;
	mp_impl->system->SaveState(recorder);
	return recorder.take();
}

auto JoltWorld::restoreState(const std::span<const uint8_t> iState) -> bool {
	ByteRecorder recorder{iState};
	return mp_impl->system->RestoreState(recorder) && !recorder.IsFailed() && recorder.IsEOF();
}

auto JoltWorld::takeContacts() -> BodyContacts { return mp_impl->contacts.take(); }

auto JoltWorld::takeActivatedBodies() -> std::vector<uint32_t> { return mp_impl->activations.take(); }

auto JoltWorld::getPose(const uint32_t iBody) const -> BodyPose {
	JPH::RVec3 position;
	JPH::Quat rotation;
	mp_impl->bodies().GetPositionAndRotation(toBodyId(iBody), position, rotation);
	return {.position = {position.GetX(), position.GetY()}, .angle = wrapAngle(toAngle(rotation))};
}

void JoltWorld::setPose(const uint32_t iBody, const BodyPose& iPose) {
	mp_impl->bodies().SetPositionAndRotation(toBodyId(iBody), JPH::RVec3(toVec3(iPose.position)),
											 planeRotation(iPose.angle), JPH::EActivation::Activate);
}

void JoltWorld::shiftQuietly(const uint32_t iBody, const math::vec3f& iShift) {
	auto& bodies = mp_impl->bodies();
	const auto id = toBodyId(iBody);
	bodies.SetPosition(id, bodies.GetPosition(id) - JPH::RVec3(iShift.x(), iShift.y(), iShift.z()),
					   JPH::EActivation::DontActivate);
}

auto JoltWorld::getLinearVelocity(const uint32_t iBody) const -> math::vec2f {
	const auto velocity = mp_impl->bodies().GetLinearVelocity(toBodyId(iBody));
	return {velocity.GetX(), velocity.GetY()};
}

void JoltWorld::setLinearVelocity(const uint32_t iBody, const math::vec2f& iVelocity) {
	mp_impl->bodies().SetLinearVelocity(toBodyId(iBody), toVec3(iVelocity));
}

auto JoltWorld::getAngularVelocity(const uint32_t iBody) const -> float {
	return mp_impl->bodies().GetAngularVelocity(toBodyId(iBody)).GetZ();
}

void JoltWorld::setAngularVelocity(const uint32_t iBody, const float iVelocity) {
	mp_impl->bodies().SetAngularVelocity(toBodyId(iBody), {0.f, 0.f, iVelocity});
}

void JoltWorld::addImpulse(const uint32_t iBody, const math::vec2f& iImpulse) {
	mp_impl->bodies().AddImpulse(toBodyId(iBody), toVec3(iImpulse));
}

void JoltWorld::setGravityFactor(const uint32_t iBody, const float iFactor) {
	auto& bodies = mp_impl->bodies();
	bodies.SetGravityFactor(toBodyId(iBody), iFactor);
	bodies.ActivateBody(toBodyId(iBody));
}

auto JoltWorld::getGravityFactor(const uint32_t iBody) const -> float {
	return mp_impl->bodies().GetGravityFactor(toBodyId(iBody));
}

void JoltWorld::setGravity(const math::vec3f& iGravity) {
	mp_impl->system->SetGravity({iGravity.x(), iGravity.y(), iGravity.z()});
}

void JoltWorld::accelerate(const uint32_t iBody, const math::vec3f& iAcceleration) {
	const JPH::BodyLockWrite lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded() || !lock.GetBody().IsDynamic())
		return;
	auto& body = lock.GetBody();
	const float inverseMass = body.GetMotionProperties()->GetInverseMass();
	if (inverseMass <= 0.f)
		return;
	body.AddForce(JPH::Vec3(iAcceleration.x(), iAcceleration.y(), iAcceleration.z()) / inverseMass);
}

void JoltWorld::sleep(const uint32_t iBody) { mp_impl->bodies().DeactivateBody(toBodyId(iBody)); }

void JoltWorld::setSpaceMotion(const uint32_t iBody, const math::vec3f& iPosition, const math::vec3f& iVelocity) {
	auto& bodies = mp_impl->bodies();
	const auto id = toBodyId(iBody);
	bodies.SetPosition(id, JPH::RVec3(iPosition.x(), iPosition.y(), iPosition.z()), JPH::EActivation::DontActivate);
	if (bodies.IsActive(id))
		bodies.SetLinearVelocity(id, {iVelocity.x(), iVelocity.y(), iVelocity.z()});
}

auto JoltWorld::isAwake(const uint32_t iBody) const -> bool { return mp_impl->bodies().IsActive(toBodyId(iBody)); }

auto JoltWorld::getColliderOf(const uint32_t iBody, const uint32_t iSubShape) const -> std::optional<uint32_t> {
	const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), toBodyId(iBody));
	if (!lock.Succeeded())
		return std::nullopt;
	const JPH::Shape* shape = lock.GetBody().GetShape();
	if (shape->GetSubType() == JPH::EShapeSubType::OffsetCenterOfMass)
		shape = static_cast<const JPH::OffsetCenterOfMassShape&>(*shape).GetInnerShape();
	if (shape->GetSubType() != JPH::EShapeSubType::StaticCompound)
		return std::nullopt;
	JPH::SubShapeID id;
	id.SetValue(iSubShape);
	JPH::SubShapeID remainder;
	return static_cast<const JPH::CompoundShape&>(*shape).GetSubShapeIndexFromID(id, remainder);
}

void JoltWorld::wake(const uint32_t iBody) { mp_impl->bodies().ActivateBody(toBodyId(iBody)); }

auto JoltWorld::getSpacePose(const uint32_t iBody) const -> SpacePose {
	JPH::RVec3 position;
	JPH::Quat rotation;
	mp_impl->bodies().GetPositionAndRotation(toBodyId(iBody), position, rotation);
	return {.position = {position.GetX(), position.GetY(), position.GetZ()}, .rotation = fromQuat(rotation)};
}

void JoltWorld::freeze(const uint32_t iBody) {
	if (!isDynamic(iBody))
		return;
	mp_impl->bodies().SetMotionType(toBodyId(iBody), JPH::EMotionType::Kinematic, JPH::EActivation::DontActivate);
	mp_impl->frozen.insert(iBody);
}

void JoltWorld::unfreeze(const uint32_t iBody) {
	if (mp_impl->frozen.erase(iBody) > 0)
		mp_impl->bodies().SetMotionType(toBodyId(iBody), JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
}

auto JoltWorld::isDynamic(const uint32_t iBody) const -> bool {
	return mp_impl->bodies().IsAdded(toBodyId(iBody)) &&
		   mp_impl->bodies().GetMotionType(toBodyId(iBody)) == JPH::EMotionType::Dynamic;
}

void JoltWorld::moveKinematic(const uint32_t iBody, const SpacePose& iPose, const float iSeconds) {
	if (iSeconds <= 0.f)
		return;
	mp_impl->bodies().MoveKinematic(toBodyId(iBody),
									JPH::RVec3(iPose.position.x(), iPose.position.y(), iPose.position.z()),
									toQuat(iPose.rotation), iSeconds);
}

void JoltWorld::setSpacePose(const uint32_t iBody, const SpacePose& iPose) {
	auto& bodies = mp_impl->bodies();
	const auto id = toBodyId(iBody);
	const bool isStatic = bodies.GetMotionType(id) == JPH::EMotionType::Static;
	// A static body does not wake what rests on it: the bodies around where it was and where it goes are woken.
	auto bounds = isStatic ? bodies.GetTransformedShape(id).GetWorldSpaceBounds() : JPH::AABox{};
	bodies.SetPositionAndRotation(id, JPH::RVec3(iPose.position.x(), iPose.position.y(), iPose.position.z()),
								  toQuat(iPose.rotation), JPH::EActivation::Activate);
	if (!isStatic)
		return;
	bounds.Encapsulate(bodies.GetTransformedShape(id).GetWorldSpaceBounds());
	bounds.ExpandBy(JPH::Vec3::sReplicate(g_WakeMargin));
	bodies.ActivateBodiesInAABox(bounds, {}, {});
}

auto JoltWorld::getSpaceVelocity(const uint32_t iBody) const -> math::vec3f {
	const auto velocity = mp_impl->bodies().GetLinearVelocity(toBodyId(iBody));
	return {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

void JoltWorld::setSpaceVelocity(const uint32_t iBody, const math::vec3f& iVelocity) {
	mp_impl->bodies().SetLinearVelocity(toBodyId(iBody), {iVelocity.x(), iVelocity.y(), iVelocity.z()});
}

void JoltWorld::addSpaceImpulse(const uint32_t iBody, const math::vec3f& iImpulse) {
	mp_impl->bodies().AddImpulse(toBodyId(iBody), {iImpulse.x(), iImpulse.y(), iImpulse.z()});
}

auto JoltWorld::getSpaceAngularVelocity(const uint32_t iBody) const -> math::vec3f {
	const auto velocity = mp_impl->bodies().GetAngularVelocity(toBodyId(iBody));
	return {velocity.GetX(), velocity.GetY(), velocity.GetZ()};
}

void JoltWorld::setSpaceAngularVelocity(const uint32_t iBody, const math::vec3f& iVelocity) {
	mp_impl->bodies().SetAngularVelocity(toBodyId(iBody), {iVelocity.x(), iVelocity.y(), iVelocity.z()});
}

auto JoltWorld::castRay(const math::vec3f& iOrigin, const math::vec3f& iDirection, const float iDistance,
						const uint8_t iMask) const -> std::optional<QueryHit> {
	const JPH::RRayCast ray{JPH::RVec3(iOrigin.x(), iOrigin.y(), iOrigin.z()),
							JPH::Vec3(iDirection.x(), iDirection.y(), iDirection.z()) * iDistance};
	JPH::RayCastResult result;
	const QueryLayerFilter layers{iMask};
	const SolidBodyFilter solid;
	if (!mp_impl->system->GetNarrowPhaseQuery().CastRay(ray, result, {}, layers, solid))
		return std::nullopt;
	const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
	JPH::Vec3 normal = -ray.mDirection.Normalized();
	if (const JPH::BodyLockRead lock(mp_impl->system->GetBodyLockInterfaceNoLock(), result.mBodyID); lock.Succeeded())
		normal = lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point);
	return QueryHit{.body = result.mBodyID.GetIndexAndSequenceNumber(),
					.point = {point.GetX(), point.GetY(), point.GetZ()},
					.normal = {normal.GetX(), normal.GetY(), normal.GetZ()},
					.distance = result.mFraction * iDistance};
}

namespace {

auto makeQueryShape(const QueryVolume& iVolume) -> JPH::RefConst<JPH::Shape> {
	const auto settings =
			iVolume.sphere
					? makeConvex<JPH::SphereShapeSettings>(std::max(iVolume.halfExtents.x(), g_MinHalfExtent))
					: makeConvex<JPH::BoxShapeSettings>(JPH::Vec3(std::max(iVolume.halfExtents.x(), g_MinHalfExtent),
																  std::max(iVolume.halfExtents.y(), g_MinHalfExtent),
																  std::max(iVolume.halfExtents.z(), g_MinHalfExtent)),
														0.f);
	const auto shape = settings->Create();
	return shape.HasError() ? nullptr : shape.Get();
}

}// namespace

auto JoltWorld::castVolume(const QueryVolume& iVolume, const math::vec3f& iOrigin, const math::vec3f& iDirection,
						   const float iDistance, const uint8_t iMask) const -> std::optional<QueryHit> {
	const auto shape = makeQueryShape(iVolume);
	if (shape == nullptr)
		return std::nullopt;
	const JPH::Vec3 motion = JPH::Vec3(iDirection.x(), iDirection.y(), iDirection.z()) * iDistance;
	const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
			shape, JPH::Vec3::sReplicate(1.f),
			JPH::RMat44::sRotationTranslation(toQuat(iVolume.rotation), {iOrigin.x(), iOrigin.y(), iOrigin.z()}),
			motion);
	JPH::ShapeCastSettings settings;
	settings.mReturnDeepestPoint = true;
	JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
	const QueryLayerFilter layers{iMask};
	const SolidBodyFilter solid;
	mp_impl->system->GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector, {}, layers, solid);
	if (!collector.HadHit())
		return std::nullopt;
	const auto& hit = collector.mHit;
	const JPH::Vec3 normal = hit.mPenetrationAxis.LengthSq() > 0.f
									 ? -hit.mPenetrationAxis.Normalized()
									 : -JPH::Vec3(iDirection.x(), iDirection.y(), iDirection.z());
	return QueryHit{.body = hit.mBodyID2.GetIndexAndSequenceNumber(),
					.point = {hit.mContactPointOn2.GetX(), hit.mContactPointOn2.GetY(), hit.mContactPointOn2.GetZ()},
					.normal = {normal.GetX(), normal.GetY(), normal.GetZ()},
					.distance = hit.mFraction * iDistance};
}

auto JoltWorld::overlap(const QueryVolume& iVolume, const math::vec3f& iCentre, const uint8_t iMask) const
		-> std::vector<uint32_t> {
	const auto shape = makeQueryShape(iVolume);
	if (shape == nullptr)
		return {};
	JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
	const QueryLayerFilter layers{iMask};
	const SolidBodyFilter solid;
	mp_impl->system->GetNarrowPhaseQuery().CollideShape(
			shape, JPH::Vec3::sReplicate(1.f),
			JPH::RMat44::sRotationTranslation(toQuat(iVolume.rotation), {iCentre.x(), iCentre.y(), iCentre.z()}), {},
			JPH::RVec3::sZero(), collector, {}, layers, solid);
	std::vector<uint32_t> found;
	found.reserve(collector.mHits.size());
	for (const auto& hit: collector.mHits) found.push_back(hit.mBodyID2.GetIndexAndSequenceNumber());
	std::ranges::sort(found);
	const auto [first, last] = std::ranges::unique(found);
	found.erase(first, last);
	return found;
}

namespace {

auto toJolt(const math::vec3f& iVector) -> JPH::Vec3 { return {iVector.x(), iVector.y(), iVector.z()}; }

template<typename T>
auto makeSettings() -> JPH::Ref<T> {
	return JPH::Ref<T>(new T);
}

auto motorOf(const JointDescription& iDescription) -> JPH::MotorSettings {
	JPH::MotorSettings motor;
	motor.SetForceLimit(iDescription.motorForce);
	motor.SetTorqueLimit(iDescription.motorForce);
	return motor;
}

auto makeSixDofSettings(const JointDescription& iDescription, const JPH::RVec3& iPoint)
		-> JPH::Ref<JPH::TwoBodyConstraintSettings> {
	using Mode = scene::SceneJoint::AxisMode;
	using Axis = JPH::SixDOFConstraintSettings::EAxis;
	const auto settings = makeSettings<JPH::SixDOFConstraintSettings>();
	const JPH::Vec3 axisX = toJolt(iDescription.frameX).NormalizedOr(JPH::Vec3::sAxisX());
	const JPH::Vec3 axisY = (toJolt(iDescription.frameY) - axisX * axisX.Dot(toJolt(iDescription.frameY)))
									.NormalizedOr(axisX.GetNormalizedPerpendicular());
	settings->mPosition1 = settings->mPosition2 = iPoint;
	settings->mAxisX1 = settings->mAxisX2 = axisX;
	settings->mAxisY1 = settings->mAxisY2 = axisY;
	settings->mSwingType = JPH::ESwingType::Pyramid;
	const auto setAxis = [&](const Axis iAxis, const Mode iMode, const float iLower, const float iUpper,
							 const float iBound) -> void {
		switch (iMode) {
			case Mode::Free:
				settings->MakeFreeAxis(iAxis);
				return;
			case Mode::Locked:
				settings->MakeFixedAxis(iAxis);
				return;
			case Mode::Limited:
				break;
		}
		const float lower = std::clamp(std::min(iLower, iUpper), -iBound, iBound);
		const float upper = std::clamp(std::max(iLower, iUpper), -iBound, iBound);
		if (upper > lower)
			settings->SetLimitedAxis(iAxis, lower, upper);
		else
			settings->MakeFixedAxis(iAxis);
		if (iDescription.springFrequency > 0.f)
			settings->mMotorSettings[iAxis].mSpringSettings =
					JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, iDescription.springFrequency,
										std::max(iDescription.springDamping, 0.f));
	};
	constexpr float unbounded = 1.e9f;
	for (uint32_t i = 0; i < 3; ++i) {
		setAxis(static_cast<Axis>(static_cast<uint32_t>(Axis::TranslationX) + i), iDescription.linearMode[i],
				iDescription.linearLower[i], iDescription.linearUpper[i], unbounded);
		setAxis(static_cast<Axis>(static_cast<uint32_t>(Axis::RotationX) + i), iDescription.angularMode[i],
				iDescription.angularLower[i], iDescription.angularUpper[i], JPH::JPH_PI);
	}
	return settings.GetPtr();
}

auto makeJointSettings(const JointDescription& iDescription) -> JPH::Ref<JPH::TwoBodyConstraintSettings> {
	const JPH::RVec3 point(iDescription.point.x(), iDescription.point.y(), iDescription.point.z());
	const JPH::Vec3 axis = toJolt(iDescription.axis).NormalizedOr(JPH::Vec3::sAxisZ());
	switch (iDescription.type) {
		case scene::SceneJoint::Type::Fixed:
			{
				const auto settings = makeSettings<JPH::FixedConstraintSettings>();
				settings->mAutoDetectPoint = true;
				return settings.GetPtr();
			}
		case scene::SceneJoint::Type::Distance:
			{
				const auto settings = makeSettings<JPH::DistanceConstraintSettings>();
				settings->mPoint1 = JPH::RVec3(iDescription.otherPoint.x(), iDescription.otherPoint.y(),
											   iDescription.otherPoint.z());
				settings->mPoint2 = point;
				if (iDescription.limited) {
					settings->mMinDistance = std::max(iDescription.lower, 0.f);
					settings->mMaxDistance = std::max(iDescription.upper, settings->mMinDistance);
				}
				settings->mLimitsSpringSettings.mFrequency = std::max(iDescription.springFrequency, 0.f);
				settings->mLimitsSpringSettings.mDamping = std::max(iDescription.springDamping, 0.f);
				return settings.GetPtr();
			}
		case scene::SceneJoint::Type::Hinge:
			{
				const auto settings = makeSettings<JPH::HingeConstraintSettings>();
				settings->mPoint1 = settings->mPoint2 = point;
				settings->mHingeAxis1 = settings->mHingeAxis2 = axis;
				settings->mNormalAxis1 = settings->mNormalAxis2 = axis.GetNormalizedPerpendicular();
				if (iDescription.limited) {
					settings->mLimitsMin = std::clamp(iDescription.lower, -JPH::JPH_PI, 0.f);
					settings->mLimitsMax = std::clamp(iDescription.upper, 0.f, JPH::JPH_PI);
				}
				settings->mMotorSettings = motorOf(iDescription);
				return settings.GetPtr();
			}
		case scene::SceneJoint::Type::Slider:
			{
				const auto settings = makeSettings<JPH::SliderConstraintSettings>();
				settings->mPoint1 = settings->mPoint2 = point;
				settings->SetSliderAxis(axis);
				if (iDescription.limited) {
					settings->mLimitsMin = std::min(iDescription.lower, 0.f);
					settings->mLimitsMax = std::max(iDescription.upper, 0.f);
				}
				settings->mMotorSettings = motorOf(iDescription);
				return settings.GetPtr();
			}
		case scene::SceneJoint::Type::SixDof:
			return makeSixDofSettings(iDescription, point);
	}
	return nullptr;
}

// The limited axes are driven back to the pose the joint was made in, by the spring of their motor.
void springSixDof(JPH::SixDOFConstraint& ioJoint, const JointDescription& iDescription) {
	using Axis = JPH::SixDOFConstraintSettings::EAxis;
	for (uint32_t i = 0; i < 3; ++i) {
		if (iDescription.linearMode[i] == scene::SceneJoint::AxisMode::Limited)
			ioJoint.SetMotorState(static_cast<Axis>(static_cast<uint32_t>(Axis::TranslationX) + i),
								  JPH::EMotorState::Position);
		if (iDescription.angularMode[i] == scene::SceneJoint::AxisMode::Limited)
			ioJoint.SetMotorState(static_cast<Axis>(static_cast<uint32_t>(Axis::RotationX) + i),
								  JPH::EMotorState::Position);
	}
	ioJoint.SetTargetPositionCS(JPH::Vec3::sZero());
	ioJoint.SetTargetOrientationCS(JPH::Quat::sIdentity());
}

}// namespace

auto JoltWorld::createJoint(const JointDescription& iDescription) -> std::optional<uint32_t> {
	auto& bodies = mp_impl->bodies();
	const JPH::BodyID first = toBodyId(iDescription.body);
	const JPH::BodyID second = iDescription.other ? toBodyId(*iDescription.other) : JPH::BodyID{};
	if (!bodies.IsAdded(first) || (iDescription.other && !bodies.IsAdded(second)) || first == second) {
		OWL_CORE_WARN("Physics: Joint between missing or identical bodies, not created.")
		return std::nullopt;
	}
	const auto settings = makeJointSettings(iDescription);
	// The connected body (or the world) comes first: a motor and the position measure the motion of the joint's own body.
	const JPH::Ref<JPH::TwoBodyConstraint> joint = bodies.CreateConstraint(settings.GetPtr(), second, first);
	if (joint == nullptr) {
		OWL_CORE_WARN("Physics: Joint refused by Jolt, not created.")
		return std::nullopt;
	}
	mp_impl->system->AddConstraint(joint);
	const uint32_t id = mp_impl->nextJoint++;
	mp_impl->joints[id] = joint;
	if (iDescription.motor && iDescription.motorPosition)
		setJointTarget(id, iDescription.motorTarget, iDescription.motorGain);
	else
		setJointMotor(id, iDescription.motor, iDescription.motorSpeed);
	if (iDescription.type == scene::SceneJoint::Type::SixDof && iDescription.springFrequency > 0.f)
		springSixDof(static_cast<JPH::SixDOFConstraint&>(*joint), iDescription);
	bodies.ActivateConstraint(joint);
	return id;
}

void JoltWorld::destroyJoint(const uint32_t iJoint) {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end())
		return;
	mp_impl->bodies().ActivateConstraint(it->second);
	mp_impl->system->RemoveConstraint(it->second);
	mp_impl->joints.erase(it);
}

namespace {

// Below this difference two orders given to a motor are the same.
constexpr float g_SameOrder = 1e-6f;

auto isSameOrder(const float iFirst, const float iSecond) -> bool { return std::abs(iFirst - iSecond) < g_SameOrder; }

auto linkOf(const JPH::TwoBodyConstraint& iJoint) -> JointLink {
	const auto idOf = [](const JPH::Body* iBody) -> std::optional<uint32_t> {
		const auto id = iBody->GetID();
		return id.IsInvalid() ? std::nullopt : std::optional{id.GetIndexAndSequenceNumber()};
	};
	return {.body = idOf(iJoint.GetBody2()), .other = idOf(iJoint.GetBody1())};
}

}// namespace

auto JoltWorld::getJointLink(const uint32_t iJoint) const -> JointLink {
	const auto it = mp_impl->joints.find(iJoint);
	return it != mp_impl->joints.end() ? linkOf(*it->second) : JointLink{};
}

auto JoltWorld::getJointLinks() const -> std::vector<JointLink> {
	std::vector<JointLink> links;
	links.reserve(mp_impl->joints.size());
	for (const auto& joint: mp_impl->joints | std::views::values) links.push_back(linkOf(*joint));
	return links;
}

auto JoltWorld::setJointMotor(const uint32_t iJoint, const bool iEnabled, const float iSpeed) -> bool {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end())
		return false;
	const auto state = iEnabled ? JPH::EMotorState::Velocity : JPH::EMotorState::Off;
	bool changed = false;
	auto* joint = it->second.GetPtr();
	if (joint->GetSubType() == JPH::EConstraintSubType::Hinge) {
		auto* hinge = static_cast<JPH::HingeConstraint*>(joint);
		changed = hinge->GetMotorState() != state || !isSameOrder(hinge->GetTargetAngularVelocity(), iSpeed);
		hinge->SetMotorState(state);
		hinge->SetTargetAngularVelocity(iSpeed);
	} else if (joint->GetSubType() == JPH::EConstraintSubType::Slider) {
		auto* slider = static_cast<JPH::SliderConstraint*>(joint);
		changed = slider->GetMotorState() != state || !isSameOrder(slider->GetTargetVelocity(), iSpeed);
		slider->SetMotorState(state);
		slider->SetTargetVelocity(iSpeed);
	} else {
		return false;
	}
	mp_impl->bodies().ActivateConstraint(it->second);
	return changed;
}

auto JoltWorld::setJointTarget(const uint32_t iJoint, const float iTarget, const float iGain) -> bool {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end())
		return false;
	// A servo already holding with the same spring has the same order when its target, kept in the limits, stays.
	const auto isServo = [&](const JPH::EMotorState iState, const JPH::MotorSettings& iMotor) -> bool {
		return iState == JPH::EMotorState::Position &&
			   isSameOrder(iMotor.mSpringSettings.mFrequency, std::max(iGain, 0.01f));
	};
	bool changed = false;
	const JPH::SpringSettings spring(JPH::ESpringMode::FrequencyAndDamping, std::max(iGain, 0.01f), 1.f);
	auto* joint = it->second.GetPtr();
	if (joint->GetSubType() == JPH::EConstraintSubType::Hinge) {
		auto* hinge = static_cast<JPH::HingeConstraint*>(joint);
		const float held = hinge->GetTargetAngle();
		const bool servo = isServo(hinge->GetMotorState(), hinge->GetMotorSettings());
		hinge->GetMotorSettings().mSpringSettings = spring;
		hinge->SetTargetAngle(iTarget);
		changed = !servo || !isSameOrder(held, hinge->GetTargetAngle());
		hinge->SetMotorState(JPH::EMotorState::Position);
	} else if (joint->GetSubType() == JPH::EConstraintSubType::Slider) {
		auto* slider = static_cast<JPH::SliderConstraint*>(joint);
		const float held = slider->GetTargetPosition();
		const bool servo = isServo(slider->GetMotorState(), slider->GetMotorSettings());
		slider->GetMotorSettings().mSpringSettings = spring;
		slider->SetTargetPosition(iTarget);
		changed = !servo || !isSameOrder(held, slider->GetTargetPosition());
		slider->SetMotorState(JPH::EMotorState::Position);
	} else {
		return false;
	}
	mp_impl->bodies().ActivateConstraint(it->second);
	return changed;
}

auto JoltWorld::getJointPosition(const uint32_t iJoint) const -> float {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end())
		return 0.f;
	const auto* joint = it->second.GetPtr();
	if (joint->GetSubType() == JPH::EConstraintSubType::Hinge)
		return static_cast<const JPH::HingeConstraint*>(joint)->GetCurrentAngle();
	if (joint->GetSubType() == JPH::EConstraintSubType::Slider)
		return static_cast<const JPH::SliderConstraint*>(joint)->GetCurrentPosition();
	return 0.f;
}

auto JoltWorld::getJointLoad(const uint32_t iJoint, const float iSubStepSeconds) const -> std::pair<float, float> {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end() || iSubStepSeconds <= 0.f)
		return {0.f, 0.f};
	// The solver's impulses of the last collision step, over its duration; the motor is wanted, not a load.
	float force = 0.f;
	float torque = 0.f;
	const auto* joint = it->second.GetPtr();
	const auto subType = joint->GetSubType();
	if (subType == JPH::EConstraintSubType::Fixed) {
		const auto* fixed = static_cast<const JPH::FixedConstraint*>(joint);
		force = fixed->GetTotalLambdaPosition().Length();
		torque = fixed->GetTotalLambdaRotation().Length();
	} else if (subType == JPH::EConstraintSubType::Hinge) {
		const auto* hinge = static_cast<const JPH::HingeConstraint*>(joint);
		const auto rotation = hinge->GetTotalLambdaRotation();
		const float limit = hinge->GetTotalLambdaRotationLimits();
		force = hinge->GetTotalLambdaPosition().Length();
		torque = JPH::Sqrt(rotation[0] * rotation[0] + rotation[1] * rotation[1] + limit * limit);
	} else if (subType == JPH::EConstraintSubType::Slider) {
		const auto* slider = static_cast<const JPH::SliderConstraint*>(joint);
		const auto position = slider->GetTotalLambdaPosition();
		const float limit = slider->GetTotalLambdaPositionLimits();
		force = JPH::Sqrt(position[0] * position[0] + position[1] * position[1] + limit * limit);
		torque = slider->GetTotalLambdaRotation().Length();
	} else if (subType == JPH::EConstraintSubType::Distance) {
		force = std::abs(static_cast<const JPH::DistanceConstraint*>(joint)->GetTotalLambdaPosition());
	} else if (subType == JPH::EConstraintSubType::SixDOF) {
		const auto* sixDof = static_cast<const JPH::SixDOFConstraint*>(joint);
		force = (sixDof->GetTotalLambdaPosition() + sixDof->GetTotalLambdaMotorTranslation()).Length();
		torque = (sixDof->GetTotalLambdaRotation() + sixDof->GetTotalLambdaMotorRotation()).Length();
	}
	return {force / iSubStepSeconds, torque / iSubStepSeconds};
}

auto JoltWorld::getJointArm(const uint32_t iJoint, const uint32_t iBody) const -> std::optional<math::vec3f> {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end())
		return std::nullopt;
	const auto& joint = *it->second;
	const auto id = toBodyId(iBody);
	if (joint.GetBody1()->GetID() == id)
		return fromVec3(joint.GetBody1()->GetRotation() * joint.GetConstraintToBody1Matrix().GetTranslation());
	if (joint.GetBody2()->GetID() == id)
		return fromVec3(joint.GetBody2()->GetRotation() * joint.GetConstraintToBody2Matrix().GetTranslation());
	return std::nullopt;
}

auto JoltWorld::getJointPose(const uint32_t iJoint) const -> std::array<float, 6> {
	const auto it = mp_impl->joints.find(iJoint);
	if (it == mp_impl->joints.end() || it->second->GetSubType() != JPH::EConstraintSubType::SixDOF)
		return {};
	const auto* joint = static_cast<const JPH::SixDOFConstraint*>(it->second.GetPtr());
	const JPH::Mat44 first = joint->GetBody1()->GetCenterOfMassTransform() * joint->GetConstraintToBody1Matrix();
	const JPH::Mat44 second = joint->GetBody2()->GetCenterOfMassTransform() * joint->GetConstraintToBody2Matrix();
	const JPH::Vec3 shift = first.Multiply3x3Transposed(second.GetTranslation() - first.GetTranslation());
	const JPH::Vec3 angles = joint->GetRotationInConstraintSpace().GetEulerAngles();
	return {shift.GetX(), shift.GetY(), shift.GetZ(), angles.GetX(), angles.GetY(), angles.GetZ()};
}

auto JoltWorld::createVehicle(const VehicleDescription& iDescription) -> std::optional<uint32_t> {
	auto& bodies = mp_impl->bodies();
	const JPH::BodyID bodyId = toBodyId(iDescription.body);
	if (!bodies.IsAdded(bodyId) || iDescription.wheels.empty()) {
		OWL_CORE_WARN("Physics: Vehicle without a body or without wheels, not created.")
		return std::nullopt;
	}
	const JPH::BodyLockWrite lock(mp_impl->system->GetBodyLockInterfaceNoLock(), bodyId);
	if (!lock.Succeeded() || !lock.GetBody().IsDynamic()) {
		OWL_CORE_WARN("Physics: A vehicle needs a dynamic body, not created.")
		return std::nullopt;
	}
	// The engine and the wheels weigh the same share of the vehicle whatever its mass.
	const float mass = 1.f / lock.GetBody().GetMotionProperties()->GetInverseMass();
	const float massRatio = mass / g_ReferenceVehicleMass;
	const JPH::Vec3 up = toJolt(iDescription.up).NormalizedOr(JPH::Vec3::sAxisY());
	const JPH::Vec3 wanted = toJolt(iDescription.forward);
	const JPH::Vec3 forward = (wanted - up * up.Dot(wanted)).NormalizedOr(up.GetNormalizedPerpendicular());
	JPH::VehicleConstraintSettings settings;
	settings.mUp = up;
	settings.mForward = forward;
	const auto controller = makeSettings<JPH::WheeledVehicleControllerSettings>();
	controller->mEngine.mMaxTorque = std::max(iDescription.engineTorque, 0.f);
	controller->mEngine.mInertia *= massRatio;
	controller->mTransmission.mClutchStrength *= massRatio;
	std::vector<int> driven;
	for (const auto& wheel: iDescription.wheels) {
		const auto wheelSettings = makeSettings<JPH::WheelSettingsWV>();
		wheelSettings->mPosition = toJolt(wheel.attachment);
		wheelSettings->mSuspensionDirection = -up;
		wheelSettings->mSteeringAxis = up;
		wheelSettings->mWheelUp = up;
		wheelSettings->mWheelForward = forward;
		wheelSettings->mRadius = std::max(wheel.radius, 0.01f);
		wheelSettings->mWidth = std::max(wheel.width, 0.01f);
		wheelSettings->mSuspensionMinLength = std::max(wheel.suspensionMin, 0.f);
		wheelSettings->mSuspensionMaxLength =
				std::max(wheel.suspensionMax, wheelSettings->mSuspensionMinLength + 0.01f);
		wheelSettings->mSuspensionSpring =
				JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, std::max(wheel.suspensionFrequency, 0.1f),
									std::max(wheel.suspensionDamping, 0.f));
		wheelSettings->mMaxSteerAngle = std::max(wheel.maxSteerAngle, 0.f);
		wheelSettings->mMaxBrakeTorque = std::max(wheel.maxBrakeTorque, 0.f);
		wheelSettings->mMaxHandBrakeTorque = 0.f;
		if (const float grip = std::max(wheel.friction, 0.f); grip < 1.f || grip > 1.f)
			for (auto* curve: {&wheelSettings->mLongitudinalFriction, &wheelSettings->mLateralFriction})
				for (auto& point: curve->mPoints) point.mY *= grip;
		wheelSettings->mInertia = 0.5f * g_WheelMassShare * mass * wheelSettings->mRadius * wheelSettings->mRadius;
		if (wheel.driven)
			driven.push_back(static_cast<int>(settings.mWheels.size()));
		settings.mWheels.push_back(wheelSettings.GetPtr());
	}
	const size_t pairs = (driven.size() + 1) / 2;
	for (size_t i = 0; i < driven.size(); i += 2) {
		JPH::VehicleDifferentialSettings differential;
		differential.mLeftWheel = driven[i];
		differential.mRightWheel = i + 1 < driven.size() ? driven[i + 1] : -1;
		differential.mLeftRightSplit = differential.mRightWheel < 0 ? 0.f : 0.5f;
		differential.mEngineTorqueRatio = 1.f / static_cast<float>(pairs);
		controller->mDifferentials.push_back(differential);
	}
	settings.mController = controller.GetPtr();
	const JPH::Ref<JPH::VehicleConstraint> constraint = new JPH::VehicleConstraint(lock.GetBody(), settings);
	const JPH::Ref<JPH::VehicleCollisionTester> tester =
			new JPH::VehicleCollisionTesterRay(bodies.GetObjectLayer(bodyId), up, JPH::JPH_PI);
	constraint->SetVehicleCollisionTester(tester);
	constraint->OverrideGravity(mp_impl->system->GetGravity());
	bodies.SetGravityFactor(bodyId, 0.f);
	mp_impl->system->AddConstraint(constraint);
	mp_impl->system->AddStepListener(constraint);
	const uint32_t id = mp_impl->nextVehicle++;
	mp_impl->vehicles[id] = {.constraint = constraint, .tester = tester, .body = bodyId, .forward = forward};
	bodies.ActivateBody(bodyId);
	return id;
}

void JoltWorld::destroyVehicle(const uint32_t iVehicle) {
	const auto it = mp_impl->vehicles.find(iVehicle);
	if (it == mp_impl->vehicles.end())
		return;
	mp_impl->removeVehicle(it->second);
	mp_impl->vehicles.erase(it);
}

void JoltWorld::driveVehicle(const uint32_t iVehicle, const float iThrottle, const float iSteering, const float iBrake,
							 const math::vec3f& iGravity) {
	const auto it = mp_impl->vehicles.find(iVehicle);
	if (it == mp_impl->vehicles.end())
		return;
	const auto& vehicle = it->second;
	auto* controller = static_cast<JPH::WheeledVehicleController*>(vehicle.constraint->GetController());
	const float throttle = std::clamp(iThrottle, -1.f, 1.f);
	const float steering = std::clamp(iSteering, -1.f, 1.f);
	const float brake = std::clamp(iBrake, 0.f, 1.f);
	controller->SetDriverInput(throttle, steering, brake, 0.f);
	vehicle.constraint->OverrideGravity(toJolt(iGravity));
	if (throttle != 0.f || steering != 0.f || brake != 0.f)
		mp_impl->bodies().ActivateBody(vehicle.body);
}

void JoltWorld::setWheelLimits(const uint32_t iVehicle, const uint32_t iWheel, const float iMaxSteerAngle,
							   const float iMaxBrakeTorque) {
	const auto it = mp_impl->vehicles.find(iVehicle);
	if (it == mp_impl->vehicles.end() || iWheel >= it->second.constraint->GetWheels().size())
		return;
	// The settings of a wheel belong to its vehicle alone, read at every step: changed in place.
	auto* settings = const_cast<JPH::WheelSettingsWV*>(
			static_cast<const JPH::WheelSettingsWV*>(it->second.constraint->GetWheels()[iWheel]->GetSettings()));
	settings->mMaxSteerAngle = iMaxSteerAngle;
	settings->mMaxBrakeTorque = std::max(iMaxBrakeTorque, 0.f);
}

auto JoltWorld::getVehicleState(const uint32_t iVehicle) const -> VehicleState {
	const auto it = mp_impl->vehicles.find(iVehicle);
	if (it == mp_impl->vehicles.end())
		return {};
	const auto& vehicle = it->second;
	const auto& bodies = mp_impl->bodies();
	VehicleState state;
	const JPH::Vec3 forward = bodies.GetRotation(vehicle.body) * vehicle.forward;
	state.forwardSpeed = bodies.GetLinearVelocity(vehicle.body).Dot(forward);
	for (const auto* wheel: vehicle.constraint->GetWheels()) {
		WheelState entry;
		entry.contact = wheel->HasContact();
		entry.suspensionLength = wheel->GetSuspensionLength();
		entry.steerAngle = wheel->GetSteerAngle();
		entry.spinAngle = wheel->GetRotationAngle();
		entry.spinSpeed = wheel->GetAngularVelocity();
		if (entry.contact) {
			const auto point = wheel->GetContactPosition();
			entry.contactPoint = {static_cast<float>(point.GetX()), static_cast<float>(point.GetY()),
								  static_cast<float>(point.GetZ())};
		}
		state.wheels.push_back(entry);
	}
	return state;
}

namespace {

constexpr JPH::ObjectLayer g_CharacterLayer = toObjectLayer(0, true, scene::SceneBody::allLayers);

auto upRotation(const JPH::Vec3& iUp) -> JPH::Quat { return JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), iUp); }

}// namespace

auto JoltWorld::createCharacter(const CharacterDescription& iDescription) -> uint32_t {
	const float radius = std::max(iDescription.radius, g_MinHalfExtent);
	const float cylinderHalf = std::max(iDescription.height * 0.5f - radius, 0.01f);
	JPH::CharacterVirtualSettings settings;
	const JPH::RefConst<JPH::Shape> capsule = new JPH::CapsuleShape(cylinderHalf, radius);
	settings.mShape = capsule;
	settings.mUp =
			JPH::Vec3(iDescription.up.x(), iDescription.up.y(), iDescription.up.z()).NormalizedOr(JPH::Vec3::sAxisY());
	settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), cylinderHalf);
	settings.mMaxSlopeAngle = iDescription.maxSlope;
	settings.mMass = iDescription.mass;
	const JPH::Ref<JPH::CharacterVirtual> character = new JPH::CharacterVirtual(
			&settings, JPH::RVec3(iDescription.position.x(), iDescription.position.y(), iDescription.position.z()),
			upRotation(settings.mUp), mp_impl->system.get());
	const uint32_t id = mp_impl->nextCharacter++;
	mp_impl->characters[id] = character;
	return id;
}

void JoltWorld::destroyCharacter(const uint32_t iCharacter) { mp_impl->characters.erase(iCharacter); }

auto JoltWorld::updateCharacter(const uint32_t iCharacter, const float iSeconds, const CharacterInput& iInput)
		-> CharacterState {
	const auto it = mp_impl->characters.find(iCharacter);
	if (it == mp_impl->characters.end())
		return {};
	JPH::CharacterVirtual& character = *it->second;
	const JPH::Vec3 gravity(iInput.gravity.x(), iInput.gravity.y(), iInput.gravity.z());
	if (iInput.freeFloat) {
		JPH::Vec3 velocity = iInput.velocity
									 ? JPH::Vec3(iInput.velocity->x(), iInput.velocity->y(), iInput.velocity->z())
									 : character.GetLinearVelocity();
		velocity += JPH::Vec3(iInput.impulse.x(), iInput.impulse.y(), iInput.impulse.z()) +
					(gravity + JPH::Vec3(iInput.thrust.x(), iInput.thrust.y(), iInput.thrust.z())) * iSeconds;
		character.SetLinearVelocity(velocity);
		JPH::CharacterVirtual::ExtendedUpdateSettings update;
		update.mStickToFloorStepDown = JPH::Vec3::sZero();
		update.mWalkStairsStepUp = JPH::Vec3::sZero();
		const auto& system = *mp_impl->system;
		const SolidBodyFilter solid;
		character.ExtendedUpdate(iSeconds, JPH::Vec3::sZero(), update,
								 system.GetDefaultBroadPhaseLayerFilter(g_CharacterLayer),
								 system.GetDefaultLayerFilter(g_CharacterLayer), solid, {}, mp_impl->temp);
		const auto position = character.GetPosition();
		const auto moved = character.GetLinearVelocity();
		const auto up = character.GetUp();
		return {.position = {static_cast<float>(position.GetX()), static_cast<float>(position.GetY()),
							 static_cast<float>(position.GetZ())},
				.velocity = {moved.GetX(), moved.GetY(), moved.GetZ()},
				.up = {up.GetX(), up.GetY(), up.GetZ()},
				.grounded = false};
	}
	const JPH::Vec3 up = gravity.LengthSq() > 1e-8f ? (-gravity).Normalized() : character.GetUp();
	character.SetUp(up);
	character.SetRotation(upRotation(up));
	character.UpdateGroundVelocity();
	const JPH::Vec3 groundVelocity = character.GetGroundVelocity();
	const JPH::Vec3 current =
			(iInput.velocity ? JPH::Vec3(iInput.velocity->x(), iInput.velocity->y(), iInput.velocity->z())
							 : character.GetLinearVelocity()) +
			JPH::Vec3(iInput.impulse.x(), iInput.impulse.y(), iInput.impulse.z());
	const float currentVertical = current.Dot(up);
	const float groundVertical = groundVelocity.Dot(up);
	const bool onGround = character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
	JPH::Vec3 horizontal = current - up * currentVertical;
	float vertical = currentVertical;
	if (onGround && currentVertical - groundVertical < 0.1f) {
		const JPH::Vec3 walk(iInput.walk.x(), iInput.walk.y(), iInput.walk.z());
		horizontal = walk - up * walk.Dot(up) + (groundVelocity - up * groundVertical);
		vertical = groundVertical + iInput.jumpSpeed;
	}
	vertical += gravity.Dot(up) * iSeconds;
	character.SetLinearVelocity(horizontal + up * vertical);
	JPH::CharacterVirtual::ExtendedUpdateSettings update;
	update.mStickToFloorStepDown = -up * iInput.stepHeight;
	update.mWalkStairsStepUp = up * iInput.stepHeight;
	const auto& system = *mp_impl->system;
	const SolidBodyFilter solid;
	character.ExtendedUpdate(iSeconds, gravity, update, system.GetDefaultBroadPhaseLayerFilter(g_CharacterLayer),
							 system.GetDefaultLayerFilter(g_CharacterLayer), solid, {}, mp_impl->temp);
	const auto position = character.GetPosition();
	const auto velocity = character.GetLinearVelocity();
	return {.position = {static_cast<float>(position.GetX()), static_cast<float>(position.GetY()),
						 static_cast<float>(position.GetZ())},
			.velocity = {velocity.GetX(), velocity.GetY(), velocity.GetZ()},
			.up = {up.GetX(), up.GetY(), up.GetZ()},
			.grounded = character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround};
}

void JoltWorld::setCharacterPosition(const uint32_t iCharacter, const math::vec3f& iPosition) {
	if (const auto it = mp_impl->characters.find(iCharacter); it != mp_impl->characters.end()) {
		it->second->SetPosition(JPH::RVec3(iPosition.x(), iPosition.y(), iPosition.z()));
		it->second->SetLinearVelocity(JPH::Vec3::sZero());
	}
}

void JoltWorld::setCharacterVelocity(const uint32_t iCharacter, const math::vec3f& iVelocity) {
	if (const auto it = mp_impl->characters.find(iCharacter); it != mp_impl->characters.end())
		it->second->SetLinearVelocity(JPH::Vec3(iVelocity.x(), iVelocity.y(), iVelocity.z()));
}

void JoltWorld::shiftCharacters(const math::vec3f& iShift) {
	for (const auto& character: mp_impl->characters | std::views::values)
		character->SetPosition(character->GetPosition() - JPH::RVec3(iShift.x(), iShift.y(), iShift.z()));
}

auto JoltWorld::toRotation(const math::vec3f& iEuler) -> math::vec4f {
	return fromQuat(JPH::Quat::sEulerAngles({iEuler.x(), iEuler.y(), iEuler.z()}));
}

auto JoltWorld::toEuler(const math::vec4f& iRotation) -> math::vec3f {
	const auto angles = toQuat(iRotation).GetEulerAngles();
	return {angles.GetX(), angles.GetY(), angles.GetZ()};
}

auto JoltWorld::toLocalEuler(const math::vec3f& iParentEuler, const math::vec4f& iRotation) -> math::vec3f {
	const auto parent = JPH::Quat::sEulerAngles({iParentEuler.x(), iParentEuler.y(), iParentEuler.z()});
	const auto angles = (parent.Conjugated() * toQuat(iRotation)).Normalized().GetEulerAngles();
	return {angles.GetX(), angles.GetY(), angles.GetZ()};
}

auto JoltWorld::blend(const SpacePose& iFrom, const SpacePose& iTo, const float iAlpha) -> SpacePose {
	const auto from = toQuat(iFrom.rotation);
	auto to = toQuat(iTo.rotation);
	// q and -q are the same rotation: blend towards the one on the short way.
	if (from.Dot(to) < 0.f)
		to = -to;
	return {.position = iFrom.position + (iTo.position - iFrom.position) * iAlpha,
			.rotation = fromQuat(from.LERP(to, iAlpha).Normalized())};
}

auto JoltWorld::carryPrevious(const BodyPose& iPrevious, const BodyPose& iCurrent, const BodyPose& iMoved) -> BodyPose {
	const float turn = iMoved.angle - iCurrent.angle;
	const float cosTurn = JPH::Cos(turn);
	const float sinTurn = JPH::Sin(turn);
	const math::vec2f offset = iPrevious.position - iCurrent.position;
	return {.position = {iMoved.position.x() + cosTurn * offset.x() - sinTurn * offset.y(),
						 iMoved.position.y() + sinTurn * offset.x() + cosTurn * offset.y()},
			.angle = wrapAngle(iPrevious.angle + turn)};
}

}// namespace owl::physics
