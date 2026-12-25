/**
 * @file VolumePass.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "gpu/Texture.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer {
class Renderer;

/// Shape of a volume of participating medium, in the unit space of its entity.
enum struct VolumeShape : uint8_t {
	Box,///< The unit cube, centred (edges one unit long before the entity scale).
	Sphere,///< The sphere of diameter one, centred.
};

/// Where the density of a volume comes from.
enum struct VolumeSource : uint8_t {
	Noise,///< A fractal noise of a size and a coverage, drifting with the wind: fog banks, clouds.
	Texture,///< A 3D texture laid out as slices side by side in a 2D texture (`VolumeLook::textureSlices`).
	Grid,///< A grid written at run time (`VolumeGrid`): smoke injected by emitters and scripts.
};

/// Largest resolution of a `VolumeGrid` along each axis.
constexpr uint32_t g_maxVolumeGridResolution = 64;

/**
 * @brief
 *  A cubic grid of density written at run time, in the unit space of a volume ([0, 1] along each axis): puffs are
 *  injected, carried by a velocity and dissipated over time.
 *
 * The grid lives on the CPU; the volume pass uploads it when it changed (`getGeneration`).
 */
class OWL_API VolumeGrid final {
public:
	/**
	 * @brief
	 *  Make an empty grid.
	 * @param[in] iResolution Cells along each axis, clamped to 2 to `g_maxVolumeGridResolution`.
	 */
	explicit VolumeGrid(uint32_t iResolution = 32);
	~VolumeGrid() = default;
	VolumeGrid(const VolumeGrid&) = default;
	VolumeGrid(VolumeGrid&&) = default;
	auto operator=(const VolumeGrid&) -> VolumeGrid& = default;
	auto operator=(VolumeGrid&&) -> VolumeGrid& = default;

	/**
	 * @brief
	 *  Add a puff of density: a smooth ball whose density falls to 0 at its radius.
	 * @param[in] iCentre Centre of the puff, in the unit space of the grid ([0, 1] inside it).
	 * @param[in] iRadius Radius of the puff, in the unit space of the grid.
	 * @param[in] iAmount Density added at the centre.
	 */
	void inject(const math::vec3& iCentre, float iRadius, float iAmount);

	/**
	 * @brief
	 *  Carry the density by a uniform velocity (semi-Lagrangian, what leaves the grid is lost) and let it fade.
	 * @param[in] iVelocity Velocity, in grid units (the size of the grid) per second.
	 * @param[in] iHalfLife Seconds for the density to fall by half; 0 or less keeps it.
	 * @param[in] iSeconds Duration of the step, in seconds.
	 */
	void step(const math::vec3& iVelocity, float iHalfLife, float iSeconds);

	/**
	 * @brief
	 *  Empty the grid.
	 */
	void clear();

	/**
	 * @brief
	 *  Density at a point, interpolated between the cells.
	 * @param[in] iPoint The point, in the unit space of the grid.
	 * @return The density; 0 outside the grid.
	 */
	[[nodiscard]] auto sample(const math::vec3& iPoint) const -> float;

	/**
	 * @brief
	 *  Sum of the density of every cell.
	 * @return The total.
	 */
	[[nodiscard]] auto getTotal() const -> float;

	/**
	 * @brief
	 *  Cells along each axis.
	 * @return The resolution.
	 */
	[[nodiscard]] auto getResolution() const -> uint32_t { return m_resolution; }

	/**
	 * @brief
	 *  The cells, x fastest then y then z.
	 * @return The densities.
	 */
	[[nodiscard]] auto getCells() const -> std::span<const float> { return m_cells; }

	/**
	 * @brief
	 *  Counter increased at each change of the cells.
	 * @return The generation.
	 */
	[[nodiscard]] auto getGeneration() const -> uint64_t { return m_generation; }

	/**
	 * @brief
	 *  Whether every cell is empty.
	 * @return True when nothing is left to draw.
	 */
	[[nodiscard]] auto isEmpty() const -> bool { return m_empty; }

private:
	/**
	 * @brief
	 *  Index of a cell.
	 * @param[in] iX Cell along X.
	 * @param[in] iY Cell along Y.
	 * @param[in] iZ Cell along Z.
	 * @return The index in the cells.
	 */
	[[nodiscard]] auto indexOf(uint32_t iX, uint32_t iY, uint32_t iZ) const -> size_t {
		return (static_cast<size_t>(iZ) * m_resolution + iY) * m_resolution + iX;
	}

	/// Cells along each axis.
	uint32_t m_resolution = 32;
	/// Densities, x fastest.
	std::vector<float> m_cells;
	/// Scratch cells of a step.
	std::vector<float> m_scratch;
	/// Counter of the changes.
	uint64_t m_generation = 0;
	/// Whether every cell is empty.
	bool m_empty = true;
};

/**
 * @brief
 *  How a volume of participating medium looks: its medium and its density.
 */
struct OWL_API VolumeLook {
	/// Shape of the volume.
	VolumeShape shape = VolumeShape::Box;
	/// Where the density comes from.
	VolumeSource source = VolumeSource::Noise;
	/// Factor of the density.
	float density = 1.f;
	/// Extinction of the medium at density 1, per world unit: how fast it hides what is behind.
	float extinction = 1.f;
	/// Share of the extinction scattered (the rest is absorbed), per channel, sRGB as authored: white for clouds.
	math::vec3 albedo{0.9f, 0.9f, 0.9f};
	/// Anisotropy of the Henyey-Greenstein phase function, from -0.9 (back) to 0.9 (forward, a silver lining).
	float anisotropy = 0.2f;
	/// Size of the features of the noise, in world units.
	float noiseScale = 4.f;
	/// Share of the volume the noise fills, from 0 to 1.
	float coverage = 0.5f;
	/// Share of the size the density fades over towards the surface of the shape, from 0 to 1.
	float edgeFade = 0.2f;
	/// Number of slices of the 3D texture, laid out row by row in a square grid of the 2D texture.
	uint32_t textureSlices = 16;
};

/**
 * @brief
 *  Ray marches volumes of participating medium (`Volume` components) over the 3D scene, after the opaque world and
 *  before the blended meshes and the particles.
 *
 * `begin` gives the depth of the opaque world and the camera; `queue` records a volume; `flush` draws the recorded
 * volumes over the bound target (`RendererMesh::endScene` calls it before its blended meshes). A pixel marches from
 * the eye to the opaque depth through the shape, the light of the sun (`Renderer3D::getMediumLight`) attenuated by a
 * shorter march towards it and the sky ambient scattered by the phase function, then blends over the scene.
 */
class OWL_API VolumePass final {
public:
	/**
	 * @brief
	 *  Constructor.
	 * @param[in,out] ioRenderer The engine renderer.
	 */
	explicit VolumePass(Renderer& ioRenderer);
	~VolumePass();
	VolumePass(const VolumePass&) = delete;
	VolumePass(VolumePass&&) = delete;
	auto operator=(const VolumePass&) -> VolumePass& = delete;
	auto operator=(VolumePass&&) -> VolumePass& = delete;

	/**
	 * @brief
	 *  A volume to draw.
	 */
	struct Item {
		/// The look of the volume.
		const VolumeLook* look = nullptr;
		/// World matrix of the shape (the entity transform).
		math::mat4 model = math::identity<float, 4>();
		/// Offset of the noise, in world units (its drift with the wind).
		math::vec3 noiseOffset{0.f, 0.f, 0.f};
		/// The 3D texture of a `Texture` volume.
		shared<gpu::Texture2D> texture;
		/// The grid of a `Grid` volume.
		const VolumeGrid* grid = nullptr;
		/// Entity id written for picking.
		int32_t entityId = -1;
	};

	/**
	 * @brief
	 *  Measures of the pass.
	 */
	struct Stats {
		/// Volumes drawn.
		uint32_t volumes = 0;
		/// Grids uploaded.
		uint32_t uploads = 0;
		/// Volumes drawn into a shadow cascade.
		uint32_t shadows = 0;
	};

	/**
	 * @brief
	 *  Create the draw and its shader; nothing on the Null backend.
	 */
	void init();

	/**
	 * @brief
	 *  Release the GPU resources.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Start the volumes of a frame.
	 * @param[in] iSceneDepth Depth of the opaque world (`RenderGraph::TargetFormat::Depth`), null to march to the far
	 *  plane.
	 * @param[in] iInverseViewProjection Inverse of the device view-projection of the camera.
	 * @param[in] iEye World position of the camera.
	 * @param[in] iFrameSize Size of the frame, in pixels.
	 */
	void begin(const shared<gpu::Texture2D>& iSceneDepth, const math::mat4& iInverseViewProjection,
			   const math::vec3& iEye, const math::vec2ui& iFrameSize);

	/**
	 * @brief
	 *  Record a volume, drawn by the next `flush`.
	 * @param[in] iItem The volume; its look and its grid must live until the flush.
	 */
	void queue(const Item& iItem);

	/**
	 * @brief
	 *  Draw the recorded volumes over the bound target, far to near, and forget them.
	 */
	void flush();

	/**
	 * @brief
	 *  Draw the recorded volumes into the bound shadow cascade and forget them: each pixel marches its ray between the
	 *  near and the far plane of the orthographic camera given to `begin` and keeps the depth where the optical depth
	 *  passes a per-pixel threshold, so the opacity of a volume is the coverage of its shadow.
	 */
	void flushShadows();

	/**
	 * @brief
	 *  Whether volumes wait for a flush.
	 * @return True when some are recorded.
	 */
	[[nodiscard]] auto hasQueued() const -> bool;

	/**
	 * @brief
	 *  Set the steps of the march of a pixel through a volume (`QualitySettings::volumeSteps`).
	 * @param[in] iSteps The steps, at least 4.
	 */
	void setSteps(uint32_t iSteps);

	/**
	 * @brief
	 *  Steps of the march of a pixel through a volume.
	 * @return The steps.
	 */
	[[nodiscard]] auto getSteps() const -> uint32_t { return m_steps; }

	/**
	 * @brief
	 *  Measures since the last reset.
	 * @return The stats.
	 */
	[[nodiscard]] auto getStats() const -> Stats { return m_stats; }

	/**
	 * @brief
	 *  Reset the measures.
	 */
	void resetStats() { m_stats = {}; }

private:
	/// State of the pass.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, the queue).
	uniq<Data> mp_data;
	/// Steps of a march.
	uint32_t m_steps = 48;
	/**
	 * @brief
	 *  Draw the recorded volumes, over the scene or into a cascade.
	 * @param[in] iShadow True for a sun cascade.
	 */
	void draw(bool iShadow);
	/// Measures.
	Stats m_stats;
};

}// namespace owl::renderer
