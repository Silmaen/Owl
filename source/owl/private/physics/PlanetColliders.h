/**
 * @file PlanetColliders.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "JoltWorld.h"
#include "core/Core.h"
#include "core/UUID.h"
#include "math/vectors.h"
#include "physics/PlanetCollision.h"
#include "scene/component/Planet.h"

#include <entt/entity/entity.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace owl::scene {
class Entity;
class Scene;
}// namespace owl::scene

namespace owl::physics {

/**
 * @brief
 *  What the terrain patches are created, destroyed and moved through: the physics world of the scene.
 */
class PatchHost {
public:
	virtual ~PatchHost();

	PatchHost(const PatchHost&) = delete;

	PatchHost(PatchHost&&) = delete;

	auto operator=(const PatchHost&) -> PatchHost& = delete;

	auto operator=(PatchHost&&) -> PatchHost& = delete;

	/**
	 * @brief
	 *  Create the kinematic body of a patch, owned by the planet entity.
	 * @param[in] iDescription The body.
	 * @param[in] iPlanet UUID of the planet entity.
	 * @return The body id, 0 when the body was refused.
	 */
	virtual auto createPatch(const BodyDescription& iDescription, core::UUID iPlanet) -> uint64_t = 0;

	/**
	 * @brief
	 *  Destroy the body of a patch; only its own contacts end.
	 * @param[in,out] ioBodyId The body id, set to 0.
	 */
	virtual void releasePatch(uint64_t& ioBodyId) = 0;

	/**
	 * @brief
	 *  Put the body of a patch at a pose at once, still.
	 * @param[in] iBodyId The body id.
	 * @param[in] iPose The pose.
	 */
	virtual void placePatch(uint64_t iBodyId, const SpacePose& iPose) = 0;

	/**
	 * @brief
	 *  Move the body of a patch to a pose over the next step: it takes the velocity that brings it there, and the
	 *  bodies resting on it are carried by that ground.
	 * @param[in] iBodyId The body id.
	 * @param[in] iPose The pose at the end of the step.
	 * @param[in] iSeconds Duration of the step.
	 */
	virtual void movePatch(uint64_t iBodyId, const SpacePose& iPose, double iSeconds) = 0;

	/**
	 * @brief
	 *  Where the origin of the bodies of this host stands in the world.
	 * @param[in] iScene The scene.
	 * @return The scene's floating origin, or the fixed origin of a physics region.
	 */
	[[nodiscard]] virtual auto getPatchOrigin(const scene::Scene& iScene) const -> math::vec3d;

protected:
	PatchHost() = default;
};

/**
 * @brief
 *  The rotation whose columns are the axes of a frame.
 * @param[in] iFrame The frame (its centre is ignored).
 * @return The unit quaternion (x, y, z, w).
 */
[[nodiscard]] auto frameRotation(const scene::component::PlanetFrame& iFrame) -> math::vec4f;

/**
 * @brief
 *  The axes of a rotation.
 * @param[in] iRotation A unit quaternion (x, y, z, w).
 * @return The frame of its axes, centred at the origin.
 */
[[nodiscard]] auto rotationFrame(const math::vec4f& iRotation) -> scene::component::PlanetFrame;

/**
 * @brief
 *  The bounds of a dynamic body the terrain patches are streamed around, in scene space.
 */
struct BodyProbe {
	/// Centre of the body's bounds.
	math::vec3f centre{0.f, 0.f, 0.f};
	/// Radius of the bounds plus the motion over a step.
	float reach = 0.f;
};

/**
 * @brief
 *  A physics ray meeting the ground of a planet.
 */
struct PlanetWorldHit {
	/// The planet entity.
	core::UUID planet;
	/// Distance along the ray.
	double distance = 0.0;
	/// The ground point, in scene space.
	math::vec3f point{0.f, 0.f, 0.f};
	/// The ground normal, in the world.
	math::vec3f normal{0.f, 1.f, 0.f};
};

/**
 * @brief
 *  The terrain colliders of the planets of a scene: kinematic mesh patches built from the height function around the
 *  dynamic bodies near the ground, in the frame of their planet entity. A planet moved by its `Orbit` or its `Spin`
 *  moves its patches over each step, so the ground has the velocity of the planet surface; during a warp, or for a
 *  planet moved otherwise (a script, the editor), they are placed at once.
 *
 * The patches depend on the bodies only, never on the camera or the drawn level of detail, and are created in the
 * order of the planet UUIDs and of the patch keys: every run builds the same bodies.
 */
class PlanetColliders final {
public:
	/// Steps a patch nobody asks for is kept before it goes.
	static constexpr uint32_t g_keepSteps = 30;

	/**
	 * @brief
	 *  Follow the planets of the scene: the patches of a planet whose surface or collision settings changed, or which
	 *  is gone or switched off, are released; the others move with their planet over the step, or are placed at once
	 *  during a warp.
	 * @param[in,out] ioScene The scene.
	 * @param[in,out] ioHost The physics world.
	 * @param[in] iSeconds Duration of the solver step.
	 * @param[in] iWarped The step is on rails: the solver does not run.
	 */
	void trackPlanets(scene::Scene& ioScene, PatchHost& ioHost, double iSeconds, bool iWarped);

	/**
	 * @brief
	 *  Build the patches the bodies ask for and release those left unasked for `g_keepSteps` steps.
	 * @param[in] iScene The scene.
	 * @param[in] iProbes The dynamic bodies.
	 * @param[in,out] ioHost The physics world.
	 */
	void stream(const scene::Scene& iScene, std::span<const BodyProbe> iProbes, PatchHost& ioHost);

	/**
	 * @brief
	 *  Check if a planet with collision is followed.
	 * @return True when at least one is.
	 */
	[[nodiscard]] auto hasPlanets() const -> bool { return !m_planets.empty(); }

	/**
	 * @brief
	 *  The closest ground of the followed planets a ray meets, from the height function (no patch needed).
	 * @param[in] iScene The scene (its world origin).
	 * @param[in] iOrigin Start of the ray, in scene space.
	 * @param[in] iDirection Unit direction.
	 * @param[in] iDistance Length of the ray.
	 * @return The hit, none when the ray meets no ground.
	 */
	[[nodiscard]] auto castRay(const scene::Scene& iScene, const math::vec3f& iOrigin, const math::vec3f& iDirection,
							   float iDistance) const -> std::optional<PlanetWorldHit>;

	/**
	 * @brief
	 *  The closest ground of the followed planets a ray from a world point meets.
	 * @param[in] iOrigin Start of the ray, in the world.
	 * @param[in] iDirection Unit direction.
	 * @param[in] iDistance Length of the ray.
	 * @return The hit, its point relative to the start of the ray; none when the ray meets no ground.
	 */
	[[nodiscard]] auto castWorldRay(const math::vec3d& iOrigin, const math::vec3f& iDirection, float iDistance) const
			-> std::optional<PlanetWorldHit>;

	/**
	 * @brief
	 *  The live patches of a planet.
	 * @param[in] iPlanet The planet entity UUID.
	 * @return The patch keys, in order.
	 */
	[[nodiscard]] auto getPatches(core::UUID iPlanet) const -> std::vector<PlanetPatchKey>;

private:
	/// A live patch.
	struct Patch {
		/// Its body.
		uint64_t bodyId = 0;
		/// Ground point at its middle, relative to the planet centre in the planet frame.
		math::vec3d centre{0.0, 0.0, 0.0};
		/// Steps since a body last asked for it.
		uint32_t idleSteps = 0;
	};
	/// A planet with collision.
	struct Tracked {
		/// The entity.
		entt::entity entity = entt::null;
		/// The surface the patches were built from.
		shared<const renderer::PlanetSurface> surface;
		/// The clamped collision settings.
		scene::component::PlanetCollision collision;
		/// Where the planet stands.
		scene::component::PlanetFrame frame;
		/// Where the planet stood at the previous step.
		scene::component::PlanetFrame previousFrame;
		/// The frame was read once: the previous one is meaningful.
		bool placed = false;
		/// The planet moves this step (`Orbit`, `Spin`, or a pose changed two steps in a row): its patches move.
		bool moving = false;
		/// The pose changed at the previous step.
		bool movedBefore = false;
		/// Live patches, by key.
		std::map<PlanetPatchKey, Patch> patches;
	};

	/**
	 * @brief
	 *  Pose of a patch body.
	 * @param[in] iOrigin Origin of the bodies of the host, in the world.
	 * @param[in] iFrame Where the planet stands.
	 * @param[in] iCentre Middle of the patch, in the planet frame.
	 * @return The pose, in scene space.
	 */
	[[nodiscard]] static auto poseOf(const math::vec3d& iOrigin, const scene::component::PlanetFrame& iFrame,
									 const math::vec3d& iCentre) -> SpacePose;

	/**
	 * @brief
	 *  Release every patch of a planet.
	 * @param[in,out] ioPlanet The planet.
	 * @param[in,out] ioHost The physics world.
	 */
	static void releaseAll(Tracked& ioPlanet, PatchHost& ioHost);

	/**
	 * @brief
	 *  Hull points of a mesh at unit scale, read once from the mesh cache of the scene.
	 * @param[in] iScene The scene (its engine context).
	 * @param[in] iMesh Asset path of the mesh.
	 * @return The points, empty when the mesh cannot be read.
	 */
	auto hullOf(const scene::Scene& iScene, const std::string& iMesh) -> const std::vector<math::vec3f>&;

	/**
	 * @brief
	 *  Add the colliding surface objects of a patch to its body as convex parts.
	 * @param[in] iScene The scene.
	 * @param[in] iPlanet The planet.
	 * @param[in] iMesh The patch.
	 * @param[in,out] ioDescription The body of the patch.
	 */
	void addObjects(const scene::Scene& iScene, const Tracked& iPlanet, const PlanetPatchMesh& iMesh,
					BodyDescription& ioDescription);

	/// The planets with collision, by entity UUID.
	std::map<uint64_t, Tracked> m_planets;
	/// Patches asked for in the current step, reused.
	std::vector<PlanetPatchKey> m_wanted;
	/// Hull points of the meshes of the colliding surface objects, at unit scale, by asset path.
	std::map<std::string, std::vector<math::vec3f>> m_hulls;
	/// Duration of the current solver step.
	double m_seconds = 0.0;
	/// The current step is on rails.
	bool m_warped = false;
};

}// namespace owl::physics
