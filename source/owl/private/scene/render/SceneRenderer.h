/**
 * @file SceneRenderer.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "math/Frustum.h"
#include "math/Transform.h"
#include "math/box.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"
#include "renderer/Camera.h"
#include "renderer/ClipSpace.h"
#include "renderer/EnvironmentMap.h"
#include "renderer/LensFlare.h"
#include "renderer/Lighting2D.h"
#include "renderer/LocalShadows.h"
#include "renderer/MeshMerge.h"
#include "renderer/MotionTable.h"
#include "renderer/PlanetScatter.h"
#include "renderer/PlasmaPass.h"
#include "renderer/ReflectionProbes.h"
#include "renderer/RenderGraph.h"
#include "renderer/RenderLayer.h"
#include "renderer/Renderer3D.h"
#include "renderer/RendererPlanet.h"
#include "renderer/Residency.h"
#include "renderer/ShadowCache.h"
#include "renderer/ShadowCascades.h"
#include "renderer/SunOcclusion.h"
#include "renderer/TemporalAntiAliasing.h"
#include "renderer/utils/ImpostorAtlas.h"
#include "renderer/utils/ScatterCullingPass.h"
#include "scene/Accessibility.h"
#include "scene/component/DebrisField.h"
#include "scene/render/AssemblyFlex.h"
#include "scene/render/ImpostorLook.h"
#include "scene/render/ScatterModels.h"

#include <entt/entt.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::renderer {
class MaterialLibrary;
class MeshResource;
class Renderer;
}// namespace owl::renderer

namespace owl::renderer::gpu {
class TextureCube;
}// namespace owl::renderer::gpu

namespace owl::scene {
class Entity;
class Scene;
struct Layer2DLighting;
namespace component {
struct AssemblyDrawing;
struct Environment;
struct MeshRenderer;
struct PlanetFrame;
struct PlasmaGlow;
struct ProceduralSky;
struct RenderTarget;
}// namespace component
}// namespace owl::scene

/**
 * @brief
 *  Frame orchestration of a scene.
 *
 * Owned by its `Scene`, which keeps the data and the hierarchy. The scene renderer records the frame graph of the
 * renderer stack (shadow cascades, local shadows, reflection probes, environment, occlusion, world layers, pixel art,
 * depth effects, post-process, outline, overlays and HUD) and keeps the render state the passes carry from frame to
 * frame. It reads the scene through its public API and, as a friend, its world-transform cache and spatial index.
 */
namespace owl::scene::render {

/// The meshes a layer depth pass draws.
enum struct DepthKind : uint8_t {
	Opaque,///< The opaque meshes (and the planets).
	Both,///< The opaque and the blended meshes.
	Blended///< The blended meshes only.
};

/**
 * @brief
 *  The rails clock at the drawn instant: the last tick's time, less the part of that tick the physics blend has not
 *  reached yet, as the `Orbit` and `Spin` poses are drawn.
 * @param[in] iScene The scene.
 * @return The time, in seconds.
 */
[[nodiscard]] OWL_API auto getDrawnRailsTime(const Scene& iScene) -> double;

/// The layer atlases of a planet made on the workers.
struct PlanetAtlasBuild {
	/// Guards the levels and `pending`.
	std::mutex mutex;
	/// Layer images the atlases are made from.
	std::string key;
	/// Levels of the albedo atlas, none without albedo.
	renderer::gpu::TextureLevels albedo;
	/// Levels of the normal atlas, none without normal maps.
	renderer::gpu::TextureLevels normal;
	/// Atlases still being made.
	uint32_t pending = 2;
};

/// What the residency of a planet keeps from frame to frame.
struct PlanetResidency {
	/// Bytes of the chunks of the whole terrain, last measured.
	uint64_t fullChunks = 0;
	/// Bytes of the chunks of the far terrain, last measured.
	uint64_t farChunks = 0;
	/// Bytes of the layer atlases, last made.
	uint64_t atlases = 0;
	/// Whether the atlases were given back.
	bool atlasesReleased = false;
	/// The atlases being made on the workers.
	shared<PlanetAtlasBuild> atlasBuild;
	/// Residency of the last frame (a change is logged).
	renderer::Residency residency = renderer::Residency::Full;
	/// Frames since the last change, until its memory is logged.
	uint32_t settleFrames = 0;
	/// Bytes held at the last residency update.
	uint64_t bytes = 0;
	/// Bytes held before the last change.
	uint64_t bytesBefore = 0;
};

/**
 * @brief
 *  Records and runs the render passes of one scene.
 */
class SceneRenderer final {
public:
	SceneRenderer(const SceneRenderer&) = delete;
	SceneRenderer(SceneRenderer&&) = delete;
	auto operator=(const SceneRenderer&) -> SceneRenderer& = delete;
	auto operator=(SceneRenderer&&) -> SceneRenderer& = delete;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in,out] ioScene The scene drawn.
	 */
	explicit SceneRenderer(Scene& ioScene);
	~SceneRenderer();

	/**
	 * @brief
	 *  Draw the scene from a camera through the renderer stack.
	 * @param[in] iCamera The camera of the view.
	 */
	void renderView(const renderer::Camera& iCamera);

	/**
	 * @brief
	 *  Draw the HUD alone over a cleared frame, for a disabled main camera: no world, light or post-process pass.
	 */
	void renderHudOnly();

	/**
	 * @brief
	 *  Draw every enabled `RenderTarget` camera of the scene into its framebuffer.
	 * @param[in] iWarmUp True for a warm-up draw, whose pipelines may be missing.
	 */
	void renderTargets(bool iWarmUp = false);

	/**
	 * @brief
	 *  Draw the world and the HUD into a framebuffer nobody shows, the planet images decoded on the workers.
	 * @param[in] iCamera The camera entity.
	 * @param[in] iTarget The framebuffer.
	 * @return True when no planet image is still being decoded.
	 */
	auto warmUp(const Entity& iCamera, renderer::gpu::Framebuffer& iTarget) -> bool;

	/**
	 * @brief
	 *  Shadow maps drawn and kept by the last frame, render targets included.
	 * @return The counters.
	 */
	[[nodiscard]] auto getShadowStats() const -> const renderer::ShadowCacheStats& { return m_shadowStats; }

	/**
	 * @brief
	 *  Residency of the planets of the scene (`ResidencyPolicy` from the graphics quality).
	 * @return The counters; `residentBytes` holds what the bodies hold now (maps, chunks, atlases, height maps).
	 */
	[[nodiscard]] auto getResidencyStats() const -> renderer::ResidencyStats;

	/**
	 * @brief
	 *  Bytes one planet holds now.
	 * @param[in] iPlanet The planet entity.
	 * @return The bytes of its relief map, chunks, atlases and height map, and whether it is far.
	 */
	[[nodiscard]] auto getBodyMemory(entt::entity iPlanet) const -> std::optional<renderer::PlanetMemory>;

	/**
	 * @brief
	 *  Advance the clock of the residency (real seconds, not the scaled time of the scene).
	 * @param[in] iSeconds Seconds of the frame.
	 */
	void advanceResidencyClock(const double iSeconds) { m_residencyClock += iSeconds; }

	/**
	 * @brief
	 *  Whether a visible emitter fades against the 3D geometry (`softDistance` above 0).
	 * @return True when the frame records a depth pass for the soft particles.
	 */
	[[nodiscard]] auto hasSoftParticles() const -> bool;

	/**
	 * @brief
	 *  Whether a visible `Decal` is enabled.
	 * @return True when the frame records the effect depth pass for the decals.
	 */
	[[nodiscard]] auto hasDecals() const -> bool;

	/**
	 * @brief
	 *  Whether a visible mesh draws a material of a graph reading the scene behind (`MaterialProgram::readsScene`).
	 * @return True when the frame copies the scene before each mesh layer and records the effect depth.
	 */
	[[nodiscard]] auto hasSceneReaders() const -> bool;

	/**
	 * @brief
	 *  Draw the decals routed to the current mesh layer over what it drew, projected onto the scene depth.
	 * @param[in] iDepth The depth of the 3D scene of the frame.
	 */
	void renderDecals(const shared<renderer::gpu::Texture2D>& iDepth);

	/**
	 * @brief
	 *  Whether an enabled `RenderTarget` draws a layer of the stack alone (isolated view).
	 * @param[in] iLayerName The name of the layer.
	 * @return True when the main view must leave the layer out.
	 */
	[[nodiscard]] auto isLayerIsolated(const std::string& iLayerName) const -> bool;

	/**
	 * @brief
	 *  Whether the stack holds a world-space 2D layer tested against the depth (or turned to the camera).
	 * @return True when such a layer exists.
	 */
	[[nodiscard]] auto hasDepthTested2DLayer() const -> bool;

	/**
	 * @brief
	 *  Whether the layer being drawn accepts an entity.
	 * @param[in] iEntity The entity.
	 * @return True when the entity belongs to the current layer.
	 */
	[[nodiscard]] auto layerAccepts(const Entity& iEntity) const -> bool;

	/**
	 * @brief
	 *  The first layer of the stack that draws its own entities and has content.
	 * @return The layer, or null.
	 */
	[[nodiscard]] auto getSelfDrawnLayer() const -> shared<renderer::RenderLayer>;

	/**
	 * @brief
	 *  Project a world point of an entity to the viewport through the camera of its layer.
	 * @param[in] iEntity The entity, whose `RendererTag` names its layer.
	 * @param[in] iWorld The world point.
	 * @param[in] iViewport The viewport size.
	 * @return The viewport point, nothing outside a frame.
	 */
	[[nodiscard]] auto projectToViewport(const Entity& iEntity, const math::vec3& iWorld,
										 const math::vec2ui& iViewport) const -> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Project a point of the scene to the viewport as a camera draws it (`Scene::worldToViewport`).
	 * @param[in] iWorld The point, in the space of the scene.
	 * @param[in] iCamera The camera entity; empty for the camera of the frame being drawn, else the primary one.
	 * @param[in] iRouted Entity whose layer projects the point; empty for the first layer.
	 * @return The viewport point, nothing without a camera.
	 */
	[[nodiscard]] auto worldToViewport(const math::vec3& iWorld, const Entity& iCamera, const Entity& iRouted) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Project a world position, in double, to the viewport (`Scene::worldPositionToViewport`).
	 * @param[in] iPosition The world position, the floating origin included.
	 * @param[in] iCamera The camera entity; empty for the camera of the frame being drawn, else the primary one.
	 * @return The viewport point, nothing without a camera.
	 */
	[[nodiscard]] auto worldPositionToViewport(const math::vec3d& iPosition, const Entity& iCamera) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  World transform of a camera in the space of the scene as the frame draws it: composed in double for a child, as
	 *  the entities it looks at, so a camera carried by a turning planet does not shake against its ground.
	 * @param[in] iCamera The camera entity.
	 * @return The transform.
	 */
	[[nodiscard]] auto getCameraTransform(const Entity& iCamera) const -> math::Transform;

	/**
	 * @brief
	 *  Project a point of an entity, given in its own frame, composed in double (`Scene::entityToViewport`).
	 * @param[in] iEntity The entity, whose layer projects the point.
	 * @param[in] iOffset The point in the frame of the entity.
	 * @param[in] iCamera The camera entity; empty for the camera of the frame being drawn, else the primary one.
	 * @return The viewport point, nothing without a camera.
	 */
	[[nodiscard]] auto entityToViewport(const Entity& iEntity, const math::vec3& iOffset, const Entity& iCamera) const
			-> std::optional<renderer::ViewportPoint>;

	/**
	 * @brief
	 *  Position of the viewer: the primary player, else the camera of the frame being drawn.
	 * @return The position, nothing without a player outside a frame.
	 */
	[[nodiscard]] auto getViewerPosition() const -> std::optional<math::vec3>;

	/**
	 * @brief
	 *  Gather the 2D lights and occluders of the layer being drawn and give them to the 2D renderer.
	 * @param[in] iEditorMode True for the editor view.
	 * @param[in] iLayer How the layer takes its lighting.
	 */
	void applyLighting2D(bool iEditorMode, const Layer2DLighting& iLayer);

	/**
	 * @brief
	 *  The 2D lighting gathered by the last `applyLighting2D`.
	 * @return The lights and occluders.
	 */
	[[nodiscard]] auto getLighting2D() const -> const renderer::Lighting2D& { return m_lighting2D; }

	/**
	 * @brief
	 *  Reflection probes of the last frame, as `Renderer3D` reads them.
	 * @return The probes.
	 */
	[[nodiscard]] auto getReflectionProbes() const -> std::span<const renderer::ReflectionProbeData> {
		return m_probeData;
	}

	/**
	 * @brief
	 *  Probe captures recorded since the scene was created.
	 * @return The count.
	 */
	[[nodiscard]] auto getReflectionProbeCaptureCount() const -> uint64_t { return m_probeCaptureCount; }

	/**
	 * @brief
	 *  Forget the per-pass answers of `layerHasContent` (the world changed).
	 */
	void clearLayerContentCache() { m_layerContentCache.clear(); }

private:
	/**
	 * @brief
	 *  The renderer of the scene's engine context.
	 * @return The renderer.
	 */
	[[nodiscard]] auto rendering() const -> renderer::Renderer&;

	/// The scene drawn.
	Scene& m_scene;
	/// Per-frame state and draw steps of `render2D`, defined with it.
	struct Render2DContext;
	/// Candidates and passes of `recordReflectionProbePasses`, defined with it.
	struct ProbePassRecorder;
	/**
	 * @brief
	 *  Draw the 2D entities routed to the 2D layer being drawn: sprites, animated sprites, circles, texts and raycast
	 *  plates, turned to the camera and sorted by their view distance in a layer of a 3D scene.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void render2D(bool iEditorMode);
	/**
	 * @brief
	 *  Per-pass cache of `layerHasContent`, populated lazily by the render-stack walk and dropped at the start of every
	 *  update tick, so a stable scene does not scan its views again at every frame.
	 */
	mutable std::unordered_map<std::string, bool> m_layerContentCache;
	/// Spheres of the planets casting eclipses, gathered again at each `getSunVisibilityFrom` in a kept buffer.
	mutable std::vector<renderer::SunOccluder> m_sunOccluders;
	/**
	 * @brief
	 *  Draw the elements.
	 */
	void render();
	/**
	 * @brief
	 *  Collect Sprite/AnimatedSprite entities and submit them to the raycast renderer.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void renderRaycastSprites(bool iEditorMode);
	/**
	 * @brief
	 *  Collect `RaycastDoor` and `RaycastPushWall` entities accepted by the current
	 *  raycast layer and submit them to `RendererRaycast::drawDynamicWalls`.
	 *
	 * Runs between the raycast layer's `onRender` (whose tilemap walls fill the per-column zBuffer with
	 * the static tilemap depths) and `renderRaycastSprites` (which uses that
	 * zBuffer for billboard occlusion), so a closed door correctly hides what
	 * lies behind it from both walls and sprites.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void renderRaycastDynamicWalls(bool iEditorMode);
	/**
	 * @brief
	 *  Build/cache the GPU resources for voxel worlds (meshes, textures, pipeline).
	 *
	 *  Called by `renderWithStack` before the first layer records a draw, so the editor and the runner share one
	 *  path: the voxel pipeline is created against the bound render target and no GPU resource is created mid-pass.
	 */
	void prepareVoxelRenderData();
	/**
	 * @brief
	 *  Upload the changed tilemap chunks of every visible tilemap entity (`RendererTilemap::prepareTilemap`).
	 *
	 *  Called by `renderWithStack` before the first layer records a draw, so no chunk upload splits a render pass.
	 */
	void prepareTilemapRenderData();
	/**
	 * @brief
	 *  Resolve the mesh of every `MeshRenderer` through the engine context's mesh cache and upload its GPU mesh.
	 *
	 *  Called by `renderWithStack` before the first layer records a draw, so no mesh upload splits a render pass; a
	 *  mesh whose file changed (hot reload) is fetched again.
	 */
	void prepareMeshRenderData();
	/**
	 * @brief
	 *  Draw every visible `MeshRenderer` entity accepted by the current mesh layer through `RendererMesh`.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void renderMeshes(bool iEditorMode);
	/**
	 * @brief
	 *  Whether a mesh is an agent of a depth-sorted area, or its child: drawn flat at the depth of its feet, it is hidden
	 *  whole or not at all.
	 * @param[in] iEntity The mesh entity.
	 * @return True when it is drawn flat.
	 */
	[[nodiscard]] auto isFlatInDepth(entt::entity iEntity) const -> bool;

	/**
	 * @brief
	 *  Queue the `Polyline`s of the current 3D layer on the mesh renderer (`RendererMesh::drawPolyline`), their world
	 *  points taken from the world origin of the scene.
	 * @param[in] iEditorMode Whether the editor visibility applies.
	 */
	void renderPolylines(bool iEditorMode);
	/**
	 * @brief
	 *  Get the fraction of the screen height a mesh covers, seen from the camera of the last main pass.
	 * @param[in] iMesh The mesh.
	 * @param[in] iModel Its model matrix.
	 * @return The screen size, for the level-of-detail pick.
	 */
	[[nodiscard]] auto getScreenSize(const renderer::MeshResource& iMesh, const math::mat4& iModel) const -> float;
	/**
	 * @brief
	 *  Draw the particle emitters and the trails accepted by the current particle layer through `RendererParticles`.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void renderParticles(bool iEditorMode);
	/**
	 * @brief
	 *  Draw the planets accepted by the current planet layer through `RendererPlanet`.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void renderPlanets(bool iEditorMode);
	/**
	 * @brief
	 *  Lay the air of a planet with `atmosphereVeilObjects` over the meshes of the current layer: the planet drawn by
	 *  the stack whose atmosphere the eye is the deepest in, or else the nearest to.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void applyAirVeil(bool iEditorMode);
	/**
	 * @brief
	 *  Update the terrain of every planet for the render camera (selection, background builds, uploads).
	 *
	 *  Called by `renderWithStack` before the first layer records a draw: the uploads would split a render pass.
	 */
	void preparePlanetRenderData();
	/**
	 * @brief
	 *  Hand the bytes of the planets to the residency manager and decide what each keeps next frame (after the main
	 *  view, the render targets reported before it).
	 */
	void updateResidency();
	/**
	 * @brief
	 *  Size a sphere covers on the screen of the render camera.
	 * @param[in] iRadius Radius of the sphere.
	 * @param[in] iDistance Distance from the eye to its centre.
	 * @return The diameter, in pixels of the frame drawn.
	 */
	[[nodiscard]] auto getScreenPixels(double iRadius, double iDistance) const -> float;
	/**
	 * @brief
	 *  Run the pending GPU simulation steps of the particle emitters and sort them for the render camera.
	 *
	 *  Called by `renderWithStack` before the first layer records a draw: the compute dispatches would split a render
	 *  pass.
	 */
	void prepareParticleRenderData();
	/**
	 * @brief
	 *  Gather the lights that flare for the render camera, the brightest first, into `m_flareSources`.
	 * @return The number of sources.
	 */
	auto collectFlareSources() -> size_t;
	/**
	 * @brief
	 *  Resolve the material of one slot of a mesh renderer: its `.owlmat` (or the file's own material), its overrides,
	 *  then the component's texture and transparency.
	 * @param[in,out] ioMeshRenderer The component, its mesh loaded.
	 * @param[in] iSlot Index of the slot.
	 * @param[in,out] ioLibrary The material library.
	 */
	void resolveMaterialSlot(component::MeshRenderer& ioMeshRenderer, size_t iSlot,
							 renderer::MaterialLibrary& ioLibrary);
	/**
	 * @brief
	 *  Draw every visible `VoxelWorld` entity accepted by the current voxel layer
	 *  through `RendererVoxel`.
	 * @param[in] iEditorMode True if the scene is being drawn for the editor view.
	 */
	void renderVoxelWorlds(bool iEditorMode);
	/**
	 * @brief
	 *  Draw the world-space overlays (voxel targeted-block highlight + aiming crosshair) through the active camera.
	 *
	 * Both the block wireframe and the crosshair are emitted as world-space lines
	 * in a single `Renderer2D` scene that uses `iCamera` directly, so they project
	 * exactly like the voxel world (no manual screen projection) and never mix a
	 * second 2D camera into the frame.
	 * @param[in] iCamera The active perspective camera.
	 */
	void renderOverlays(const renderer::Camera& iCamera);
	/**
	 * @brief
	 *  Draw the active transient toast message as a screen-space overlay.
	 */
	void renderToast();
	/**
	 * @brief
	 *  Orchestrate per-layer rendering using the engine's active `RenderStack`.
	 *
	 * Falls back to a single pass when the stack is empty. Centralises the
	 * `Renderer2D::resetStats / beginScene / endScene` book-keeping.
	 * @param[in] iCamera The camera used for the rendering passes.
	 */
	void renderWithStack(const renderer::Camera& iCamera);
	/**
	 * @brief
	 *  Add one frame-graph pass per renderer-stack layer with content, each drawing into the scene colour.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iSceneColor The linear scene colour target.
	 */
	void recordWorldPasses(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Add the pass giving the effects of the 3D layers (soft particles, decals, volumes, plasma glows, materials
	 *  reading the scene) a depth to read: every 3D layer drawn into one target, or a copy taken in the world passes.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iEditorMode Whether the scene is edited.
	 * @param[in] iSceneReaders Whether a material reads the scene behind it.
	 */
	void recordEffectDepth(renderer::RenderGraph& ioGraph, bool iEditorMode, bool iSceneReaders);
	/**
	 * @brief
	 *  Draw one layer of the stack in its world pass, with the inputs its effects read.
	 * @param[in] iContext The pass.
	 * @param[in] iIndex Index of the layer in the stack.
	 */
	void drawWorldLayer(const renderer::RenderGraph::PassContext& iContext, size_t iIndex);
	/**
	 * @brief
	 *  Run a layer of the stack from its viewport to its decals: frame, entities and end of frame.
	 * @param[in] iContext The pass.
	 * @param[in] iIndex Index of the layer in the stack.
	 */
	void runStackLayer(const renderer::RenderGraph::PassContext& iContext, size_t iIndex);
	/**
	 * @brief
	 *  Add the editor passes: one world-space 2D composite, then the 3D layers with content in editing.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iSceneColor The linear scene colour target.
	 * @param[in] iEditorMode The scene is being edited.
	 */
	void recordEditorPasses(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iSceneColor,
							bool iEditorMode);
	/**
	 * @brief
	 *  Hand the visible `Light` entities to `Renderer3D` and, when a directional light casts shadows, add one
	 *  frame-graph pass per cascade drawing the opaque meshes and voxel worlds into its shadow map; the point and
	 *  spot lights casting shadows get theirs from `recordLocalShadowPasses`.
	 * @param[in,out] ioGraph The frame graph.
	 */
	void recordLightPasses(renderer::RenderGraph& ioGraph);
	/**
	 * @brief
	 *  Share of the sun disc the render camera sees past the planets casting eclipses (`Planet::eclipses`).
	 * @param[in] iToSun World direction toward the sun.
	 * @param[in] iAngularRadius Angular radius of the sun disc, in radians.
	 * @return 1 in full light, 0 in the umbra of a planet; 1 without such a planet.
	 */
	[[nodiscard]] auto getSunVisibility(const math::vec3& iToSun, float iAngularRadius) const -> float;
	/**
	 * @brief
	 *  Share of the sun disc a point sees past the planets casting eclipses, a receiver planet left out.
	 * @param[in] iFrom World position of the point.
	 * @param[in] iToSun World direction toward the sun.
	 * @param[in] iAngularRadius Angular radius of the sun disc, in radians.
	 * @param[in] iReceiver The planet the point is the centre of, which hides nothing from it; null for none.
	 * @return 1 in full light, 0 in the umbra of a planet; 1 without such a planet.
	 */
	[[nodiscard]] auto getSunVisibilityFrom(const math::vec3d& iFrom, const math::vec3& iToSun, float iAngularRadius,
											entt::entity iReceiver) const -> float;
	/**
	 * @brief
	 *  Add a directional light with a `Star` to the lights of the frame: a light of type 6 at the star.
	 * @param[in] iLight The entity holding the `Light` and the `Star`.
	 * @param[in] iEye World position of the eye.
	 * @param[in] iIndex Index of the star among the stars of the frame.
	 * @return The direction the light travels at the eye.
	 */
	auto pushStarLight(const Entity& iLight, const math::vec3d& iEye, float iIndex) -> math::vec3;
	/**
	 * @brief
	 *  Add the light of the glowing rivers and lakes near the eye to the lights of the frame, as rectangles facing up.
	 * @param[in] iEye World position of the eye.
	 */
	void pushLiquidLights(const math::vec3d& iEye);
	/**
	 * @brief
	 *  World position the draws of the view are relative to: the scene origin, or the eye of a far view.
	 * @return The origin of the drawn space.
	 */
	[[nodiscard]] auto getViewOrigin() const -> const math::vec3d&;
	/**
	 * @brief
	 *  World transform of an entity in the drawn space: the one of the scene, or in a far view the one rebuilt from
	 *  the double position of its root relative to the eye, so the bodies near a far camera keep their precision.
	 * @param[in] iEntity The entity.
	 * @return The transform.
	 */
	[[nodiscard]] auto drawnWorld(const Entity& iEntity) const -> math::Transform;
	/**
	 * @brief
	 *  World transform of an entity relative to a world position, composed in double from its root's pose.
	 * @param[in] iEntity The entity.
	 * @param[in] iOrigin The world position the transform is relative to.
	 * @return The transform.
	 */
	[[nodiscard]] auto worldRelativeTo(const Entity& iEntity, const math::vec3d& iOrigin) const -> math::Transform;
	/**
	 * @brief
	 *  A camera as it projects the world: the camera, its viewport and the world position its view is relative to.
	 */
	struct ProjectionView {
		/// The camera, its transform set.
		renderer::Camera camera;
		/// World position the view is relative to.
		math::vec3d origin;
		/// Viewport size in pixels.
		math::vec2ui viewport;
	};
	/**
	 * @brief
	 *  The view a projection goes through: the frame being drawn, or the camera entity (the primary one when empty).
	 * @param[in] iCamera The camera entity, or empty.
	 * @return The view, nothing without a camera.
	 */
	[[nodiscard]] auto projectionView(const Entity& iCamera) const -> std::optional<ProjectionView>;
	/**
	 * @brief
	 *  Project a point of the drawn space of a view through the layer of an entity.
	 * @param[in] iView The view.
	 * @param[in] iRouted Entity whose layer projects the point; empty for the first layer.
	 * @param[in] iPoint The point, relative to the origin of the view.
	 * @return The viewport point.
	 */
	[[nodiscard]] auto projectInView(const ProjectionView& iView, const Entity& iRouted, const math::vec3& iPoint) const
			-> renderer::ViewportPoint;
	/**
	 * @brief
	 *  World position of an entity in double: its root's `WorldPosition` plus the float offset of its hierarchy.
	 * @param[in] iEntity The entity.
	 * @return The position.
	 */
	[[nodiscard]] auto getPreciseWorldPosition(const Entity& iEntity) const -> math::vec3d;
	/**
	 * @brief
	 *  A view-projection of the drawn space taken to the space of the scene, for the spatial indices.
	 * @param[in] iViewProjection The view-projection of the drawn space.
	 * @return The view-projection in the space of the scene.
	 */
	[[nodiscard]] auto getCullingViewProjection(const math::mat4& iViewProjection) const -> math::mat4;
	/**
	 * @brief
	 *  The suns of a planet as it sees them from its centre: its `sun` alone when set, else the two brightest
	 *  directional lights there, the second one left out under `g_starLightThreshold` of the first.
	 * @param[in] iPlanet The planet entity.
	 * @param[in] iCentre World position of its centre.
	 * @param[in] iEditorMode Visibility as the editor sees it.
	 * @return The suns, eclipses applied; nothing for a scene without a directional light.
	 */
	[[nodiscard]] auto getPlanetSuns(const Entity& iPlanet, const math::vec3d& iCentre, bool iEditorMode) const
			-> std::array<std::optional<renderer::PlanetSun>, 2>;

	/**
	 * @brief
	 *  The sun disc and the stars an `Environment` asks its sky to draw at the resolution of the screen.
	 * @param[in] iEnvironment The environment.
	 * @param[in] iEntity Its entity.
	 * @param[in] iIntensity The luminance of its sky, in nits, the sky blend included.
	 * @return The bodies, none when it asks for neither.
	 */
	[[nodiscard]] auto getEnvironmentBodies(const component::Environment& iEnvironment, const Entity& iEntity,
											float iIntensity) const -> renderer::SkyBodies;
	/**
	 * @brief
	 *  Add the shadow passes of the point and spot lights nearest to the camera, within the budget of the backend:
	 *  one map per spot light, six faces copied into a cube per point light.
	 * @param[in,out] ioGraph The frame graph.
	 */
	void recordLocalShadowPasses(renderer::RenderGraph& ioGraph);
	/**
	 * @brief
	 *  Add the shadow passes of the ranked spot and point lights whose kept map is stale (`ShadowCachePolicy`); the
	 *  others sample the map an earlier frame drew.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iSpots The spot lights, ranked.
	 * @param[in] iPoints The point lights, ranked.
	 * @param[in] iPolicy When a kept map is drawn again.
	 */
	void recordKeptLocalShadowPasses(renderer::RenderGraph& ioGraph, std::span<const renderer::ShadowCandidate> iSpots,
									 std::span<const renderer::ShadowCandidate> iPoints,
									 const renderer::ShadowCachePolicy& iPolicy);
	/**
	 * @brief
	 *  Add the pass drawing the depth of one spot light map, from the light camera of the last spot shadow.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iTarget The depth target of the map.
	 */
	void addSpotShadowPass(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iTarget);
	/**
	 * @brief
	 *  Add the passes drawing the six faces of the given point shadow cubes into the face targets, the faces of one
	 *  size sharing a target.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iCubes Indices of the point shadow cubes of the frame to draw.
	 */
	void addPointFacePasses(renderer::RenderGraph& ioGraph, std::span<const size_t> iCubes);
	/**
	 * @brief
	 *  When the kept shadow maps are drawn again, from the graphics quality.
	 * @return The policy; disabled when `QualitySettings::shadowCacheFrames` is 1.
	 */
	[[nodiscard]] auto getShadowCachePolicy() const -> renderer::ShadowCachePolicy;
	/// Shadow maps kept for one view.
	struct ShadowView;
	/// The casters a shadow pass draws.
	enum struct ShadowCasters : uint8_t {
		All,///< Every one.
		Resting,///< Those the kept map of a cascade holds.
		Moving///< Those drawn over a copy of it.
	};
	/**
	 * @brief
	 *  Sample a cascade through a copy of its kept map with the moving casters drawn over, made by a pass when asked.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in,out] ioView The kept cascades.
	 * @param[in] iIndex The cascade.
	 * @param[in] iDraw Whether the copy is made this frame rather than kept from an earlier one.
	 */
	void composeCascade(renderer::RenderGraph& ioGraph, ShadowView& ioView, uint32_t iIndex, bool iDraw);
	/**
	 * @brief
	 *  Hand the settings of one cascade to the lighting and add the pass drawing its map, when it is drawn.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iIndex Index of the cascade.
	 * @param[in,out] ioKept The maps kept between frames, nullptr without the cache.
	 * @param[in] iRedraw What the cache decided for the cascade.
	 */
	void recordCascadePass(renderer::RenderGraph& ioGraph, uint32_t iIndex, ShadowView* ioKept,
						   renderer::ShadowRedraw iRedraw);
	/**
	 * @brief
	 *  Draw casters into the bound map of a cascade: meshes, voxel worlds, and but for the resting ones the particles
	 *  and the volumes.
	 * @param[in] iIndex The cascade.
	 * @param[in] iCasters The casters drawn.
	 */
	void renderCascade(uint32_t iIndex, ShadowCasters iCasters);
	/**
	 * @brief
	 *  Whether the running shadow pass leaves a mesh to another pass of its cascade.
	 * @param[in] iHandle The entity.
	 * @return True when it is not drawn.
	 */
	[[nodiscard]] auto isLeftOutOfShadowPass(entt::entity iHandle) const -> bool;
	/**
	 * @brief
	 *  Find the merge drawing each mesh caster, and count the casters drawn.
	 */
	void collectShadowRoots();
	/**
	 * @brief
	 *  The kept cascades of the view being drawn, their maps made at a size; the views unused for a while go.
	 * @param[in] iResolution Size of the maps, in texels.
	 * @param[in] iCount Number of cascades.
	 * @return The view.
	 */
	auto getShadowView(uint32_t iResolution, uint32_t iCount) -> ShadowView&;
	/// What a kept shadow map last saw of the casters.
	struct ShadowSeen {
		/// Spatial pass of the scene.
		uint32_t spatialPass = 0;
		/// Visibility generation of the scene.
		uint64_t visibility = 0;
		/// Revision of the casters no box tells about (voxel meshes, scatter rules, editor or Play).
		uint64_t revision = 0;
		/// Scatter cells arrived so far.
		uint64_t scatter = 0;
	};
	/**
	 * @brief
	 *  The casters changed since a kept map last looked, and mark them seen.
	 * @param[in,out] ioSeen What the map saw, brought up to date.
	 * @param[in] iAnchor The frame the map rides, the world by default.
	 * @param[in] iAnchorBefore That frame when the map last looked.
	 * @return The changes; their boxes live until the next call.
	 */
	auto collectShadowChanges(ShadowSeen& ioSeen, const renderer::ShadowAnchor& iAnchor = {},
							  const renderer::ShadowPose& iAnchorBefore = {}) -> renderer::ShadowChanges;
	/**
	 * @brief
	 *  The frame the kept cascades of the view being drawn could ride: the planet whose ground its eye is near, else
	 *  the root its camera hangs from.
	 * @param[in] iEye World position of the eye.
	 * @param[in] iShadowDistance Reach of the cascades, in metres.
	 * @return The frame, the world in the editor.
	 */
	[[nodiscard]] auto findShadowAnchor(const math::vec3d& iEye, float iShadowDistance) const -> renderer::ShadowAnchor;
	/**
	 * @brief
	 *  The point the shadow texel grid of the cascades goes through: a point kept on the ground of the planet whose
	 *  ground the eye is near, moving with the planet; the origin of the drawn frame when no planet is near.
	 * @param[in] iEye World position of the eye.
	 * @param[in] iShadowDistance Reach of the cascades, in metres.
	 * @return The point, in the frame of the camera position (`ShadowCascadeSettings::snapOrigin`).
	 */
	[[nodiscard]] auto getShadowSnapOrigin(const math::vec3d& iEye, float iShadowDistance) -> math::vec3;
	/**
	 * @brief
	 *  Choose the frame the kept cascades of a view ride this frame: the candidate, or the world while a caster of the
	 *  cascades stands still in it.
	 * @param[in,out] ioView The view.
	 * @param[in] iCandidate The candidate (`findShadowAnchor`).
	 * @return The frame now, and the frame when the view was last drawn.
	 */
	auto selectShadowAnchor(ShadowView& ioView, const renderer::ShadowAnchor& iCandidate)
			-> std::pair<renderer::ShadowAnchor, renderer::ShadowPose>;
	/**
	 * @brief
	 *  Whether a caster the cascades cover stands still in the world this frame.
	 * @param[in] iView The view, with the rigid bodies of its last frame.
	 * @param[in] iIgnored Key of a body not to look at.
	 * @return True when one does.
	 */
	[[nodiscard]] auto hasStillCaster(const ShadowView& iView, uint64_t iIgnored) -> bool;
	/**
	 * @brief
	 *  Collect the casters moving as rigid bodies this frame: planets, voxel worlds, debris fields near the eye.
	 * @param[in] iEye World position of the eye.
	 */
	void collectShadowBodies(const math::vec3d& iEye);
	/**
	 * @brief
	 *  Prepare the changes no spatial update tells of a frame: the animated skinned meshes, the animated casters.
	 */
	void prepareShadowChanges();
	/**
	 * @brief
	 *  Give `Renderer3D` the reflection probes nearest to the camera, within the budget of the backend, and add the
	 *  passes capturing the ones that need it: six faces of the scene into level 0 of the cube, then each prefiltered
	 *  level from the one above it. A probe is captured when it first shows, moves, changes size, is asked to
	 *  (`captureRequest`, `requestReflectionProbeCapture`, the environment finishing to load) and, for a realtime one,
	 *  in turn with the others, one per frame.
	 * @param[in,out] ioGraph The frame graph.
	 */
	void recordReflectionProbePasses(renderer::RenderGraph& ioGraph);
	/**
	 * @brief
	 *  Draw the sky and the 3D layers seen by one face camera of a probe, without reflection probes.
	 * @param[in] iCamera The face camera.
	 * @param[in] iFaceSize Size of the face, in texels.
	 */
	void renderProbeFace(const renderer::Camera& iCamera, uint32_t iFaceSize);
	/**
	 * @brief
	 *  Declare the reads of the shadow maps of the frame on a pass that samples them.
	 * @param[in,out] ioBuilder The builder of the pass.
	 */
	void readShadowTargets(renderer::RenderGraph::PassBuilder& ioBuilder) const;
	/**
	 * @brief
	 *  Declare the reads of a pass drawing a 3D layer: the shadow maps, the reflection probes and the occlusion.
	 * @param[in,out] ioBuilder The builder of the pass.
	 */
	void readWorldInputs(renderer::RenderGraph::PassBuilder& ioBuilder) const;
	/**
	 * @brief
	 *  Add the depth of field and the motion blur of the render camera after the world passes, with the depth of the
	 *  3D layers they read.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iSceneColor The linear scene colour.
	 * @param[in] iFrameSize Size of the frame.
	 * @return The colour the bloom and the encoding read: the scene colour without any of these effects.
	 */
	auto recordDepthEffects(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iSceneColor,
							const math::vec2ui& iFrameSize) -> renderer::RenderGraph::Resource;
	/**
	 * @brief
	 *  Record the occlusion passes when a mesh layer with content asks for them: the depth of the mesh and voxel
	 *  occluders seen by the render camera, then the pyramid the mesh layers test their opaque meshes against.
	 * @param[in,out] ioGraph Graph of the frame.
	 */
	void recordOcclusionPasses(renderer::RenderGraph& ioGraph);
	/**
	 * @brief
	 *  Hand the first visible `Environment` to `Renderer3D` (loading and prefiltering its image on a worker the first
	 *  time) and, when it shows the sky, add the sky pass drawing into the scene colour.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iSceneColor The linear scene colour target.
	 */
	void recordEnvironmentPass(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Add the outline of `m_outline` to a frame graph: its silhouette, the depth of the scene, then the line over the
	 *  display target. Nothing without an outline, or when its subtree holds no mesh.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iTarget The display target.
	 * @param[in] iSceneColor The linear scene colour, whose depth hides the line.
	 */
	void recordOutlinePasses(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iTarget,
							 renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Copy the depth of the scene colour bound by a world pass into the effect depth, when it is made of copies.
	 * @param[in] iContext The context of the pass.
	 */
	void copyEffectDepth(const renderer::RenderGraph::PassContext& iContext) const;
	/**
	 * @brief
	 *  Check whether a liquid surface of a planet layer is near enough to show the scene through it and on it.
	 * @param[in] iLayer Name of the layer.
	 * @param[in] iEditorMode True in the editor.
	 * @return True when one may be, with the `liquidDetail` of the quality above 0.
	 */
	[[nodiscard]] auto hasNearLiquids(const std::string& iLayer, bool iEditorMode) const -> bool;
	/**
	 * @brief
	 *  Prepare the copy of the scene the near liquids of a planet layer read, and choose the layer drawing them.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iIndex Index of the planet layer in the stack.
	 * @param[in] iInPlace True to draw them in the planet layer even when a mesh layer follows.
	 * @param[in] iMultisampled True when the layer draws multisampled.
	 */
	void recordLiquidScene(renderer::RenderGraph& ioGraph, size_t iIndex, bool iInPlace, bool iMultisampled);
	/**
	 * @brief
	 *  Copy the scene drawn so far, then draw the liquid surfaces kept by the planet renderer over it.
	 * @param[in] iContext The context of the pass.
	 */
	void drawSceneLiquids(const renderer::RenderGraph::PassContext& iContext) const;
	/// Where the depth the effects of the frame read comes from.
	enum struct EffectDepth : uint8_t {
		/// Copies of the depth of the scene colour: every layer draws straight into it.
		Scene,
		/// Copies of the depth of the reduced target every 3D layer draws in.
		Reduced,
		/// A pass of its own drawing the 3D scene: the layers draw in several targets.
		Drawn,
	};
	/**
	 * @brief
	 *  Choose where the effect depth of the frame comes from, after the targets its layers draw in.
	 * @param[in] iEditorMode True in the editor.
	 * @return The source of the depth.
	 */
	[[nodiscard]] auto selectEffectDepth(bool iEditorMode) const -> EffectDepth;
	/**
	 * @brief
	 *  Check whether the main view is drawn with the temporal anti-aliasing: on in the quality, in Play, not an
	 *  isometric camera.
	 * @param[in] iCamera The camera of the view.
	 * @return True when it is.
	 */
	[[nodiscard]] auto usesTemporalAntiAliasing(const renderer::Camera& iCamera) const -> bool;
	/**
	 * @brief
	 *  End the frame of the shadow counters: the main view joins the render targets drawn before it.
	 */
	void endShadowStatistics();

	/**
	 * @brief
	 *  Get the camera of what is drawn or placed after the temporal resolve: the one of the frame, without its jitter.
	 * @return The camera; only valid while a frame is recorded or drawn.
	 */
	[[nodiscard]] auto getSteadyCamera() const -> const renderer::Camera& {
		return mp_unjitteredCamera != nullptr ? *mp_unjitteredCamera : *mp_renderCamera;
	}

	/**
	 * @brief
	 *  Get the samples the 3D layers of the frame are drawn with: one when the temporal anti-aliasing smooths them.
	 * @return The samples per pixel.
	 */
	[[nodiscard]] auto getFrameSamples() const -> uint32_t;
	/**
	 * @brief
	 *  Add the temporal resolve of a jittered frame, after its depth effects.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iColor The linear colour after the depth effects.
	 * @param[in] iSceneColor The scene colour, whose depth reprojects the history.
	 * @param[in] iFrameSize Size of the frame.
	 * @return The resolved colour, or `iColor` for a frame without jitter.
	 */
	auto recordTemporalResolve(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iColor,
							   renderer::RenderGraph::Resource iSceneColor, const math::vec2ui& iFrameSize)
			-> renderer::RenderGraph::Resource;
	/**
	 * @brief
	 *  Tell whether what is drawn now is the main view of a frame with the temporal anti-aliasing, whose entities leave
	 *  their drawn pose in `m_motions`.
	 * @return True in the draws of that view, false in the shadow maps and the masks.
	 */
	[[nodiscard]] auto recordsMotions() const -> bool;
	/**
	 * @brief
	 *  Leave the pose an entity is drawn with in `m_motions`; nothing outside the draws of `recordsMotions`.
	 * @param[in] iEntity The entity whose id its pixels hold.
	 * @param[in] iModel The matrix it is drawn with.
	 * @param[in] iSeeThrough Whether the scene shows through it.
	 * @return True when the entity moved since the previous frame.
	 */
	auto recordMotion(entt::entity iEntity, const math::mat4& iModel, bool iSeeThrough) -> bool;
	/**
	 * @brief
	 *  Find the body the main camera follows: the nearest dynamic body above it in its hierarchy, else the root of
	 *  that hierarchy, else the dynamic body or assembly root nearest to the eye.
	 * @param[in] iEye World position of the eye.
	 * @return The body in its drawn pose, an identifier of 0 for none.
	 */
	[[nodiscard]] auto getTemporalAnchor(const math::vec3d& iEye) const -> renderer::TemporalAntiAliasing::Anchor;
	/**
	 * @brief
	 *  Start drawing and prefiltering the procedural sky on a worker when its inputs changed and no drawing runs; the
	 *  previous sky stays lit until the new one is ready.
	 * @param[in] iSky The sky of the environment.
	 */
	void requestProceduralSky(const component::ProceduralSky& iSky);
	/**
	 * @brief
	 *  Draw the opaque geometry of the 3D layers (meshes, voxel worlds) with the current camera; used by the shadow
	 *  passes.
	 * @param[in] iCamera The camera drawing the geometry.
	 * @param[in] iMeshesOnly Whether only the mesh layers draw (an outline mask), the voxel worlds left out.
	 */
	void renderShadowCasters(const renderer::Camera& iCamera, bool iMeshesOnly = false);
	/**
	 * @brief
	 *  Draw the particles casting shadows (`ParticleEmitterSettings::castShadows`) into a sun shadow cascade.
	 * @param[in] iCamera The light camera of the cascade.
	 */
	void renderParticleShadows(const renderer::Camera& iCamera);
	/**
	 * @brief
	 *  Draw the volumes that cast shadows into the bound sun cascade.
	 * @param[in] iCamera The camera of the cascade.
	 */
	void renderVolumeShadows(const renderer::Camera& iCamera);
	/**
	 * @brief
	 *  Whether a volume of participating medium is drawn.
	 * @return True when an enabled, visible `Volume` exists.
	 */
	[[nodiscard]] auto hasVolumes() const -> bool;
	/**
	 * @brief
	 *  Record the volumes of the current 3D layer in the volume pass, drawn by the mesh layer before its blended meshes.
	 * @param[in] iDepth Depth of the opaque world.
	 */
	void queueVolumes(const shared<renderer::gpu::Texture2D>& iDepth);
	/**
	 * @brief
	 *  Record the volumes and the plasma glows of the current mesh layer, drawn by it before its blended meshes.
	 * @param[in] iContext The pass drawing the layer, which reads the effect depth.
	 */
	void queueEffects(const renderer::RenderGraph::PassContext& iContext);
	/// The air a `PlasmaGlow` meets.
	struct PlasmaWind {
		/// Direction the air goes, in world space (of any length).
		math::vec3 along{0.f, 0.f, 1.f};
		/// Strength of the glow.
		float strength = 0.f;
	};
	/**
	 * @brief
	 *  The air a `PlasmaGlow` meets: that of the atmosphere, or the authored one.
	 * @param[in] iEntity The entity of the glow.
	 * @param[in] iGlow The glow.
	 * @return The air.
	 */
	[[nodiscard]] auto getPlasmaWind(const Entity& iEntity, const component::PlasmaGlow& iGlow) const -> PlasmaWind;
	/**
	 * @brief
	 *  The box of the visible meshes of a subtree along some axes: one box for a merged assembly and its moving parts.
	 * @param[in] iRoot Root of the subtree.
	 * @param[in] iAxes Matrix from the world to the axes.
	 * @return The box, none without a mesh.
	 */
	[[nodiscard]] auto getCraftBounds(entt::entity iRoot, const math::mat4& iAxes) -> std::optional<math::box3f>;
	/**
	 * @brief
	 *  Choose the plasma glows of the view: the ones on screen that show the most, `renderer::g_maxPlasmas` at most.
	 */
	void selectPlasmas();
	/**
	 * @brief
	 *  Choose the plasma glows of the view and add the passes drawing the shape of each, read by the 3D passes.
	 * @param[in,out] ioGraph The frame graph.
	 */
	void recordPlasmaPasses(renderer::RenderGraph& ioGraph);
	/**
	 * @brief
	 *  Whether a mesh pass draws the merged assemblies, or the parts of its subtree one by one.
	 * @param[in] iRoot Root of the subtree the pass draws alone, `entt::null` for every mesh.
	 * @return True for the merges.
	 */
	[[nodiscard]] auto drawsMergesOf(entt::entity iRoot) const -> bool;
	/**
	 * @brief
	 *  Whether a planet of a layer draws a ray marched cloud layer for the render camera (`isCloudLayerMarched`).
	 * @param[in] iLayerName Name of the planet layer.
	 * @param[in] iEditorMode True in the editor (its visibility flags).
	 * @return True when the layer needs its cloud passes.
	 */
	[[nodiscard]] auto hasMarchedClouds(const std::string& iLayerName, bool iEditorMode) const -> bool;

	/**
	 * @brief
	 *  The scale the visible planets in scaled space share for an eye (`renderer::getScaledSpaceScale`).
	 * @param[in] iEye The eye in world coordinates.
	 * @param[in] iEditorMode Whether the editor visibility rules apply.
	 * @return The scale, 1 when no planet is in scaled space.
	 */
	[[nodiscard]] auto getScaledSpaceScale(const math::vec3d& iEye, bool iEditorMode) const -> double;
	/**
	 * @brief
	 *  Add the cloud passes of a planet layer to a frame graph: the depth of the layer, then its volumetric clouds
	 *  marched against it into a target at the `cloudScale` of the graphics quality, filtered up by the layer.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iIndex Index of the layer in the stack.
	 */
	void recordCloudPasses(renderer::RenderGraph& ioGraph, size_t iIndex);

	/**
	 * @brief
	 *  Add the copy of the scene drawn so far to a frame graph, read by the materials of a mesh layer that read the
	 *  scene behind them.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iIndex Index of the layer in the stack.
	 * @param[in] iSceneColor The scene colour target.
	 */
	void recordSceneBehindPass(renderer::RenderGraph& ioGraph, size_t iIndex,
							   renderer::RenderGraph::Resource iSceneColor);

	/**
	 * @brief
	 *  Give the 3D renderer the scene drawn before a layer and the effect depth, when a material of the layer reads them.
	 * @param[in] iContext The context of the pass.
	 * @param[in] iIndex Index of the layer in the stack.
	 */
	void bindSceneBehind(const renderer::RenderGraph::PassContext& iContext, size_t iIndex);

	/**
	 * @brief
	 *  Whether a layer of the stack draws nothing in this frame: the editor skips the raycaster, an empty layer, one a
	 *  render target leaves out or one isolated for the render targets.
	 * @param[in] iLayer The layer.
	 * @param[in] iEditorMode Whether the editor draws.
	 * @return True when the layer is skipped.
	 */
	[[nodiscard]] auto isLayerSkipped(const renderer::RenderLayer& iLayer, bool iEditorMode) const -> bool;
	/**
	 * @brief
	 *  Declare the cloud targets of a layer as read by the pass drawing it (nothing when it has none).
	 * @param[in,out] ioBuilder The builder of the pass.
	 * @param[in] iIndex Index of the layer in the stack.
	 */
	void readCloudTargets(renderer::RenderGraph::PassBuilder& ioBuilder, size_t iIndex) const;
	/**
	 * @brief
	 *  Add a 3D layer drawn as pixel art to a frame graph: its colour and its depth at the low resolution of its
	 *  `PixelArtSettings`, then their composite over the scene colour.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iIndex Index of the layer in the stack.
	 * @param[in] iSceneColor The linear scene colour.
	 */
	void recordPixelArtPasses(renderer::RenderGraph& ioGraph, size_t iIndex,
							  renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Get the size of the reduced target of the 3D layers: the frame times the render scale of the quality.
	 * @return The size, in pixels.
	 */
	[[nodiscard]] auto getReducedSize() const -> math::vec2ui;
	/**
	 * @brief
	 *  Check whether a layer draws in the shared reduced target of a run.
	 * @param[in] iIndex Index of the layer in the stack.
	 * @return True when it does.
	 */
	[[nodiscard]] auto isInReducedRun(size_t iIndex) const -> bool;
	/**
	 * @brief
	 *  Start a run of consecutive 3D layers at the render scale: its reduced target, filled with the scene so far.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iSceneColor The linear scene colour.
	 * @param[in] iOverScene Whether a layer was drawn before the run; the target starts cleared otherwise.
	 * @return The index of the run in `m_reducedRuns`.
	 */
	auto openReducedRun(renderer::RenderGraph& ioGraph, renderer::RenderGraph::Resource iSceneColor, bool iOverScene)
			-> size_t;
	/**
	 * @brief
	 *  End a run of layers at the render scale: its composite over the scene colour, then the polylines of its layers.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iRun Index of the run in `m_reducedRuns`.
	 * @param[in] iSceneColor The linear scene colour.
	 */
	void closeReducedRun(renderer::RenderGraph& ioGraph, size_t iRun, renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Add a 3D layer drawn multisampled to a frame graph (the MSAA of the graphics quality): its colour into the
	 *  multisampled target, resolved at its unbind, its depth at the frame size, then their composite over the scene
	 *  colour.
	 * @param[in,out] ioGraph The graph of the frame.
	 * @param[in] iIndex Index of the layer in the stack.
	 * @param[in] iSceneColor The linear scene colour.
	 */
	void recordMsaaPasses(renderer::RenderGraph& ioGraph, size_t iIndex, renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Add the pass drawing the polylines of a composited 3D layer into the scene colour, at the frame size, tested
	 *  against the depth the composite wrote: a reduced or multisampled layer leaves its lines to it.
	 * @param[in,out] ioGraph The frame graph.
	 * @param[in] iIndex Index of the layer in the stack.
	 * @param[in] iSceneColor The linear scene colour.
	 */
	void recordCompositePolylines(renderer::RenderGraph& ioGraph, size_t iIndex,
								  renderer::RenderGraph::Resource iSceneColor);
	/**
	 * @brief
	 *  Take the meshes of the scatter rules of the planets from the mesh cache and upload them (before the layers draw).
	 */
	void preparePlanetScatter();
	/**
	 * @brief
	 *  Queue the scattered objects of the planets near the camera in the mesh layer (instanced by `RendererMesh`).
	 * @param[in] iEditorMode Whether the scene is edited.
	 */
	void renderPlanetScatter(bool iEditorMode);
	/**
	 * @brief
	 *  Take the meshes of the debris fields from the mesh cache and upload them (before the layers draw).
	 */
	void prepareDebrisFields();
	/**
	 * @brief
	 *  Queue the objects of the debris fields near the camera in the mesh layer (instanced by `RendererMesh`).
	 * @param[in] iEditorMode Whether the scene is edited.
	 */
	void renderDebrisFields(bool iEditorMode);
	/**
	 * @brief
	 *  Draw one layer of the stack into the multisampled target, sized to the frame and holding the scene drawn so far.
	 * @param[in] iIndex Index of the layer in the stack.
	 * @param[in] iSceneColor The linear scene colour, copied into the target first.
	 * @param[in] iSceneDepth The depth of the layers before, copied into the target with the colour (invalid: none).
	 * @param[in] iContext Context of the running pass.
	 */
	void renderMultisampledLayer(size_t iIndex, renderer::RenderGraph::Resource iSceneColor,
								 renderer::RenderGraph::Resource iSceneDepth,
								 const renderer::RenderGraph::PassContext& iContext);
	/**
	 * @brief
	 *  Draw the opaque meshes of one layer of the stack as depth (a shadow pass with the current camera).
	 * @param[in] iIndex Index of the layer in the stack.
	 * @param[in] iKind The meshes drawn: the opaque ones, them and the blended ones, or the blended ones only.
	 * @param[in] iBase Depth drawn first, the one of the layers before, null for an empty start.
	 * @param[in] iSize Size of the target, in pixels.
	 */
	void renderLayerDepth(size_t iIndex, DepthKind iKind = DepthKind::Opaque,
						  const shared<renderer::gpu::Texture2D>& iBase = nullptr, const math::vec2ui& iSize = {1, 1});
	/**
	 * @brief
	 *  Give `Renderer3D` the shadow maps the cascade passes drew, before a 3D layer runs.
	 * @param[in] iContext Context of the running pass.
	 */
	void useShadowMaps(const renderer::RenderGraph::PassContext& iContext);
	/**
	 * @brief
	 *  Whether the named layer has at least one visible renderable entity routed to it.
	 *
	 * Used by `renderWithStack` to skip layers with nothing to draw — avoids paying for an empty
	 * `beginScene/endScene` pair (which on Vulkan translates into an empty render pass and causes
	 * visible flicker on the neighbouring layers).
	 * @param[in] iLayerName Name of the layer to test.
	 * @return True if at least one visible entity is routed to this layer, the untagged ones to the default layer.
	 */
	[[nodiscard]] auto layerHasContent(const std::string& iLayerName) const -> bool;
	/**
	 * @brief
	 *  Whether the untagged entities draw on the current layer (`RenderStack::getDefaultLayer`).
	 * @return True on the default layer of the stack.
	 */
	[[nodiscard]] auto currentLayerTakesUntagged() const -> bool;
	/// Inverse of camera view rotation matrix (for skybox rendering).
	math::mat4 m_inverseViewRotation = math::identity<float, 4>();
	/**
	 * @brief
	 *  Name of the `RenderLayer` currently being filled.
	 *
	 * Empty during the single pass of an empty stack. Set by `renderWithStack` before each `render()` call so per-layer
	 * entity filtering can run.
	 */
	std::string m_currentLayerName;
	/// Whether the layer being processed is the first one in the stack (untagged entities default to it).
	bool m_currentLayerIsFirst = true;
	/// The layer being drawn is composited (render scale, multisampling): its polylines are drawn after the composite.
	bool m_polylinesAfterComposite = false;
	/**
	 * @brief
	 *  Active layer driving the current `render()` pass.
	 *
	 * May be null during the single pass of an empty stack. Used by `render()` to dispatch type-specific
	 * entity rendering (e.g. send tilemap walls to `RendererRaycast` instead of the per-cell
	 * `Renderer2D` quad loop).
	 */
	const renderer::RenderLayer* mp_currentLayer = nullptr;
	/// Whether `renderWithStack` draws a render target: no overlay, no HUD.
	bool m_drawingRenderTarget = false;
	/// The view drawn sees from far from the floating origin: its draws are placed relative to `m_viewOrigin`.
	bool m_farView = false;
	/// World position the far view draws relative to: the eye of its camera.
	math::vec3d m_viewOrigin{0.0, 0.0, 0.0};
	/// The render target being drawn, whose hidden layers are skipped; null for the main view.
	const component::RenderTarget* mp_drawnTarget = nullptr;
	/// Camera entity of `mp_drawnTarget`, null for the main view.
	entt::entity m_drawnTargetCamera = entt::null;
	/// Camera of the frame-graph run in progress (`renderWithStack`).
	const renderer::Camera* mp_renderCamera = nullptr;
	/// Lights of the frame, as `Renderer3D` reads them.
	std::vector<renderer::GpuLight> m_gpuLights;
	/// The lights with a `Star` of the frame, in the order of their index among the stars (`GpuLight::area`).
	std::vector<entt::entity> m_starLights;
	/// 2D lights and occluders of the layer being drawn, reused every frame.
	renderer::Lighting2D m_lighting2D;
	/// Accessibility settings of the frame being recorded.
	Accessibility m_frameAccessibility;
	/// Targets the colour encode of the frame reads.
	struct PostTargets {
		/// The linear scene colour.
		renderer::RenderGraph::Resource sceneColor;
		/// The bloom chain result, invalid without bloom.
		renderer::RenderGraph::Resource bloom;
		/// The adapted EV100, invalid with a manual exposure.
		renderer::RenderGraph::Resource exposure;
	};
	/// Post-process targets of the frame being recorded.
	PostTargets m_postTargets;
	/**
	 * @brief
	 *  Low-resolution targets of a layer drawn as pixel art in the frame being recorded.
	 */
	struct PixelArtTargets {
		/// Colour of the layer.
		renderer::RenderGraph::Resource color;
		/// Depth of the layer.
		renderer::RenderGraph::Resource depth;
	};
	/// Pixel-art targets of the frame being recorded, by index of the layer in the stack.
	std::vector<PixelArtTargets> m_pixelArtTargets;
	/**
	 * @brief
	 *  Consecutive 3D layers drawn in one target at the render scale in the frame being recorded.
	 */
	struct ReducedRun {
		/// Colour (and depth) the layers of the run draw in.
		renderer::RenderGraph::Resource color;
		/// Depth with the blended meshes, where the colour lands; invalid for a run covering every pixel.
		renderer::RenderGraph::Resource blendedDepth;
		/// Whether a layer was drawn before the run.
		bool overScene = false;
		/// Indices of the layers in the stack.
		std::vector<size_t> layers;
	};
	/// What a layer does with the near liquids of the planets.
	struct LiquidPass {
		/// Its planets keep them for later.
		bool kept = false;
		/// It draws those kept, once its opaque surfaces are drawn.
		bool drawn = false;
	};
	/// The liquid work of the layers of the frame being recorded, by index in the stack.
	std::vector<LiquidPass> m_liquidPasses;
	/// Copy of the scene under the near liquids, invalid when none is near.
	renderer::RenderGraph::Resource m_liquidScene{};
	/// Runs of layers at the render scale of the frame being recorded.
	std::vector<ReducedRun> m_reducedRuns;
	/**
	 * @brief
	 *  The cloud passes of a planet layer in the frame being recorded.
	 */
	struct CloudTargets {
		/// Depth of the layer the clouds stop at.
		renderer::RenderGraph::Resource depth;
		/// The marched clouds, premultiplied.
		renderer::RenderGraph::Resource color;
		/// The textures of both, set when the cloud pass runs, filtered up by the layer.
		shared<renderer::gpu::Texture2D> colorTexture;
		/// Texture of the depth.
		shared<renderer::gpu::Texture2D> depthTexture;
	};
	/// Cloud targets of the frame being recorded, by index of the layer in the stack.
	std::vector<CloudTargets> m_cloudTargets;
	/// Objects a planet scatters on its ground: the mesh and the placed cells of each rule.
	struct PlanetScatterState {
		/// The objects of one cell and when they were last drawn.
		struct Cell {
			/// The placed objects, null until they are (a cell asked for is placed on the workers).
			shared<const renderer::PlanetScatterCell> placed;
			/// Frame of the last draw.
			uint64_t lastUsed = 0;
			/// Whether a worker places it.
			bool pending = false;
		};
		/// Cells the workers placed, handed back to the frame.
		struct Inbox {
			/// Guards `done`.
			std::mutex mutex;
			/// The placed cells, by packed key.
			std::vector<std::pair<uint64_t, shared<const renderer::PlanetScatterCell>>> done;
		};
		/// One rule of the planet.
		struct Rule {
			/// The rule the cells were placed with (a change places them again).
			renderer::PlanetScatterRule rule;
			/// Its mesh, from the mesh cache.
			shared<renderer::MeshResource> mesh;
			/// Impostor atlas of the mesh, null when the rule draws no card.
			shared<renderer::utils::ImpostorAtlas> impostor;
			/// Placed cells, by packed key.
			std::unordered_map<uint64_t, Cell> cells;
			/// Cells around `selectedEye`, the nearest first.
			std::vector<renderer::PlanetChunkKey> selected;
			/// Eye the cells were selected around, in the planet frame; none before the first selection.
			std::optional<math::vec3d> selectedEye;
			/// Eye the cells were brought up to date with this frame; none before the first pass.
			std::optional<math::vec3d> updatedEye;
			/// The cells placed on the workers for this rule (a dropped rule drops what they place).
			shared<Inbox> inbox = mkShared<Inbox>();
		};
		/// The surface the cells were placed on (a new one places them again).
		shared<const renderer::PlanetSurface> surface;
		/// The rules, in the order of the settings.
		std::vector<Rule> rules;
	};
	/// Scatter state of the planets, by entity.
	std::unordered_map<entt::entity, PlanetScatterState> m_planetScatter;
	/// Which planets keep their maps and caches.
	renderer::ResidencyManager m_residency;
	/// Residency state of the planets, by entity.
	std::unordered_map<entt::entity, PlanetResidency> m_bodies;
	/// Real seconds drawn so far, the clock of the residency.
	double m_residencyClock = 0.0;
	/// Bytes the planets held at the last residency update.
	uint64_t m_bodyBytes = 0;

	/**
	 * @brief
	 *  Take the cells the workers placed for a rule.
	 * @param[in] iPlanet The planet.
	 * @param[in,out] ioRule The rule.
	 * @param[in] iEye The eye, in the planet frame.
	 */
	void collectScatterCells(entt::entity iPlanet, PlanetScatterState::Rule& ioRule, const math::vec3d& iEye);
	/**
	 * @brief
	 *  Tell the kept shadow maps a cell arrived, when its objects cast within the reach of the eye.
	 * @param[in] iPlanet The planet.
	 * @param[in] iRule The rule.
	 * @param[in] iEye The eye, in the planet frame.
	 * @param[in] iCell The cell.
	 */
	void noteScatterArrival(entt::entity iPlanet, const PlanetScatterState::Rule& iRule, const math::vec3d& iEye,
							const renderer::PlanetScatterCell& iCell);

	/**
	 * @brief
	 *  Select the cells of a rule around the eye again when it has left the margin of the last selection.
	 * @param[in] iSurface The surface of the planet.
	 * @param[in,out] ioRule The rule.
	 * @param[in] iEye The eye, in the planet frame.
	 */
	static void selectRuleCells(const renderer::PlanetSurface& iSurface, PlanetScatterState::Rule& ioRule,
								const math::vec3d& iEye);

	/**
	 * @brief
	 *  Place a cell of a rule: on a worker of the scene, or at once without one.
	 * @param[in] iSurface The surface of the planet.
	 * @param[in,out] ioRule The rule.
	 * @param[in] iKey The cell.
	 * @param[in,out] ioCell Its state.
	 */
	void requestScatterCell(const shared<const renderer::PlanetSurface>& iSurface, PlanetScatterState::Rule& ioRule,
							const renderer::PlanetChunkKey& iKey, PlanetScatterState::Cell& ioCell) const;
	/**
	 * @brief
	 *  Bring the cells of a rule up to date with the eye, once a frame for the passes sharing it: take the placed ones,
	 *  ask for the missing ones, drop the old.
	 * @param[in] iPlanet The planet.
	 * @param[in] iSurface Its surface.
	 * @param[in,out] ioRule The rule.
	 * @param[in] iEye The eye, in the planet frame.
	 */
	void updateScatterRule(entt::entity iPlanet, const shared<const renderer::PlanetSurface>& iSurface,
						   PlanetScatterState::Rule& ioRule, const math::vec3d& iEye);
	/**
	 * @brief
	 *  Queue the objects of a rule in view on the mesh renderer: their cells for the GPU to choose the objects, or the
	 *  objects themselves without compute or for a mesh that blends.
	 * @param[in] iPlanet The planet.
	 * @param[in] iRule The rule, its cells up to date.
	 * @param[in] iFrame The frame of the planet.
	 * @param[in] iEye The eye, in the planet frame.
	 * @param[in] iFrustum The frustum of the pass.
	 */
	void drawScatterRule(entt::entity iPlanet, const PlanetScatterState::Rule& iRule,
						 const component::PlanetFrame& iFrame, const math::vec3d& iEye, const math::Frustum& iFrustum);
	/**
	 * @brief
	 *  Distance from the eye the objects of a rule cast shadows up to: its own, cut where they become cards.
	 * @param[in] iRule The rule.
	 * @return The distance, in metres.
	 */
	[[nodiscard]] static auto getScatterShadowReach(const PlanetScatterState::Rule& iRule) -> float;
	/// Objects a debris field lays around the camera: its mesh and its placed cells.
	struct DebrisState {
		/// The objects of one cell and when they were last drawn.
		struct Cell {
			/// The objects.
			std::vector<component::DebrisObject> objects;
			/// Frame of the last draw.
			uint64_t lastUsed = 0;
		};
		/// The field the cells were placed with, its `time` left at 0 (a change places them again).
		component::DebrisField field;
		/// Its mesh, from the mesh cache.
		shared<renderer::MeshResource> mesh;
		/// Placed cells, by packed key.
		std::unordered_map<uint64_t, Cell> cells;
		/// The orbit clock of a field with `ownClock`, blended between ticks.
		component::DebrisClock clock;
	};
	/// Debris state of the fields, by entity.
	std::unordered_map<entt::entity, DebrisState> m_debris;
	/**
	 * @brief
	 *  Orbit time a field is drawn at: the rails of the scene, or its own clock blended between ticks.
	 * @param[in] iEntity The field.
	 * @param[in,out] ioState Its state.
	 * @return The time, in seconds.
	 */
	[[nodiscard]] auto getDebrisSeconds(entt::entity iEntity, DebrisState& ioState) const -> double;
	/// Cells of the field being drawn (kept for its capacity).
	std::vector<component::DebrisCellKey> m_debrisCells;
	/// Matrices of the scattered objects being drawn on the CPU (kept for their capacity).
	ScatterModels m_scatterModels;
	/// Cells of the scattered objects being queued for the GPU (kept for their capacity).
	std::vector<renderer::utils::ScatterCullingPass::Cell> m_scatterCells;
	/// Frames the scatter of the planets was drawn in.
	uint64_t m_scatterFrame = 0;
	/// Most scatter cells asked for in a frame, over every planet and rule.
	static constexpr uint32_t g_scatterBuildBudget = 64;
	/// Scatter cells that may still be asked for this frame.
	uint32_t m_scatterBudget = 0;
	/// Scatter cells kept as arrived for the shadow caches; a view further behind draws every kept map again.
	static constexpr size_t g_maxScatterArrivals = 512;
	/// Frames the debris fields were drawn in, for the age of their cells.
	uint64_t m_debrisFrame = 0;
	/// Multisampled target the 3D layers are drawn into when the graphics quality asks for MSAA (created on demand).
	shared<renderer::gpu::Framebuffer> m_msaaTarget;
	/// Samples per pixel `m_msaaTarget` was asked for (a backend may draw fewer).
	uint32_t m_msaaSamples = 0;
	/// Depth of the multisampled layers of the frame being recorded, by index of the layer in the stack.
	std::vector<renderer::RenderGraph::Resource> m_msaaDepths;
	/// Depth of the same layers with their blended meshes, what decides where their colour lands.
	std::vector<renderer::RenderGraph::Resource> m_msaaBlendedDepths;
	/// Depth of the last multisampled layer recorded this frame, the base of the next one (invalid before the first).
	renderer::RenderGraph::Resource m_msaaChain;
	/// Depth of the scene colour the depth of field, the motion blur and the lens flares read, invalid without them.
	renderer::RenderGraph::Resource m_postDepth{};
	/// Depth of the 3D scene the soft particles and the decals of the frame read, invalid when none needs it.
	renderer::RenderGraph::Resource m_softParticleDepth{};
	/// Whether `m_softParticleDepth` is a copy of the depth the 3D layers draw with, taken by `copyEffectDepth`.
	bool m_effectDepthFromScene = false;
	/// The camera of the view without the jitter of the temporal anti-aliasing, null when the frame has none.
	const renderer::Camera* mp_unjitteredCamera = nullptr;
	/// Size of the target the 3D layers of the jittered frame are drawn in.
	math::vec2ui m_drawnSize{0, 0};
	/// Jitter of the frame in pixels of that target, along the texture coordinates.
	math::vec2 m_drawnJitter{0.f, 0.f};
	/// Motions of the entities the jittered frames draw, for the temporal resolve.
	renderer::MotionTable m_motions;
	/// Eye of the jittered frame in the space of the model matrices.
	math::vec3d m_motionEye{0.0, 0.0, 0.0};
	/// The copy of the scene before each mesh layer, by layer, when a material reads it.
	std::vector<renderer::RenderGraph::Resource> m_sceneBehind;
	/// Lights flaring in the frame being recorded, the brightest first.
	std::array<renderer::LensFlareSource, renderer::LensFlare::g_maxSources> m_flareSources{};
	/// Scene clock at the last flares of the main view, what their easing counts from.
	std::optional<double> m_flareSeconds;
	/// Projection and view of the render camera in the previous frame of Play, for the motion blur.
	struct PreviousView {
		/// Projection of the camera.
		math::mat4 projection;
		/// View of the camera.
		math::mat4 view;
	};
	/// The previous frame of Play, empty before the first one.
	std::optional<PreviousView> m_previousView;
	/// Shadow cascades of the frame.
	renderer::ShadowCascades m_shadowCascades;
	/// Shadow of the frame, its maps filled when the 3D layers run.
	renderer::ShadowSettings m_shadowSettings;
	/// A point or spot light of the frame that casts a shadow, by its index in `m_gpuLights`.
	struct LocalCaster {
		/// World position of the light.
		math::vec3 position{0.f, 0.f, 0.f};
		/// Direction the light shines (spot).
		math::vec3 direction{0.f, 0.f, -1.f};
		/// Half angle of the outer cone (spot), in radians.
		float outerAngle = 0.f;
		/// Range of the light.
		float range = 10.f;
		/// Size of the shadow map, or of a cube face, in texels.
		uint32_t resolution = 1024;
		/// Normal-offset bias, in texels.
		float bias = 1.5f;
		/// Radius of the emitting surface of an area light (0 for a point or spot light).
		float lightSize = 0.f;
		/// Whether the light casts through a cube (a point or area light; a spot light otherwise).
		bool point = false;
		/// The light entity, the key of its kept map.
		entt::entity handle = entt::null;
	};
	/// Local casters of the frame, by light index (meaningful for the shadow candidates only).
	std::vector<LocalCaster> m_localCasters;
	/// Point and spot lights that may get a shadow this frame.
	std::vector<renderer::ShadowCandidate> m_shadowCandidates;
	/// Shadows of the local lights of the frame, their spot maps filled when the 3D layers run.
	renderer::LocalShadowSettings m_localShadows;
	/// Shadow-map targets of the spot shadows of the frame.
	std::vector<renderer::RenderGraph::Resource> m_spotShadowTargets;
	/// Face targets of the point shadows of the frame, one per face size.
	std::vector<renderer::RenderGraph::Resource> m_pointFaceTargets;
	/// Indices of the point shadow cubes drawn by the frame, kept between frames to reuse their capacity.
	std::vector<size_t> m_pointDrawOrder;
	/// Light cameras of the spot shadows of the frame.
	std::vector<renderer::Camera> m_spotShadowCameras;
	/// Face cameras of the point shadows of the frame.
	std::vector<renderer::PointShadowFaces> m_pointShadowFaces;
	/// Cubes of the point shadows, kept from frame to frame.
	std::vector<shared<renderer::gpu::TextureCube>> m_pointShadowCubes;
	/// Shadow maps kept for one view (the main camera, or a render target) while the cache is on.
	struct ShadowView {
		/// The view: null for the main camera, its `RenderTarget` otherwise.
		const void* key = nullptr;
		/// Which cascades a frame draws again, and the cameras of the kept ones.
		renderer::ShadowCascadeCache cascades{};
		/// Kept cascade maps.
		std::array<shared<renderer::gpu::Framebuffer>, renderer::g_maxShadowCascades> maps{};
		/// Copies of the kept maps with the moving casters drawn over, made on demand.
		std::array<shared<renderer::gpu::Framebuffer>, renderer::g_maxShadowCascades> composed{};
		/// `m_shadowPassCount` when each copy was last sampled.
		std::array<uint64_t, renderer::g_maxShadowCascades> composedUse{};
		/// What the maps saw of the casters.
		ShadowSeen seen{};
		/// The frame the cascades could ride, when the view was last drawn.
		renderer::ShadowAnchor candidate{};
		/// Whether they ride it rather than the world.
		bool anchored = false;
		/// The rigid bodies when the view was last drawn.
		std::vector<renderer::ShadowBody> bodies;
		/// `m_shadowPassCount` when the view was last drawn.
		uint64_t lastUse = 0;
	};
	/// Kept cascades of the views.
	std::vector<ShadowView> m_shadowViews;
	/// The kept cascades of the view being drawn, null without the cache.
	const renderer::ShadowCascadeCache* mp_shadowGroups = nullptr;
	/// Casters the running shadow pass draws.
	ShadowCasters m_shadowCasters = ShadowCasters::All;
	/// Cascade the running shadow pass draws into.
	uint32_t m_shadowCastersCascade = 0;
	/// Root of the merge drawing each entity, by entity index, `g_noShadowCaster` for one drawn on its own.
	std::vector<uint32_t> m_shadowRoots;
	/// Mesh casters of the scene this light pass, a merge counted once.
	uint32_t m_shadowCasterCount = 0;
	/// Kept map of a spot or point light.
	struct LocalShadowState {
		/// Whether the map is drawn again this frame.
		renderer::LocalShadowCache cache{};
		/// Map of a spot light.
		shared<renderer::gpu::Framebuffer> map;
		/// Cube of a point light.
		shared<renderer::gpu::TextureCube> cube;
		/// What the map saw of the casters.
		ShadowSeen seen{};
		/// `m_shadowPassCount` when the light was last drawn.
		uint64_t lastUse = 0;
	};
	/// Kept maps of the spot and point lights, by light entity.
	std::unordered_map<entt::entity, LocalShadowState> m_localShadowStates;
	/// Light passes recorded so far (the clock of the kept maps).
	uint64_t m_shadowPassCount = 0;
	/// Shadow maps of the frame being drawn.
	renderer::ShadowCacheStats m_shadowStatsPending;
	/// Shadow maps of the last frame.
	renderer::ShadowCacheStats m_shadowStats;
	/// Changes handed to a kept map (scratch).
	std::vector<renderer::ShadowChange> m_shadowChangeBoxes;
	/// Boxes of the casters animated this frame (skinned meshes, volumes, particles, debris rings).
	std::vector<renderer::ShadowChange> m_animatedCasterBoxes;
	/// The mesh changes measured in the world, computed once a light pass.
	std::vector<renderer::ShadowChange> m_worldMeshChanges;
	/// The casters moving as rigid bodies this light pass.
	std::vector<renderer::ShadowBody> m_shadowBodies;
	/// A point of a planet's ground the shadow texel grid of one camera goes through.
	struct ShadowSnapPoint {
		/// Camera entity drawing the view, null for the main view.
		entt::entity camera = entt::null;
		/// Key of the planet holding the point.
		uint64_t id = 0;
		/// The point in the planet frame.
		math::vec3d local{0.0, 0.0, 0.0};
		/// Whether a point was taken.
		bool valid = false;
	};
	/// The snap points of the cameras drawn, one per camera.
	std::vector<ShadowSnapPoint> m_shadowSnapPoints;
	/// Mesh entities found in the cascades (scratch).
	std::vector<uint32_t> m_shadowQuery;
	/// A cell of scattered objects that arrived within the reach of its shadows.
	struct ScatterArrival {
		/// Its planet.
		entt::entity planet = entt::null;
		/// Centre of the cell in the planet frame.
		math::vec3d centre{0.0, 0.0, 0.0};
		/// Radius of the sphere holding its objects.
		double radius = 0.0;
	};
	/// The last scatter cells arrived, the newest last.
	std::deque<ScatterArrival> m_scatterArrivals;
	/// Scatter cells arrived so far.
	uint64_t m_scatterArrivalCount = 0;
	/// Revision of the scatter rules and surfaces: a change drops their cells.
	uint64_t m_scatterRevision = 0;
	/// Revision of the casters no box tells about (scatter rules, voxel meshes, Edit or Play), of this light pass.
	uint64_t m_casterRevision = 0;
	/// What the scene keeps of a reflection probe from frame to frame.
	struct ProbeState {
		/// The prefiltered cube.
		shared<renderer::gpu::TextureCube> cube;
		/// The raw capture and its mip chain, the source of the filter.
		shared<renderer::gpu::TextureCube> capture;
		/// World position of the last capture.
		math::vec3 position{0.f, 0.f, 0.f};
		/// Exposure of the last capture.
		float captureExposure = 1.f;
		/// `m_probeGeneration` at the last capture.
		uint32_t generation = 0;
		/// `captureRequest` of the component at the last capture.
		uint32_t request = 0;
		/// Frame of the last capture.
		uint64_t frame = 0;
		/// Whether the cube holds a capture.
		bool captured = false;
	};
	/// Reflection probes by entity.
	std::unordered_map<entt::entity, ProbeState> m_probeStates;
	/// A probe captured this frame: its cubes, its face cameras and the targets of its levels.
	struct ProbeCapture {
		/// The prefiltered cube being filled.
		shared<renderer::gpu::TextureCube> cube;
		/// The raw capture being filled with its mip chain.
		shared<renderer::gpu::TextureCube> capture;
		/// Cameras of the six faces.
		renderer::PointShadowFaces faces;
		/// Target of each level of the mip chain, level 0 the capture.
		std::vector<renderer::RenderGraph::Resource> chainTargets;
		/// Target of each filtered level, from level 1.
		std::vector<renderer::RenderGraph::Resource> filterTargets;
	};
	/// Probes captured this frame.
	std::vector<ProbeCapture> m_probeCaptures;
	/// Probes of the frame, as `Renderer3D` reads them.
	std::vector<renderer::ReflectionProbeData> m_probeData;
	/// Probe captures recorded since the scene was created.
	uint64_t m_probeCaptureCount = 0;
	/// Frames that recorded the probes, to take the realtime ones in turn.
	uint64_t m_probeFrame = 0;
	/// Whether the environment pass of the frame draws the sky.
	bool m_drawsSky = false;
	/// The environment image of the scene: its loading on a worker, then its GPU textures.
	struct EnvironmentState {
		/// Asset path of the loaded (or loading) image; empty for a procedural sky.
		std::filesystem::path hdri;
		/// Whether the environment is a procedural sky.
		bool procedural = false;
		/// Quantised inputs of the procedural sky drawn last, to draw it again only when they change.
		std::array<float, 16> skyKey{};
		/// Result of the worker, read once its task finished.
		shared<std::optional<renderer::EnvironmentMap>> result;
		/// Task loading and prefiltering the image.
		size_t task = 0;
		/// Whether a task runs.
		bool loading = false;
		/// The uploaded environment.
		renderer::EnvironmentLighting lighting;

		/**
		 * @brief
		 *  Whether an environment was uploaded.
		 * @return True once the first image is on the GPU.
		 */
		[[nodiscard]] auto levelsReady() const -> bool { return lighting.levelCount > 0; }
	};
	/// Environment of the scene.
	EnvironmentState m_environment;
	/// Shadow-map targets of the frame, one per cascade.
	std::array<renderer::RenderGraph::Resource, renderer::g_maxShadowCascades> m_shadowTargets{};
	/// Kept maps the targets of the composed cascades are copied from.
	std::array<renderer::RenderGraph::Resource, renderer::g_maxShadowCascades> m_shadowRestTargets{};
	/// Token target of the occlusion pyramid pass, read by the 3D passes; invalid without occlusion.
	renderer::RenderGraph::Resource m_occlusionToken{};
	/// View-projection of the last main (not shadow) mesh pass, the camera of the level-of-detail pick.
	math::mat4 m_lodViewProjection = math::identity<float, 4>();
	/// Root of the subtree `renderMeshes` draws alone (an outline mask, a craft in a flow), `entt::null` for every mesh.
	entt::entity m_meshFilterRoot = entt::null;
	/// Whether `renderMeshes` draws the craft of `m_meshFilterRoot` as the flow of a plasma glow sees it.
	bool m_flowPass = false;
	/// Whether the frame is a warm-up: it draws the plasma glows that do not show yet.
	bool m_warmingUp = false;
	/// A plasma glow of the frame being drawn.
	struct PlasmaDraw {
		/// The entity of the glow.
		entt::entity handle = entt::null;
		/// The glow.
		const component::PlasmaGlow* glow = nullptr;
		/// Its strength.
		float strength = 0.f;
		/// How much it shows: its strength by its size on screen.
		float weight = 0.f;
		/// The flow around the craft.
		renderer::PlasmaFlow flow{};
		/// The craft seen along the flow.
		renderer::RenderGraph::Resource depth{};
		/// First half of the shape of the flow.
		renderer::RenderGraph::Resource rows{};
		/// Shape of the flow.
		renderer::RenderGraph::Resource shape{};
	};
	/// The plasma glows of the frame, the most visible first.
	std::vector<PlasmaDraw> m_plasmas;
	/// Entities left to visit by `getCraftBounds`.
	std::vector<entt::entity> m_plasmaStack;

	/// The static parts of the subtree of an `AssemblyDrawing` root, drawn as one mesh per material and tint.
	struct MergedAssembly {
		/// One entity of the subtree as the last merge saw it: a change of any of these merges it again.
		struct Member {
			/// The entity.
			entt::entity handle = entt::null;
			/// Its parent.
			core::UUID parent{0};
			/// Number of its children.
			size_t children = 0;
			/// Its local transform.
			math::Transform local;
			/// Its mesh, null without one.
			const renderer::MeshResource* mesh = nullptr;
			/// Hash of the resolved materials of its slots.
			size_t materials = 0;
			/// Its tint.
			math::vec4 color{1.f, 1.f, 1.f, 1.f};
			/// Whether it is drawn.
			bool visible = false;
			/// Whether it has a body of its own.
			bool ownBody = false;
			/// Whether it has an `Animator`.
			bool animated = false;
			/// Whether it moved relative to the root once: drawn on its own from then on.
			bool moving = false;
			/// Whether its mesh is in the merge.
			bool merged = false;
		};
		/// One merged mesh: a material and a tint.
		struct Batch {
			/// The material.
			shared<const renderer::Material> material;
			/// The tint.
			math::vec4 tint{1.f, 1.f, 1.f, 1.f};
		};
		/// The merge a worker built, handed back to the frame.
		struct Inbox {
			/// Guards the others.
			std::mutex mutex;
			/// Generation the merge was asked for.
			uint64_t generation = 0;
			/// The merge, taken by the frame.
			std::optional<renderer::MergedMesh> done;
		};
		/// The subtree, the root first.
		std::vector<Member> members;
		/// The batches of the merge, in the order of the submeshes of `mesh`.
		std::vector<Batch> batches;
		/// The merged meshes, one submesh per batch.
		shared<renderer::MeshResource> mesh;
		/// Where the worker hands the merge back.
		shared<Inbox> inbox = mkShared<Inbox>();
		/// Generation of the last merge asked for.
		uint64_t generation = 0;
		/// Whether `mesh` holds the merge of `generation`.
		bool ready = false;
		/// Hash of the merge: identical assemblies share their impostor atlas.
		size_t design = 0;
		/// Whether this frame draws it as an impostor.
		bool impostor = false;
		/// The merged parts, in the order of the part index their vertices carry.
		std::vector<entt::entity> parts;
		/// Look of each part (`packPartLook`) this frame, empty until one has some.
		std::vector<uint32_t> looks;
		/// Looks `lookBuffer` holds.
		std::vector<uint32_t> uploadedLooks;
		/// The looks the merged vertices read, null until a part has one.
		shared<renderer::gpu::StorageBuffer> lookBuffer;
		/// Whether a part has a look this frame.
		bool looksShown = false;
		/// Look of its card when it is drawn as an impostor.
		ImpostorLook cardLook;
		/// Bend of each part this frame, in the frame of the root.
		std::vector<renderer::PartBend> bends;
		/// Bends `bendBuffer` holds.
		std::vector<renderer::PartBend> uploadedBends;
		/// The bends the merged vertices read, null until the assembly bends.
		shared<renderer::gpu::StorageBuffer> bendBuffer;
		/// Farthest a vertex moves this frame, in world units; 0 when nothing bends.
		float bendReach = 0.f;
	};
	/// An assembly whose drawing bends (`AssemblyDrawing::flexibility`).
	struct BentAssembly {
		/// One entity of the subtree: a part, or what is drawn with the part it is under.
		struct Node {
			/// The entity.
			entt::entity handle = entt::null;
			/// Its parent.
			core::UUID parentId{0};
			/// Number of its children.
			size_t children = 0;
			/// Index of its parent in the nodes.
			uint32_t parent = 0;
			/// Index of the part it is drawn with.
			uint32_t link = 0;
			/// Whether it is a part itself.
			bool part = false;
			/// Its mesh, null without one.
			const renderer::MeshResource* mesh = nullptr;
			/// Its local transform.
			math::Transform local;
			/// Its transform in the frame of the root.
			math::mat4 toRoot = math::identity<float, 4>();
		};
		/// The subtree, the root first; the bodies of their own and what is under them are left out.
		std::vector<Node> nodes;
		/// The bodies of their own left out.
		std::vector<entt::entity> ownBodies;
		/// Index of each part, by entity.
		std::unordered_map<entt::entity, uint32_t> links;
		/// The deflections.
		AssemblyFlex flex;
		/// Bend of each part, in the frame of the root.
		std::vector<renderer::PartBend> bends;
		/// Scale of the root in the world.
		math::vec3 scale{1.f, 1.f, 1.f};
		/// Scene time of the last step, in seconds; none before the first one.
		std::optional<double> seconds;
		/// Whether the last step moved a part.
		bool moved = false;
	};
	/// Where a bent assembly holds an entity.
	struct BentPart {
		/// The assembly, null when the entity does not bend.
		const BentAssembly* assembly = nullptr;
		/// Index in `BentAssembly::nodes`.
		uint32_t node = 0;
	};
	/// Where a merge holds an entity.
	struct MergedPart {
		/// Root of the assembly.
		entt::entity root = entt::null;
		/// Index in `MergedAssembly::parts`.
		uint32_t index = 0;
	};
	/// The identical assemblies of one design drawn as impostors: the atlas of their merge and the cards of the frame.
	struct AssemblyImpostors {
		/// One card to draw this frame.
		struct Card {
			/// Model matrix of the card.
			math::mat4 model = math::identity<float, 4>();
			/// Tile of its cell (`ImpostorAtlas::getTile`).
			int32_t tile = 0;
			/// Entity id of the root, for picking.
			int32_t entityId = -1;
			/// Mean look of the parts (`packPartLook`), 0 for none.
			uint32_t look = 0;
		};
		/// The pictures of the merge, null until it is built.
		uniq<renderer::utils::ImpostorAtlas> atlas;
		/// Cards of the frame.
		std::vector<Card> cards;
		/// Root of one of the cards: all of them are on its renderer layer.
		entt::entity root = entt::null;
		/// Frame an assembly last used it.
		uint64_t lastUsed = 0;
	};
	/// Impostor atlases, by design and renderer layer.
	std::unordered_map<size_t, AssemblyImpostors> m_impostorAtlases;
	/// Impostor atlases of the scattered meshes, by mesh, dropped when no rule uses them.
	std::unordered_map<const renderer::MeshResource*, shared<renderer::utils::ImpostorAtlas>> m_scatterImpostors;
	/// Frames the impostors were chosen in.
	uint64_t m_impostorFrame = 0;
	/// Merged assemblies, by root.
	std::unordered_map<entt::entity, MergedAssembly> m_mergedAssemblies;
	/// 1 for the entities drawn by a merge, indexed by `entt::to_entity`.
	std::vector<uint8_t> m_mergedParts;
	/// Where the last merge taken holds each entity, indexed by `entt::to_entity`; checked against its parts.
	std::vector<MergedPart> m_partPlaces;
	/// Bending assemblies, by root.
	std::unordered_map<entt::entity, BentAssembly> m_bentAssemblies;
	/// Where the bent assemblies of this frame hold each entity, indexed by `entt::to_entity`.
	std::vector<BentPart> m_bentParts;
	/// Parts given to an `AssemblyFlex`, kept for its storage.
	std::vector<FlexLink> m_flexLinks;

	/**
	 * @brief
	 *  What a merge reads of an entity of the subtree.
	 * @param[in] iHandle The entity.
	 * @param[in] iEditorMode Whether the editor visibility applies.
	 * @return The member, neither moving nor merged.
	 */
	[[nodiscard]] auto lookOfMember(entt::entity iHandle, bool iEditorMode) const -> MergedAssembly::Member;
	/**
	 * @brief
	 *  Check one member against the scene; a part that moved relative to the root is marked moving.
	 * @param[in,out] ioMember The member.
	 * @param[in] iRoot Whether it is the root (its own transform does not matter).
	 * @param[in] iEditorMode Whether the editor visibility applies.
	 * @return True when unchanged, false when it moved, none when anything else changed.
	 */
	auto isMergedMemberCurrent(MergedAssembly::Member& ioMember, bool iRoot, bool iEditorMode) const
			-> std::optional<bool>;
	/**
	 * @brief
	 *  Read the subtree of a root again, keeping the parts known to move.
	 * @param[in] iRoot The root.
	 * @param[in,out] ioState Its merge.
	 * @param[in] iEditorMode Whether the editor visibility applies.
	 */
	void collectMembers(entt::entity iRoot, MergedAssembly& ioState, bool iEditorMode);
	/**
	 * @brief
	 *  Ask for the merge of the members: on a worker of the scene, or at once without one.
	 * @param[in] iRoot The root.
	 * @param[in,out] ioState Its merge.
	 */
	void requestMerge(entt::entity iRoot, MergedAssembly& ioState);
	/**
	 * @brief
	 *  Take the merge a worker built for the current generation and upload it.
	 * @param[in] iRoot The root.
	 * @param[in,out] ioState The merge.
	 */
	void takeMerge(entt::entity iRoot, MergedAssembly& ioState);
	/**
	 * @brief
	 *  Get the look of an entity: its `PartLook`, with the glow of its `ThermalPart`.
	 * @param[in] iHandle The entity.
	 * @return The look (`packPartLook`), 0 for none.
	 */
	[[nodiscard]] auto getPartLook(entt::entity iHandle) const -> uint32_t;
	/**
	 * @brief
	 *  Gather the looks of the merged parts and upload those of the assemblies where one changed.
	 */
	void updatePartLooks();
	/**
	 * @brief
	 *  Write the looks of a merge that differ from those its buffer holds.
	 * @param[in,out] ioState The merge.
	 * @return True when the buffer was written.
	 */
	auto uploadPartLooks(MergedAssembly& ioState) -> bool;
	/**
	 * @brief
	 *  Write the bends of a merge that differ from those its buffer holds.
	 * @param[in,out] ioState The merge.
	 * @return True when the buffer was written.
	 */
	auto uploadPartBends(MergedAssembly& ioState) -> bool;
	/**
	 * @brief
	 *  Bend the assemblies that ask for it from the loads of their links, and give their merges the bends.
	 */
	void updateBends();
	/**
	 * @brief
	 *  Bend one assembly and note where it holds its entities.
	 * @param[in] iRoot The root.
	 * @param[in] iDrawing Its component.
	 * @param[in,out] ioState What is known of it.
	 */
	void bendAssembly(entt::entity iRoot, const component::AssemblyDrawing& iDrawing, BentAssembly& ioState);
	/**
	 * @brief
	 *  Check the subtree of a bending assembly against the scene and note the local transforms and meshes that changed.
	 * @param[in,out] ioState What is known of it.
	 * @param[out] oPlaced Whether the places of the parts still hold.
	 * @return False when the subtree is another one.
	 */
	auto isBentSubtreeCurrent(BentAssembly& ioState, bool& oPlaced) const -> bool;
	/**
	 * @brief
	 *  Read the subtree of a bending assembly again.
	 * @param[in] iRoot The root.
	 * @param[in,out] ioState What is known of it.
	 */
	void collectBentNodes(entt::entity iRoot, BentAssembly& ioState) const;
	/**
	 * @brief
	 *  Place the parts of a bending assembly and measure them from their meshes.
	 * @param[in,out] ioState What is known of it.
	 */
	void placeBentNodes(BentAssembly& ioState);
	/**
	 * @brief
	 *  Get where a bent assembly holds an entity.
	 * @param[in] iHandle The entity.
	 * @return The place, null when the entity does not bend this frame.
	 */
	[[nodiscard]] auto getBentPart(entt::entity iHandle) const -> const BentPart*;
	/**
	 * @brief
	 *  Get the matrix the mesh of an entity is drawn with: `drawnWorld`, bent with its assembly.
	 * @param[in] iEntity The entity.
	 * @return The model matrix.
	 */
	[[nodiscard]] auto drawnMeshModel(const Entity& iEntity) const -> math::mat4;
	/**
	 * @brief
	 *  Get the farthest a point of an assembly is drawn from its place.
	 * @param[in] iRoot The root.
	 * @return The distance in world units, 0 when it does not bend.
	 */
	[[nodiscard]] auto getBendReach(entt::entity iRoot) const -> float;
	/**
	 * @brief
	 *  Add the boxes of the assemblies whose bend moved to the shadow casters that changed.
	 */
	void addBentCasters();
	/**
	 * @brief
	 *  Bring the merges of the `AssemblyDrawing` roots up to date and mark the parts they draw.
	 */
	void prepareMergedAssemblies();
	/**
	 * @brief
	 *  Whether a merge draws an entity.
	 * @param[in] iHandle The entity.
	 * @return True when its mesh is drawn by the merge of its assembly.
	 */
	[[nodiscard]] auto isMergedPart(entt::entity iHandle) const -> bool;
	/**
	 * @brief
	 *  Whether the running shadow pass leaves a merge to another pass of its cascade.
	 * @param[in] iAssembly The merge.
	 * @return True when it is not drawn.
	 */
	[[nodiscard]] auto isLeftOutOfShadowPass(const MergedAssembly& iAssembly) const -> bool;
	/**
	 * @brief
	 *  Queue the merged meshes of the assemblies accepted by the current mesh layer.
	 */
	void renderMergedAssemblies();
	/**
	 * @brief
	 *  Key of the atlas of a merge: its design and the renderer layer of its root.
	 * @param[in] iRoot The root of the assembly.
	 * @param[in] iState The merge.
	 * @return The key in `m_impostorAtlases`.
	 */
	[[nodiscard]] auto impostorKey(entt::entity iRoot, const MergedAssembly& iState) const -> size_t;
	/**
	 * @brief
	 *  Give the atlas of the design of a merge its source, the first time the design is merged.
	 * @param[in] iRoot The root of the assembly.
	 * @param[in] iState The merge.
	 */
	void updateImpostorSource(entt::entity iRoot, const MergedAssembly& iState);
	/**
	 * @brief
	 *  Choose the assemblies drawn as impostors for a camera, hide their parts and place their cards.
	 * @param[in] iCamera The render camera.
	 */
	void chooseImpostors(const renderer::Camera& iCamera);
	/**
	 * @brief
	 *  Capture the atlases not captured yet (two a frame at most), before the views of the frame.
	 * @param[in] iWarmUp True in a warm-up draw, whose missing pipelines are skipped: the atlases stay to capture.
	 */
	void captureImpostors(bool iWarmUp);
	/**
	 * @brief
	 *  Give a scatter rule the impostor atlas of its mesh, shared with the other rules placing it, or take it back.
	 * @param[in,out] ioRule The rule, its mesh up to date.
	 */
	void updateScatterImpostor(PlanetScatterState::Rule& ioRule);
	/**
	 * @brief
	 *  Queue the cards of the impostors, one draw per atlas.
	 */
	void renderImpostors();
};

}// namespace owl::scene::render
