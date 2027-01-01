/**
 * @file Planet.h
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "Atmosphere.h"
#include "ComponentTraits.h"
#include "PlanetRiver.h"
#include "core/Core.h"
#include "core/Serializer.h"
#include "core/UUID.h"
#include "math/SplineCurve.h"
#include "math/matrixCreation.h"
#include "renderer/PlanetTerrain.h"
#include "renderer/SunOcclusion.h"

#include <entt/entity/entity.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::scene {
class Entity;
class Scene;
}// namespace owl::scene

namespace owl::scene::component {

struct PlanetSurfaceBuild;

/**
 * @brief
 *  How the physics collides with a planet: static terrain patches built from the height function around the dynamic
 *  bodies near the ground.
 */
struct OWL_API PlanetCollision {
	/// The terrain collides with the dynamic bodies and stops the physics rays.
	bool enabled = true;
	/// Side of a collider patch on the ground, in metres.
	float patchSize = 32.f;
	/// Quads along a side of a collider patch.
	uint32_t patchResolution = 16;

	/// Smallest patch side, in metres.
	static constexpr float minPatchSize = 1.f;
	/// Largest patch side, in metres.
	static constexpr float maxPatchSize = 4096.f;
	/// Fewest quads along a patch side.
	static constexpr uint32_t minPatchResolution = 1;
	/// Most quads along a patch side.
	static constexpr uint32_t maxPatchResolution = 64;

	/**
	 * @brief
	 *  Copy of these settings with every field brought into its accepted range.
	 * @return The clamped settings.
	 */
	[[nodiscard]] auto clamped() const -> PlanetCollision;

	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The settings to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const PlanetCollision& iOther) const -> bool;
};

/**
 * @brief
 *  Where a planet stands in the world: its centre in double precision and the axes of its entity's rotation (its
 *  scale is ignored). The terrain is defined in this frame.
 */
struct OWL_API PlanetFrame {
	/// Centre of the planet in the world, in metres.
	math::vec3d centre{0.0, 0.0, 0.0};
	/// World direction of the planet's X axis.
	math::vec3d axisX{1.0, 0.0, 0.0};
	/// World direction of the planet's Y axis.
	math::vec3d axisY{0.0, 1.0, 0.0};
	/// World direction of the planet's Z axis.
	math::vec3d axisZ{0.0, 0.0, 1.0};

	/**
	 * @brief
	 *  A world direction seen in the planet frame.
	 * @param[in] iDirection The world direction.
	 * @return The direction in the planet frame.
	 */
	[[nodiscard]] auto toLocalDirection(const math::vec3d& iDirection) const -> math::vec3d;

	/**
	 * @brief
	 *  A direction of the planet frame seen in the world.
	 * @param[in] iDirection The direction in the planet frame.
	 * @return The world direction.
	 */
	[[nodiscard]] auto toWorldDirection(const math::vec3d& iDirection) const -> math::vec3d;

	/**
	 * @brief
	 *  A world position relative to the centre, in the planet frame.
	 * @param[in] iPosition The world position.
	 * @return The offset from the centre, in the planet frame.
	 */
	[[nodiscard]] auto toLocal(const math::vec3d& iPosition) const -> math::vec3d;

	/**
	 * @brief
	 *  A point of the planet frame in the world.
	 * @param[in] iOffset The offset from the centre, in the planet frame.
	 * @return The world position.
	 */
	[[nodiscard]] auto toWorld(const math::vec3d& iOffset) const -> math::vec3d;

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther The other frame.
	 * @return True when both frames are the same.
	 */
	auto operator==(const PlanetFrame& iOther) const -> bool;
};

/**
 * @brief
 *  The ground of a planet under a point.
 */
struct OWL_API PlanetGround {
	/// The ground point (the sea surface over the sea, the sea floor over a seabed).
	math::vec3d point{0.0, 0.0, 0.0};
	/// Unit normal of the ground there, pointing up.
	math::vec3d normal{0.0, 1.0, 0.0};
	/// Height of the ground above the sea surface, in metres (0 at sea, negative on a seabed).
	double height = 0.0;
};

/**
 * @brief
 *  What the path of a river of a planet is sampled from.
 */
struct OWL_API PlanetRiverSource {
	/// The river.
	PlanetRiver river;
	/// Its curve.
	math::SplineCurve curve;
	/// Transform of its entity, in the frame of the planet.
	math::mat4 local = math::identity<float, 4>();
};

/**
 * @brief
 *  The fields of a `Planet` its surface is made from, as authored.
 */
struct OWL_API PlanetSurfaceInputs {
	/// `Planet::graph`.
	std::string graph;
	/// `Planet::seed`.
	uint64_t seed = 0;
	/// `Planet::heightResolution`; 0 before a first check.
	uint32_t heightResolution = 0;
	/// `Planet::distinctSides`.
	bool distinctSides = false;
	/// `Planet::referenceResolution`.
	uint32_t referenceResolution = 0;
	/// `Planet::settings`.
	renderer::PlanetSettings settings;
	/// `PlanetRuntime::riverRevision`.
	uint32_t riverRevision = 0;
};

/**
 * @brief
 *  Runtime state of a planet: its surface and its terrain, never copied (a copied planet builds its own).
 */
struct OWL_API PlanetRuntime {
	/// The terrain, created when the planet is first drawn.
	shared<renderer::PlanetTerrain> terrain;
	/// The surface the terrain uses.
	shared<const renderer::PlanetSurface> surface;
	/// Graph, seed and resolution the surface was made from.
	std::string surfaceKey;
	/// Albedo atlas of the layers, made when a layer has a normal map.
	shared<renderer::gpu::Texture2D> layerAtlas;
	/// Normal atlas of the layers, made with the albedo atlas.
	shared<renderer::gpu::Texture2D> normalAtlas;
	/// Layer textures and normal maps the atlases were made from.
	std::string atlasKey;
	/// The rivers of the planet, read from its `PlanetRiver` children (`syncPlanetRivers`).
	std::vector<renderer::PlanetRiverPath> rivers;
	/// What each river was sampled from: `syncPlanetRivers` samples again the ones that changed only.
	std::vector<PlanetRiverSource> riverSources;
	/// Raised each time `rivers` changes.
	uint32_t riverRevision = 0;
	/// The authored fields `surface` was last found current for.
	PlanetSurfaceInputs checked;
	/// The surface building on the workers (`Planet::requestSurface`), taken by `Planet::getSurface` once built.
	shared<PlanetSurfaceBuild> build;

	/**
	 * @brief
	 *  An empty runtime.
	 */
	PlanetRuntime() = default;

	~PlanetRuntime() = default;

	/**
	 * @brief
	 *  A copy starts empty.
	 */
	PlanetRuntime(const PlanetRuntime& /*iOther*/) {}

	PlanetRuntime(PlanetRuntime&&) = default;

	/**
	 * @brief
	 *  A copy empties the runtime.
	 * @param[in] iOther The other runtime.
	 * @return This runtime.
	 */
	auto operator=(const PlanetRuntime& iOther) -> PlanetRuntime& {
		if (this != &iOther) {
			terrain.reset();
			surface.reset();
			surfaceKey.clear();
			layerAtlas.reset();
			normalAtlas.reset();
			atlasKey.clear();
			rivers.clear();
			riverSources.clear();
			riverRevision = 0;
			checked = {};
			build.reset();
		}
		return *this;
	}

	auto operator=(PlanetRuntime&&) -> PlanetRuntime& = default;
};

/**
 * @brief
 *  A planet drawn by a `RendererPlanet` layer: a cube-sphere terrain around the entity, its heights produced by a PCG
 *  graph (`output.height`), an atmosphere, and a scaled-space drawing far from it.
 *
 * The centre is the world position of the entity (its `WorldPosition` when it has one). The terrain chunks are built
 * in the background around the camera; the planet is picked in the viewport like a mesh.
 */
struct OWL_API Planet {
	/// Size, relief, colours, atmosphere and scaled space.
	renderer::PlanetSettings settings;
	/// The `.owlpcg` graph giving the heights (an `output.height` node); empty for the detail noise alone.
	std::string graph;
	/// Seed of the graph and of the detail noise.
	uint64_t seed = 0;
	/// Collision of the terrain with the physics.
	PlanetCollision collision;
	/// Side of the square region the graph is evaluated on, in cells.
	uint32_t heightResolution = 256;
	/// Each of the six sides has a relief of its own, for six times the memory, instead of one repeated as in a mirror.
	bool distinctSides = false;
	/// Side the sizes in cells of the graph are read against (0: `heightResolution`): a finer map only adds detail.
	uint32_t referenceResolution = 0;
	/// The planet hides the sun: the directional lights dim by the share of the sun disc it covers from the camera.
	bool eclipses = false;
	/// Directional light lighting the atmosphere, the clouds and the sea glint (0: the brightest directional light).
	core::UUID sun{0};
	/// Runtime: surface and terrain.
	PlanetRuntime m_runtime;

	/// Smallest height resolution.
	static constexpr uint32_t minHeightResolution = 8;
	/// Largest height resolution (a map wider than 2048 cells is held in 16 bits a cell: 32 MB at 4096).
	static constexpr uint32_t maxHeightResolution = 4096;

	/**
	 * @brief
	 *  Side the sizes of a graph are read against.
	 * @param[in] iReference The reference asked for (`referenceResolution`), 0 for none.
	 * @param[in] iSide Side of the map.
	 * @return The reference within the accepted resolutions, `iSide` without one.
	 */
	[[nodiscard]] static constexpr auto getReferenceSide(const uint32_t iReference, const uint32_t iSide) -> uint32_t {
		return iReference == 0 ? iSide : std::clamp(iReference, minHeightResolution, maxHeightResolution);
	}

	/**
	 * @brief
	 *  Get the display name for this component.
	 * @return The display name.
	 */
	static auto name() -> const char* { return "Planet"; }

	/**
	 * @brief
	 *  Get the YAML key for this component.
	 * @return The YAML key.
	 */
	static auto key() -> const char* { return "Planet"; }

	/**
	 * @brief
	 *  The fields referencing other entities, pointed at the copies when a subtree is duplicated.
	 * @return The pointers to those fields.
	 */
	static constexpr auto entityRefs() -> EntityRefs<Planet, 1> { return {&Planet::sun}; }

	/**
	 * @brief
	 *  Write this component to a YAML context.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read this component from a YAML node.
	 * @param[in] iNode The YAML node to read.
	 */
	void deserialize(const core::Serializer& iNode);

	/**
	 * @brief
	 *  The surface of the planet, made again when the graph, the seed, the resolution, the settings or the rivers
	 *  changed: the graph is read through the asset search paths and evaluated on a `heightResolution`² region.
	 *  While `requestSurface` builds it on the workers, the previous surface, null when there was none.
	 * @return The surface.
	 */
	auto getSurface() -> const shared<const renderer::PlanetSurface>&;

	/**
	 * @brief
	 *  Get the key of the surface the planet asks for: its graph, seed and height resolution.
	 * @return The key `getSurface` compares its cached surface by.
	 */
	[[nodiscard]] auto getSurfaceKey() const -> std::string;

	/**
	 * @brief
	 *  Take a surface built elsewhere (on a worker by `buildPlanetSurface`), so that `getSurface` does not build it.
	 * @param[in] iSurface The surface.
	 * @param[in] iKey The key of the planet it was built for (`getSurfaceKey` then).
	 * @return False, the surface left out, when the key or the settings of the planet changed since.
	 */
	auto adoptSurface(const shared<const renderer::PlanetSurface>& iSurface, const std::string& iKey) -> bool;

	/**
	 * @brief
	 *  Build the surface of the current graph, seed, height resolution and shape on the workers.
	 *
	 * Until it is built, `getSurface` keeps the previous surface, none for a planet never built: the planet is drawn and
	 * collides once it is. Nothing is built when the surface of those fields exists or is building already.
	 * @param[in] iScheduler The workers; null builds the surface at once.
	 */
	void requestSurface(core::task::Scheduler* iScheduler);

	/**
	 * @brief
	 *  Whether a surface asked by `requestSurface` is still building.
	 * @return True until the workers built the surface of the current fields.
	 */
	[[nodiscard]] auto isSurfaceBuilding() const -> bool;

	/**
	 * @brief
	 *  Whether `getSurface` gives a surface: false while the first surface of the planet builds on the workers.
	 * @return True when the planet can be drawn.
	 */
	auto hasSurface() -> bool;

	/**
	 * @brief
	 *  The terrain, created on the first call, using the current surface.
	 * @return The terrain.
	 */
	auto getTerrain() -> renderer::PlanetTerrain&;

	/**
	 * @brief
	 *  The ground under a point, along the line to the centre, in the planet frame.
	 * @param[in] iOffset The point, relative to the centre in the planet frame.
	 * @return The ground point, its normal (both in the planet frame) and its height above the sea.
	 */
	[[nodiscard]] auto getGround(const math::vec3d& iOffset) -> PlanetGround;
};

/**
 * @brief
 *  The frame of a planet entity: its world position (`WorldPosition` for a root entity) and its world rotation.
 * @param[in] iScene The scene of the entity.
 * @param[in] iPlanet The planet entity.
 * @return The frame, the world frame at the origin for an invalid entity.
 */
[[nodiscard]] OWL_API auto getPlanetFrame(const Scene& iScene, const Entity& iPlanet) -> PlanetFrame;

/**
 * @brief
 *  The spheres of every planet with `eclipses` on, for `renderer::computeSunVisibility`: no limit on their count.
 * @param[in] iScene The scene.
 * @param[in] iReceiver A planet left out (a point at its centre), null for none.
 * @param[out] oOccluders The spheres, cleared first; its capacity is kept, so a reused vector allocates nothing.
 */
OWL_API void collectSunOccluders(Scene& iScene, entt::entity iReceiver, std::vector<renderer::SunOccluder>& oOccluders);

/**
 * @brief
 *  Turn the wind of an `Atmosphere` gives the cloud shells of a planet: at the height of each shell, the steady wind
 *  (gusts left out) across the planet axis, over the radius of the shell.
 * @param[in] iAir The air of the planet entity.
 * @param[in] iSettings The planet settings, its shells.
 * @param[in] iAxis World direction of the planet axis.
 * @return The turn of each shell, in degrees per second; 0 for a ring, a shell past the top of the air or no wind.
 */
[[nodiscard]] OWL_API auto cloudWindSpins(const Atmosphere& iAir, const renderer::PlanetSettings& iSettings,
										  const math::vec3d& iAxis) -> std::array<float, renderer::g_planetMaxShells>;

/**
 * @brief
 *  The directional light that is the sun of a planet: its `sun` when that entity is an enabled, visible directional
 *  light, else the brightest enabled and visible directional light of the scene (illuminance times the luminance of
 *  its colour).
 * @param[in] iPlanet The entity holding the `Planet`.
 * @param[in] iEditorMode Visibility as the editor sees it (true) or as the game does (false).
 * @return The light entity, invalid when the scene has none.
 */
[[nodiscard]] OWL_API auto getPlanetSun(const Entity& iPlanet, bool iEditorMode = false) -> Entity;

/**
 * @brief
 *  A surface object of a planet, in the world.
 */
struct OWL_API PlanetObject {
	/// Where it stands, in the world, in metres.
	math::vec3d position{0.0, 0.0, 0.0};
	/// Its up, in the world.
	math::vec3d up{0.0, 1.0, 0.0};
	/// Radius of the sphere around its mesh at its scale, in metres (its scale when the mesh cannot be read).
	double radius = 0.0;
	/// Its uniform scale.
	float scale = 1.f;
	/// Index of its scatter rule.
	size_t rule = 0;
};

/**
 * @brief
 *  Which surface objects `getPlanetObjects` returns.
 */
struct OWL_API PlanetObjectFilter {
	/// Only the objects that collide (`PlanetScatterRule::collide`, from `collideScale` up).
	bool solid = false;
	/// Indices of the scatter rules asked for; empty for all.
	std::vector<size_t> rules;

	/**
	 * @brief
	 *  Check if objects of a rule can pass.
	 * @param[in] iIndex Index of the rule.
	 * @param[in] iRule The rule.
	 * @return False when none does.
	 */
	[[nodiscard]] auto accepts(size_t iIndex, const renderer::PlanetScatterRule& iRule) const -> bool;
};

/**
 * @brief
 *  The surface objects of a planet standing within a distance of a world position, from the cells and seeds the
 *  drawing uses, whatever is drawn. The cells are kept between calls, so it can be asked for every frame.
 * @param[in] iPlanet The entity holding the `Planet`.
 * @param[in] iPosition The world position, in metres.
 * @param[in] iRadius The distance, in metres.
 * @param[in] iFilter The objects asked for, all by default.
 * @return The objects; none when the entity has no `Planet` or no surface yet.
 */
[[nodiscard]] OWL_API auto getPlanetObjects(const Entity& iPlanet, const math::vec3d& iPosition, double iRadius,
											const PlanetObjectFilter& iFilter = {}) -> std::vector<PlanetObject>;

/**
 * @brief
 *  Add a stamp to the ground of a planet (a flat pad, a mound, a pit) and build its ground again on the workers; the
 *  drawing, the collision, the scattered objects and the ground queries take it once built.
 * @param[in] iPlanet The entity holding the `Planet`.
 * @param[in] iStamp The stamp.
 * @param[in] iLevelHere For a `Flatten` stamp: take the height of the ground at its centre as its height.
 * @return The number of stamps of the planet, 0 when the entity has no `Planet` or it holds `g_planetMaxStamps`.
 */
OWL_API auto addPlanetStamp(const Entity& iPlanet, renderer::PlanetStamp iStamp, bool iLevelHere) -> size_t;

/**
 * @brief
 *  The ground of a planet under a world position, along the line to its centre.
 * @param[in] iPlanet The entity holding the `Planet`.
 * @param[in] iPosition The world position, in metres.
 * @return The ground point, its normal (in the world) and its height above the sea; none when the entity has no
 *  `Planet`.
 */
[[nodiscard]] OWL_API auto getPlanetGround(const Entity& iPlanet, const math::vec3d& iPosition)
		-> std::optional<PlanetGround>;

/**
 * @brief
 *  The ground of a planet under many world positions, as `getPlanetGround`: the frame and the surface are fetched once.
 * @param[in] iPlanet The entity holding the `Planet`.
 * @param[in] iPositions The world positions, in metres.
 * @param[in] iNormals When false only the heights are computed: the points and the normals are left at zero.
 * @param[out] oGrounds One entry per position, in order, cleared first.
 * @return False when the entity has no `Planet`; the entries are then zeros.
 */
OWL_API auto getPlanetGrounds(const Entity& iPlanet, std::span<const math::vec3d> iPositions, bool iNormals,
							  std::vector<PlanetGround>& oGrounds) -> bool;

/**
 * @brief
 *  Build the surface of a planet away from its component: read the graph through the asset search paths, evaluate it
 *  and make the surface. A surface with the same graph text, seed, resolutions, shape mesh, settings, rivers and
 *  heights is returned again while it is alive or among the last few made, without being built. Safe on a worker
 *  thread: it touches no scene and no GPU resource.
 * @param[in] iGraph The `.owlpcg` graph (`Planet::graph`); empty for the detail noise alone.
 * @param[in] iSeed Seed of the graph and of the detail noise.
 * @param[in] iResolution Side of the region the graph is evaluated on, in cells.
 * @param[in] iSettings Settings of the planet (`Planet::settings`), clamped here.
 * @param[in] iRivers The rivers carved into the relief.
 * @param[in] iDistinctSides Whether each side has a relief of its own (`Planet::distinctSides`).
 * @param[in] iReferenceResolution Side the sizes of the graph are read against (`Planet::referenceResolution`).
 * @return The surface.
 */
[[nodiscard]] OWL_API auto buildPlanetSurface(const std::string& iGraph, uint64_t iSeed, uint32_t iResolution,
											  const renderer::PlanetSettings& iSettings,
											  const std::vector<renderer::PlanetRiverPath>& iRivers = {},
											  bool iDistinctSides = false, uint32_t iReferenceResolution = 0)
		-> shared<const renderer::PlanetSurface>;

/**
 * @brief
 *  Radius map of the mesh of a planet shape (`renderer::buildPlanetShapeMap`), read through the asset search paths.
 * @param[in] iMesh The mesh asset path.
 * @return The map, empty when the mesh cannot be read.
 */
[[nodiscard]] OWL_API auto loadPlanetShapeMap(const std::string& iMesh) -> renderer::PlanetShapeMap;

/**
 * @brief
 *  Height map produced by a PCG graph: the field of its `output.height` node, clamped to [0, 1].
 * @param[in] iGraphText The text of the `.owlpcg` file.
 * @param[in] iSourceName Name of the graph in the messages.
 * @param[in] iResolution Side of the region, in cells.
 * @param[in] iSeed Seed of the evaluation.
 * @param[in] iDistinctSides Whether each side has a relief of its own (`Planet::distinctSides`).
 * @param[in] iReferenceResolution Side the sizes of the graph are read against (`Planet::referenceResolution`).
 * @return The map, empty when the graph cannot be read, has no `output.height` node or fails.
 */
[[nodiscard]] OWL_API auto evaluatePlanetHeights(const std::string& iGraphText, const std::string& iSourceName,
												 uint32_t iResolution, uint64_t iSeed, bool iDistinctSides = false,
												 uint32_t iReferenceResolution = 0) -> renderer::PlanetHeightMap;

/// Folder of a game pack holding the height maps of its planets, baked at export.
inline constexpr std::string_view g_bakedPlanetHeightsFolder = "baked/planet_heights";

/**
 * @brief
 *  Key of the height map a graph gives: a hash of its text, the resolution (clamped as a planet clamps it), the seed,
 *  whether the sides are distinct, the reference resolution when it changes the map and the version of the baked map.
 * @param[in] iGraphText The text of the `.owlpcg` file.
 * @param[in] iResolution Side of the region, in cells.
 * @param[in] iSeed Seed of the evaluation.
 * @param[in] iDistinctSides Whether each side has a relief of its own (`Planet::distinctSides`).
 * @param[in] iReferenceResolution Side the sizes of the graph are read against (`Planet::referenceResolution`).
 * @return 32 hexadecimal digits.
 */
[[nodiscard]] OWL_API auto getPlanetHeightsKey(std::string_view iGraphText, uint32_t iResolution, uint64_t iSeed,
											   bool iDistinctSides = false, uint32_t iReferenceResolution = 0)
		-> std::string;

/**
 * @brief
 *  Path, in a game pack, of the baked height map of a key.
 * @param[in] iKey The key (`getPlanetHeightsKey`).
 * @return `baked/planet_heights/<key>.owlheights`.
 */
[[nodiscard]] OWL_API auto getBakedPlanetHeightsPath(std::string_view iKey) -> std::string;

/**
 * @brief
 *  Bytes of a baked height map: a versioned header holding its key and size, then the values.
 * @param[in] iMap The map.
 * @param[in] iKey Its key (`getPlanetHeightsKey`).
 * @return The bytes.
 */
[[nodiscard]] OWL_API auto encodePlanetHeights(const renderer::PlanetHeightMap& iMap, std::string_view iKey)
		-> std::vector<uint8_t>;

/**
 * @brief
 *  Read a baked height map.
 * @param[in] iBytes The bytes of `encodePlanetHeights`.
 * @param[in] iKey The key the map must have been baked for.
 * @return The map, none when the bytes are not a map of this version, or were baked for another key.
 */
[[nodiscard]] OWL_API auto decodePlanetHeights(std::span<const uint8_t> iBytes, std::string_view iKey)
		-> std::optional<renderer::PlanetHeightMap>;

/**
 * @brief
 *  Height map of a planet: the map baked at export when the open pack (or an asset directory) holds the one of this
 *  graph text, resolution and seed, else the one kept from the last evaluations, else the graph evaluated now
 *  (`evaluatePlanetHeights`) and kept, within 64 MiB of maps.
 * @param[in] iGraphText The text of the `.owlpcg` file.
 * @param[in] iSourceName Name of the graph in the messages.
 * @param[in] iResolution Side of the region, in cells.
 * @param[in] iSeed Seed of the evaluation.
 * @param[in] iDistinctSides Whether each side has a relief of its own (`Planet::distinctSides`).
 * @param[in] iReferenceResolution Side the sizes of the graph are read against (`Planet::referenceResolution`).
 * @return The map, empty when the graph cannot be read, has no `output.height` node or fails.
 */
[[nodiscard]] OWL_API auto loadPlanetHeights(const std::string& iGraphText, const std::string& iSourceName,
											 uint32_t iResolution, uint64_t iSeed, bool iDistinctSides = false,
											 uint32_t iReferenceResolution = 0) -> renderer::PlanetHeightMap;

/**
 * @brief
 *  Whether `loadPlanetHeights` still holds the evaluated map of a key: loading it again does not evaluate the graph.
 * @param[in] iKey The key (`getPlanetHeightsKey`).
 * @return True when the map is held.
 */
[[nodiscard]] OWL_API auto isPlanetHeightsKept(std::string_view iKey) -> bool;

}// namespace owl::scene::component
