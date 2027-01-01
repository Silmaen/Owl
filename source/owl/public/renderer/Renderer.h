/**
 * @file Renderer.h
 * @author Silmaen
 * @date 08/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ColorEncoder.h"
#include "data/assets/AssetLibrary.h"
#include "gpu/RenderDevice.h"
#include "gpu/Shader.h"
#include "gpu/Texture.h"
#include "renderer/CameraOrtho.h"
#include "renderer/DynamicResolution.h"
#include "renderer/QualitySettings.h"
#include "renderer/RenderGraph.h"
#include "renderer/RenderStack.h"
#include "renderer/RendererSet.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

/**
 * @brief
 *  Top-level renderer namespace.
 *
 * Hosts the engine's high-level renderer facade (`Renderer`), the camera
 * abstractions (`Camera`, `CameraOrtho`, `CameraEditor`), the deferred
 * background renderer, and the texture decoder. Specialized renderers live
 * in nested namespaces:
 *   - `owl::renderer::gpu` — backend abstractions (`Texture`, `gpu::Shader`,
 *     `Buffer`, `gpu::RenderAPI`, `gpu::RenderDevice`, …) and their per-API impls.
 *   - `owl::renderer`   — render-stack orchestration (`RenderLayer`,
 *     `RenderLayerFactory`, `RenderStack`).
 *   - `owl::renderer`   — concrete draw-type renderers, split by
 *     family in sub-namespaces (`r2d` for the 2D batch renderer, `raycast`
 *     for the Wolfenstein-style raycaster).
 */
namespace owl::renderer {
class Renderer2D;
class Renderer3D;
class RendererMesh;
class RendererIsometric;
class RendererTilemap;
class RendererRaycast;
class RendererParticles;
class RendererPlanet;
class BackgroundRenderer;
class PostProcess;
class LensFlare;
class ReflectionProbes;
class ColorEncoder;
class ColorVision;
class AntiAliasing;
class TemporalAntiAliasing;
class OutlinePass;
class PixelArtPass;
class DecalPass;
class VolumePass;
class PlasmaPass;
class RendererVoxel;
/**
 * @brief
 *  Engine-wide renderer facade.
 *
 * Owns the shader and texture libraries and the active `RenderStack`,
 * orchestrates startup / shutdown, and forwards backend-level calls
 * (clear, viewport resize) to the active `gpu::RenderCommand`. There is exactly
 * one renderer per `Application`.
 */
class OWL_API Renderer final {
public:
	/// Strongly-typed alias for the cached `gpu::Texture2D` asset library.
	using TextureLibrary = data::assets::AssetLibrary<gpu::Texture2D>;
	/// Strongly-typed alias for the cached `gpu::Shader` asset library.
	using ShaderLibrary = gpu::RenderDevice::ShaderLibrary;

	/**
	 * @brief
	 *  Create the renderer of an engine context on a graphics API, not initialised yet (`init`).
	 * @param[in] iType The graphics API of its device.
	 */
	explicit Renderer(gpu::RenderAPI::Type iType = gpu::RenderAPI::Type::Null);

	Renderer(const Renderer&) = delete;

	Renderer(Renderer&&) = delete;

	auto operator=(const Renderer&) -> Renderer& = delete;

	auto operator=(Renderer&&) -> Renderer& = delete;

	~Renderer();

	/**
	 * @brief
	 *  Initialize the renderer (context + shaders in one call).
	 */
	void init();

	/**
	 * @brief
	 *  Initialize the rendering context only (no shader compilation).
	 *
	 * Call initShaders() separately to compile shaders. This allows showing a
	 * loading screen between context init and shader compilation.
	 */
	void initContext();

	/// Callback type for shader compilation progress (current index, total count, shader name).
	using ShaderProgressCallback = std::function<void(uint32_t, uint32_t, const std::string&)>;

	/**
	 * @brief
	 *  Compile all renderer shaders.
	 *
	 * Must be called after initContext(). If a progress callback is provided, it is
	 * called before each shader compilation with the shader index, total count, and name. Only the renderer families
	 * of the set are initialised and registered as stack layers.
	 * @param[in] iProgress Optional progress callback.
	 * @param[in] iRenderers Renderer families to initialise.
	 */
	void initShaders(const ShaderProgressCallback& iProgress = {}, const RendererSet& iRenderers = {});

	/**
	 * @brief
	 *  Get the renderer families initialised by initShaders().
	 * @return The set given to initShaders().
	 */
	[[nodiscard]] auto getRendererSet() const -> const RendererSet&;

	/**
	 * @brief
	 *  Stops the renderer.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Reset the renderer.
	 */
	void reset();

	/**
	 * @brief
	 *  The state of the renderer.
	 */
	enum struct State : uint8_t {
		Created,///< Renderer just created.
		Running,///< Renderer in stable state.
		Stopped,///< Renderer stopped.
		Error,///< Render has an error.
	};

	/**
	 * @brief
	 *  Read the current lifecycle state.
	 * @return The state.
	 */
	[[nodiscard]] auto getState() const -> State { return m_internalState; }

	/**
	 * @brief
	 *  Event on Window size change.
	 * @param[in] iWidth New width.
	 * @param[in] iHeight New height.
	 */
	void onWindowResized(uint32_t iWidth, uint32_t iHeight);

	/**
	 * @brief
	 *  Begins a scene.
	 * @param[in] iCamera The camera.
	 */
	void beginScene(const Camera& iCamera);

	/**
	 * @brief
	 *  Ends a scene.
	 */
	void endScene();

	/**
	 * @brief
	 *  Access to the shader Library.
	 * @return The shader library.
	 */
	auto getShaderLibrary() -> ShaderLibrary&;

	/**
	 * @brief
	 *  Access to the texture Library.
	 * @return The texture library.
	 */
	auto getTextureLibrary() -> TextureLibrary&;

	/**
	 * @brief
	 *  The texture of a serialized reference (path, `nam:` name or `gid:` GUID), loaded once into the texture library
	 *  and shared afterwards: what a component read without an engine context resolves at draw time.
	 * @param[in] iReference The serialized reference.
	 * @return The texture, loading in the background with an application; null for an empty or unknown reference.
	 */
	[[nodiscard]] auto getTexture(const std::string& iReference) -> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Reference of a runtime texture: `runtime://<name>`, what a material, a planet overlay or a UI image names.
	 * @param[in] iName Name of the runtime texture.
	 * @return The reference.
	 */
	[[nodiscard]] static auto getRuntimeTextureReference(const std::string& iName) -> std::string;

	/**
	 * @brief
	 *  Create or replace a runtime texture (Lua `texture.create`): what its reference names from now on.
	 * @param[in] iName Name of the runtime texture.
	 * @param[in] iTexture The texture.
	 */
	void setRuntimeTexture(const std::string& iName, shared<gpu::Texture2D> iTexture);

	/**
	 * @brief
	 *  Install the active renderer stack (called when scenes activate).
	 *
	 * The stack drives the per-layer dispatch. Passing an empty
	 * stack clears the active configuration; callers fall back to the
	 * direct `Renderer2D` path.
	 * @param[in] iStack The new active stack (moved in).
	 */
	void setRenderStack(RenderStack iStack);

	/**
	 * @brief
	 *  Exchange the active renderer stack with another, to draw a scene that has a stack of its own.
	 * @param[in,out] ioStack The stack to activate; receives the one that was active.
	 */
	void swapRenderStack(RenderStack& ioStack);

	/**
	 * @brief
	 *  Access the active renderer stack (may be empty).
	 * @return The active stack.
	 */
	[[nodiscard]] auto getRenderStack() const -> const RenderStack&;

	/**
	 * @brief
	 *  The frame graph the scenes record their passes in; its transient targets stay pooled between frames.
	 * @return The graph.
	 */
	[[nodiscard]] auto getRenderGraph() -> RenderGraph&;

	/**
	 * @brief
	 *  The graphics device every renderer records on.
	 * @return The device.
	 */
	[[nodiscard]] auto getDevice() -> gpu::RenderDevice& { return *mp_device; }

	/**
	 * @brief
	 *  The graphics device every renderer records on.
	 * @return The device.
	 */
	[[nodiscard]] auto getDevice() const -> const gpu::RenderDevice& { return *mp_device; }

	/**
	 * @brief
	 *  The batched 2D renderer (quads, circles, lines, text).
	 * @return The renderer.
	 */
	[[nodiscard]] auto get2D() -> Renderer2D& { return *mp_renderer2D; }

	/**
	 * @brief
	 *  The 3D renderer (meshes, lights, shadows).
	 * @return The renderer.
	 */
	[[nodiscard]] auto get3D() -> Renderer3D& { return *mp_renderer3D; }

	/**
	 * @brief
	 *  The mesh renderer of the scene meshes.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getMesh() -> RendererMesh& { return *mp_mesh; }

	/**
	 * @brief
	 *  The isometric terrain renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getIsometric() -> RendererIsometric& { return *mp_isometric; }

	/**
	 * @brief
	 *  The tilemap renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getTilemap() -> RendererTilemap& { return *mp_tilemap; }

	/**
	 * @brief
	 *  The raycast renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getRaycast() -> RendererRaycast& { return *mp_raycast; }

	/**
	 * @brief
	 *  Set the graphics quality every scene drawn by this renderer follows (shadow size, cascades, levels of detail,
	 *  particle budget).
	 * @param[in] iQuality The quality, clamped to its ranges.
	 */
	void setQuality(const QualitySettings& iQuality);

	/**
	 * @brief
	 *  The graphics quality in force.
	 * @return The quality (`QualityPreset::High` values until `setQuality`).
	 */
	[[nodiscard]] auto getQuality() const -> const QualitySettings& { return m_quality; }

	/**
	 * @brief
	 *  Step the render scale of the dynamic resolution from the GPU time of the last frame the device timed (once per
	 *  frame of the main view in Play): with the option on, `getQuality().renderScale` follows it, from
	 *  `DynamicResolution::g_floor` to 1. The first call starts the GPU timestamps.
	 */
	void updateDynamicResolution();

	/**
	 * @brief
	 *  The controller of the dynamic resolution.
	 * @return The controller.
	 */
	[[nodiscard]] auto getDynamicResolution() const -> const DynamicResolution& { return m_dynamicResolution; }

	/**
	 * @brief
	 *  Set the player's brightness and gamma, applied to the world of the main view by the colour encoding.
	 * @param[in] iAdjust The adjustment, clamped to its ranges.
	 */
	void setDisplayAdjust(const DisplayAdjust& iAdjust) { m_displayAdjust = iAdjust.clamped(); }

	/**
	 * @brief
	 *  The player's brightness and gamma in force.
	 * @return The adjustment (1 and 1 until `setDisplayAdjust`).
	 */
	[[nodiscard]] auto getDisplayAdjust() const -> const DisplayAdjust& { return m_displayAdjust; }

	/**
	 * @brief
	 *  The particle renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getParticles() -> RendererParticles& { return *mp_particles; }

	/**
	 * @brief
	 *  The planet renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getPlanet() -> RendererPlanet& { return *mp_planet; }

	/**
	 * @brief
	 *  The background texture renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getBackground() -> BackgroundRenderer& { return *mp_background; }

	/**
	 * @brief
	 *  The post-process chain.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getPostProcess() -> PostProcess& { return *mp_postProcess; }

	/**
	 * @brief
	 *  The lens flare pass.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getLensFlare() -> LensFlare& { return *mp_lensFlare; }

	/**
	 * @brief
	 *  The reflection probes.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getReflectionProbes() -> ReflectionProbes& { return *mp_reflectionProbes; }

	/**
	 * @brief
	 *  The colour encoder of the display targets.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getColorEncoder() -> ColorEncoder& { return *mp_colorEncoder; }

	/**
	 * @brief
	 *  The colour-vision filter.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getColorVision() -> ColorVision& { return *mp_colorVision; }

	/**
	 * @brief
	 *  The post-process anti-aliasing.
	 * @return The pass.
	 */
	[[nodiscard]] auto getAntiAliasing() -> AntiAliasing& { return *mp_antiAliasing; }

	/**
	 * @brief
	 *  The temporal anti-aliasing of the main view.
	 * @return The pass.
	 */
	[[nodiscard]] auto getTemporalAntiAliasing() -> TemporalAntiAliasing& { return *mp_temporalAntiAliasing; }

	/**
	 * @brief
	 *  The selection outline pass.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getOutline() -> OutlinePass& { return *mp_outline; }

	/**
	 * @brief
	 *  The pixel-art pass.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getPixelArt() -> PixelArtPass& { return *mp_pixelArt; }

	/**
	 * @brief
	 *  The decal projector.
	 * @return The pass.
	 */
	[[nodiscard]] auto getDecal() -> DecalPass& { return *mp_decal; }

	/**
	 * @brief
	 *  The ray marcher of the volumes of participating medium.
	 * @return The pass.
	 */
	[[nodiscard]] auto getVolume() -> VolumePass& { return *mp_volume; }

	/**
	 * @brief
	 *  The glow of the craft entering an atmosphere.
	 * @return The pass.
	 */
	[[nodiscard]] auto getPlasma() -> PlasmaPass& { return *mp_plasma; }

	/**
	 * @brief
	 *  The voxel world renderer.
	 * @return The renderer.
	 */
	[[nodiscard]] auto getVoxel() -> RendererVoxel& { return *mp_voxel; }

private:
	/// The graphics device (declared first: destroyed after every resource of the renderer).
	uniq<gpu::RenderDevice> mp_device;
	/// The state of the renderer.
	State m_internalState = State::Created;

	/**
	 * @brief
	 *  Data for the current scene.
	 */
	struct SceneData {
		/// View projection Matrix.
		math::mat4 viewProjectionMatrix;
	};

	/// The actual sceneData.
	uniq<SceneData> mp_sceneData;
	/// Actual library of textures.
	uniq<TextureLibrary> mp_textureLibrary;
	/// Textures of the references `getTexture` resolved, by reference: a draw finds them without an allocation.
	std::unordered_map<std::string, shared<gpu::Texture2D>> m_textureReferences;
	/// Active renderer stack (may be empty — the direct `Renderer2D` path is then used).
	RenderStack m_renderStack;
	/// Frame graph of the scene renders.
	RenderGraph m_renderGraph;
	/// Renderer families initialised by initShaders().
	RendererSet m_rendererSet;

	/// The batched 2D renderer (quads, circles, lines, text).
	uniq<Renderer2D> mp_renderer2D;
	/// The 3D renderer (meshes, lights, shadows).
	uniq<Renderer3D> mp_renderer3D;
	/// The mesh renderer of the scene meshes.
	uniq<RendererMesh> mp_mesh;
	/// The isometric terrain renderer.
	uniq<RendererIsometric> mp_isometric;
	/// The tilemap renderer.
	uniq<RendererTilemap> mp_tilemap;
	/// The raycast renderer.
	uniq<RendererRaycast> mp_raycast;
	/// The particle renderer.
	uniq<RendererParticles> mp_particles;
	/// The graphics quality of the scenes drawn.
	QualitySettings m_quality;
	/// Render scale held to the target frame time of the quality.
	DynamicResolution m_dynamicResolution;
	/// Frame of the last GPU timing the dynamic resolution counted.
	uint64_t m_dynamicFrame = 0;
	/// Whether the dynamic resolution started the GPU timestamps.
	bool m_dynamicTimestamps = false;
	/// Brightness and gamma of the main view.
	DisplayAdjust m_displayAdjust;
	/// The planet renderer.
	uniq<RendererPlanet> mp_planet;
	/// The background texture renderer.
	uniq<BackgroundRenderer> mp_background;
	/// The post-process chain.
	uniq<PostProcess> mp_postProcess;
	/// The lens flare pass.
	uniq<LensFlare> mp_lensFlare;
	/// The reflection probes.
	uniq<ReflectionProbes> mp_reflectionProbes;
	/// The colour encoder of the display targets.
	uniq<ColorEncoder> mp_colorEncoder;
	/// The colour-vision filter.
	uniq<ColorVision> mp_colorVision;
	/// The post-process anti-aliasing.
	uniq<AntiAliasing> mp_antiAliasing;
	/// Temporal anti-aliasing of the main view.
	uniq<TemporalAntiAliasing> mp_temporalAntiAliasing;
	/// The selection outline pass.
	uniq<OutlinePass> mp_outline;
	/// The pixel-art pass.
	uniq<PixelArtPass> mp_pixelArt;
	/// The decal projector.
	uniq<DecalPass> mp_decal;
	/// The volume ray marcher.
	uniq<VolumePass> mp_volume;
	/// The plasma glows.
	uniq<PlasmaPass> mp_plasma;
	/// The voxel world renderer.
	uniq<RendererVoxel> mp_voxel;
};

}// namespace owl::renderer
