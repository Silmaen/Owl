/**
 * @file RendererPlanet.h
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "Camera.h"
#include "MaterialGraph.h"
#include "PlanetMap.h"
#include "PlanetTerrain.h"
#include "core/Core.h"
#include "gpu/Texture.h"
#include "math/vectors.h"

#include <array>
#include <cstdint>
#include <string>

namespace owl::renderer {
class Renderer;


/**
 * @brief
 *  The surface block of the planet terrain as a program of the `mesh3d` shader, its key the hash of the code.
 * @param[in] iCode The expanded text of `shaders/planet/planet_terrain.slangh`.
 * @return The program, empty without code.
 */
[[nodiscard]] OWL_API auto makePlanetTerrainProgram(std::string iCode) -> MaterialProgram;

/**
 * @brief
 *  Whether a shell of a planet draws as a ray marched cloud layer for an eye (a volumetric `Clouds` shell, the eye
 *  less than its `volumetricRange` above the top of the layer), not as its textured sphere.
 * @param[in] iSettings The planet settings.
 * @param[in] iShell The shell, one of the settings.
 * @param[in] iPlacement Where the planet is drawn for the eye.
 * @return True when the layer is marched.
 */
[[nodiscard]] OWL_API auto isCloudLayerMarched(const PlanetSettings& iSettings, const PlanetShell& iShell,
											   const PlanetPlacement& iPlacement) -> bool;

/**
 * @brief
 *  The sun lighting the planets of a frame.
 */
struct OWL_API PlanetSun {
	/// Unit direction from the planets toward the sun.
	math::vec3 toSun{0.4f, 1.f, 0.6f};
	/// Linear colour times the illuminance of the sun, in lux (not exposed).
	math::vec3 illuminance{100000.f, 100000.f, 100000.f};
};

/**
 * @brief
 *  What a planet draw needs besides its terrain.
 */
struct OWL_API PlanetDrawParams {
	/// The planet settings.
	const PlanetSettings* settings = nullptr;
	/// Where it is drawn for the eye.
	PlanetPlacement placement;
	/// Eye position in the space of the model matrices (the scene's float space), in double.
	math::vec3d eye{0.0, 0.0, 0.0};
	/// World direction of the planet's X axis: the terrain is turned by the planet's rotation.
	math::vec3d axisX{1.0, 0.0, 0.0};
	/// World direction of the planet's Y axis.
	math::vec3d axisY{0.0, 1.0, 0.0};
	/// World direction of the planet's Z axis.
	math::vec3d axisZ{0.0, 0.0, 1.0};
	/// Entity id written for picking.
	int32_t entityId = -1;
	/// Textures of the shells of the settings, in order (null for a shell without one).
	std::array<shared<gpu::Texture2D>, g_planetMaxShells> shellTextures{};
	/// Time, in seconds, the spin of the shells turns from.
	double time = 0.0;
	/// Texture of the night lights of the settings (null without one).
	shared<gpu::Texture2D> nightTexture;
	/// Texture of the overlay of the settings (null without one).
	shared<gpu::Texture2D> overlayTexture;
	/// Albedo atlas of the layers (`buildPlanetLayerAtlas`), read when a layer has an albedo texture.
	shared<gpu::Texture2D> layerAtlas;
	/// Normal atlas of the layers, read when a layer has a normal map; null draws the normal of the ground.
	shared<gpu::Texture2D> normalAtlas;
	/// Turn the wind adds to each cloud shell about the planet axis, in degrees per second (`Atmosphere` wind).
	std::array<float, g_planetMaxShells> shellWindSpin{};
	/// March steps of the volumetric clouds (`QualitySettings::volumeSteps`).
	uint32_t cloudSteps = 32;
	/// Size of the frame the planet is drawn into, used when no framebuffer is bound.
	math::vec2ui frameSize{1, 1};
	/**
	 * @brief
	 *  Share of the stars 0, 1 and 2 (lights of type 6) the planet sees past the eclipses, below 0 for the share the
	 *  eye sees; the drawn scale of the placement gives the rest of `MeshDrawParams::starReceiver`.
	 */
	math::vec3 starsSeen{-1.f, -1.f, -1.f};
};

/**
 * @brief
 *  Draws planets: the terrain chunks through `Renderer3D` (lit by the scene lights and shadows like any mesh), then
 *  the atmosphere shells, blended, single scattering of the sun (Rayleigh and Mie) seen from inside or outside.
 */
class OWL_API RendererPlanet {
public:
	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit RendererPlanet(Renderer& ioRenderer);

	~RendererPlanet();

	RendererPlanet(const RendererPlanet&) = delete;

	RendererPlanet(RendererPlanet&&) = delete;

	auto operator=(const RendererPlanet&) -> RendererPlanet& = delete;

	auto operator=(RendererPlanet&&) -> RendererPlanet& = delete;

	/// Counters of a frame.
	struct Stats {
		/// Planets drawn.
		uint32_t planets = 0;
		/// Terrain chunks drawn.
		uint32_t chunks = 0;
		/// Of those, the chunks of open sea whose liquid surface is an instance of the shared grid.
		uint32_t seaPatches = 0;
		/// Instanced draws of those patches.
		uint32_t seaDraws = 0;
		/// Terrain chunks left out of the view of their pass (the camera or a shadow cascade).
		uint32_t culledChunks = 0;
		/// Atmosphere shells drawn.
		uint32_t atmospheres = 0;
		/// Planets drawn in scaled space.
		uint32_t scaled = 0;
		/// Shells (clouds, rings) drawn.
		uint32_t shells = 0;
		/// Of those, the volumetric cloud layers.
		uint32_t volumetricClouds = 0;
		/// Volumetric cloud layers marched into a cloud target (`drawClouds`).
		uint32_t marchedClouds = 0;
		/// Cloud targets filtered up into a layer (`setCloudComposite`).
		uint32_t cloudComposites = 0;
	};

	/**
	 * @brief
	 *  Create the atmosphere shell and its shader; nothing on the Null backend.
	 */
	void init();

	/**
	 * @brief
	 *  Release the GPU objects.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Whether `init` created the GPU objects.
	 * @return True when the atmospheres can be drawn.
	 */
	[[nodiscard]] auto isReady() -> bool;

	/**
	 * @brief
	 *  Open a frame for a camera (after `RendererMesh::beginScene`, which opens `Renderer3D`).
	 * @param[in] iCamera The camera.
	 */
	void beginScene(const Camera& iCamera);

	/**
	 * @brief
	 *  Set the sun of the frame.
	 * @param[in] iSun The sun.
	 */
	void setSun(const PlanetSun& iSun);

	/**
	 * @brief
	 *  The sun of the frame.
	 * @return The sun.
	 */
	[[nodiscard]] auto getSun() -> const PlanetSun&;

	/**
	 * @brief
	 *  Set the second sun of the planets drawn next (a binary star): it lights their atmospheres, clouds and rings
	 *  besides the sun; a black illuminance for none.
	 * @param[in] iSun The second sun.
	 */
	void setSecondSun(const PlanetSun& iSun);

	/**
	 * @brief
	 *  Bake the heights, the layers or the colours of a planet into an equirectangular texture, usable by a `UiImage`.
	 * @param[in] iSurface The surface of the planet.
	 * @param[in] iType What to write (`bakePlanetMap`).
	 * @param[in] iResolution Width of the texture in pixels, from 2 to `g_planetMapMaxWidth`; the height is half of it.
	 * @return The texture, null without a device.
	 */
	[[nodiscard]] auto bakeMap(const PlanetSurface& iSurface, PlanetMapType iType, uint32_t iResolution)
			-> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Bake a planet into an equirectangular texture, coloured and centred as asked.
	 * @param[in] iSurface The surface of the planet.
	 * @param[in] iOptions What to write and how.
	 * @return The texture, null without a device.
	 */
	[[nodiscard]] auto bakeMap(const PlanetSurface& iSurface, const PlanetMapOptions& iOptions)
			-> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Bake a planet on the workers into a runtime texture any number of widgets and materials may show.
	 *
	 * The texture exists at once, transparent, or with its previous picture when a texture of that name and size was
	 * requested before; the picture lands in it on the main thread once baked. A new request of the same name replaces
	 * the one in flight.
	 * @param[in] iName Name of the runtime texture.
	 * @param[in] iSurface The surface of the planet, kept until the bake ends.
	 * @param[in] iOptions What to write and how.
	 * @param[in,out] ioScheduler Scheduler running the bake, null to bake now.
	 * @return Its reference (`runtime://<name>`), empty without a name, a surface or a texture.
	 */
	auto requestMap(const std::string& iName, const shared<const PlanetSurface>& iSurface,
					const PlanetMapOptions& iOptions, core::task::Scheduler* ioScheduler) -> std::string;

	/**
	 * @brief
	 *  Whether the last map requested under a name holds its picture.
	 * @param[in] iName Name given to `requestMap`.
	 * @return True once baked, false while it is or for a name never requested.
	 */
	[[nodiscard]] auto isMapReady(const std::string& iName) const -> bool;

	/**
	 * @brief
	 *  Bake a map of the surface a terrain draws.
	 * @param[in] iTerrain The terrain of the planet.
	 * @param[in] iType What to write.
	 * @param[in] iResolution Width of the texture in pixels.
	 * @return The texture, null when the terrain has no surface yet.
	 */
	[[nodiscard]] auto bakeMap(const PlanetTerrain& iTerrain, PlanetMapType iType, uint32_t iResolution)
			-> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Draw the terrain of a planet now and queue its atmosphere for `endScene`.
	 * @param[in] iTerrain The terrain, updated for this eye.
	 * @param[in] iParams The draw parameters.
	 */
	void drawPlanet(const PlanetTerrain& iTerrain, const PlanetDrawParams& iParams);

	/**
	 * @brief
	 *  Draw the queued atmospheres, the farthest first, and close the frame. With a cloud composite set, the volumetric
	 *  cloud layers draw as that target filtered up, in their place among the shells; otherwise each is marched here.
	 */
	void endScene();

	/**
	 * @brief
	 *  Draw the next planets as a depth pass (the ground only) and keep the volumetric cloud layers they would draw, for
	 *  `drawClouds`. Off by default.
	 * @param[in] iCapture True to keep them, false to stop.
	 */
	void setCloudCapture(bool iCapture);

	/**
	 * @brief
	 *  March the kept volumetric cloud layers into the bound target (cleared to transparent), the farthest first, with a
	 *  premultiplied colour; each ray stops at the scene depth. The kept layers are then dropped.
	 * @param[in] iSceneDepth Depth of the planet layer (`RenderGraph::TargetFormat::Depth`), of any size.
	 */
	void drawClouds(const shared<gpu::Texture2D>& iSceneDepth);

	/**
	 * @brief
	 *  Set the cloud target `endScene` filters up in place of its volumetric cloud layers.
	 * @param[in] iClouds The target `drawClouds` wrote; null marches the layers in `endScene`.
	 * @param[in] iSceneDepth The depth given to `drawClouds`.
	 */
	void setCloudComposite(const shared<gpu::Texture2D>& iClouds, const shared<gpu::Texture2D>& iSceneDepth);

	/// Distance from the eye, in metres, under which a liquid shows and reflects the scene.
	static constexpr double g_liquidSceneDistance = 4000.0;

	/**
	 * @brief
	 *  Keep the liquid surfaces near the eye out of `drawPlanet`, for `drawLiquids` to draw over the finished scene.
	 * @param[in] iDeferred True to keep those drawn from now on, dropping the ones already kept; false to draw them.
	 */
	void setLiquidsDeferred(bool iDeferred);

	/**
	 * @brief
	 *  Leave the liquid surfaces out of `drawPlanet`: the depth of the beds under them.
	 * @param[in] iHidden True to leave them out.
	 */
	void setLiquidsHidden(bool iHidden);

	/**
	 * @brief
	 *  Check whether liquid surfaces wait for `drawLiquids`.
	 * @return True when some do.
	 */
	[[nodiscard]] auto hasDeferredLiquids() const -> bool;

	/**
	 * @brief
	 *  Draw the liquid surfaces kept, showing the scene through them and, by the quality, reflected on them.
	 * @param[in] iColor Copy of the linear colour of the scene, null to draw them opaque under the sky only.
	 * @param[in] iDepth Copy of its depth, of the same size.
	 */
	void drawLiquids(const shared<gpu::Texture2D>& iColor, const shared<gpu::Texture2D>& iDepth);

	/**
	 * @brief
	 *  Counters since the last reset.
	 * @return The counters.
	 */
	[[nodiscard]] auto getStats() -> Stats;

	/**
	 * @brief
	 *  Reset the counters.
	 */
	void resetStats();

private:
	/// State of the renderer.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, batches).
	uniq<Data> mp_data;
	/// The frame state (queued atmospheres, sun, statistics), alive whether the renderer runs or not.
	struct Frame;
	/// The frame state.
	uniq<Frame> mp_frame;
};

}// namespace owl::renderer
