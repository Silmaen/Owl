/**
 * @file Renderer3D.h
 * @author Silmaen
 * @date 04/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "math/vectors.h"
#include "renderer/Camera.h"
#include "renderer/EnvironmentMap.h"
#include "renderer/ProceduralSky.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/Texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace owl::renderer {
class Renderer;
struct MaterialProgram;


/// Number vectors of the material block: the parameters of a material graph, then of an engine program (planets).
constexpr size_t g_materialBlockValueCount = 10;

/**
 * @brief
 *  One vertex of a generic 3D mesh uploaded to `Renderer3D`.
 *
 * The layout mirrors the `mesh3d.slang` vertex input: object-space position,
 * normal (for the directional-light term), texture coordinate, the index of the
 * texture slot to sample from the bound array, an atlas sub-rect, and a
 * per-vertex ambient-occlusion term. The struct is
 * tightly packed (56 bytes) so it can be uploaded straight into a vertex buffer.
 */
struct Mesh3DVertex {
	/// Object-space position.
	math::vec3 position;
	/// Object-space normal (need not be normalized; the shader renormalizes).
	math::vec3 normal;
	/// Texture coordinate sampled from the selected texture slot.
	math::vec2 uv;
	/// Index into the bound texture array (`0` is the default white texture).
	uint32_t textureIndex = 0;
	/**
	 * @brief
	 *  Atlas sub-rect `(uMin, vMin, uSize, vSize)` the UV maps into; `{0,0,1,1}` = full texture. A geomorphing planet
	 *  chunk holds the normal and the height value of its parent there instead (read by its terrain program).
	 */
	math::vec4 tileRect{0.f, 0.f, 1.f, 1.f};
	/// Per-vertex ambient-occlusion multiplier of the lighting in `[0, 1]` (`1` = unoccluded).
	float ao = 1.f;
};

/**
 * @brief
 *  A vertex of a voxel chunk mesh, drawn by the `voxel` shader: 28 bytes.
 */
struct VoxelMeshVertex {
	/// World-space position (the chunk origin baked in).
	math::vec3 position;
	/**
	 * @brief
	 *  Face (bits 0-2: +X, -X, +Y, -Y, +Z, -Z), ambient occlusion (bits 3-10, `0..255`), tile-space u and v (bits
	 *  11-15 and 16-20, `0..16` across a merged quad).
	 */
	uint32_t packed = 0;
	/// Block surface packed by `data::voxel::packSurface`.
	uint32_t surface = 0;
	/// Atlas cell `(uMin, vMin)`, 16-bit unsigned normalized each, u in the low half.
	uint32_t tileOrigin = 0;
	/// Atlas cell `(uSize, vSize)`, 16-bit unsigned normalized each, u in the low half.
	uint32_t tileSize = 0;
};

/**
 * @brief
 *  One vertex of a skinned mesh: a `Mesh3DVertex` and the joints moving it (`skinned3d.slang`, 88 bytes).
 */
struct SkinnedMesh3DVertex {
	/// The vertex in bind space.
	Mesh3DVertex vertex;
	/// Bone indices of up to four joints, into the palette of the draw.
	std::array<int32_t, 4> joints{0, 0, 0, 0};
	/// Weight of each joint (all zero keeps the bind-space vertex).
	math::vec4 weights{0.f, 0.f, 0.f, 0.f};
};

/**
 * @brief
 *  A light as the 3D shaders read it (one element of the light storage buffer, std430).
 */
struct GpuLight {
	/// xyz: world position (point, spot, centre of an area light); w: range.
	math::vec4 positionRange{0.f, 0.f, 0.f, 10.f};
	/**
	 * @brief
	 *  xyz: direction the light travels, normalized (directional, spot, rectangle, disc); w: type (0 directional,
	 *  1 point, 2 spot, 3 rectangle, 4 disc, 5 sphere, 6 star: a directional light at `positionRange`, `color` its
	 *  illuminance at the distance in `positionRange.w` (0: everywhere), `area.x` its index among the stars and
	 *  `area.y` the share of it the eye sees).
	 */
	math::vec4 directionType{0.f, -1.f, 0.f, 0.f};
	/**
	 * @brief
	 *  rgb: linear colour times the strength: illuminance (directional), luminous intensity (point, spot, sphere) or
	 *  luminance (rectangle, disc); w unused.
	 */
	math::vec4 color{1.f, 1.f, 1.f, 0.f};
	/**
	 * @brief
	 *  x: cosine of the inner angle, y: cosine of the outer angle (spot); z: local shadow entry (-1 none, set by the
	 *  renderer from `setLocalShadows`); w: angular radius of a directional light, in radians, or the height of the
	 *  soft glow over an area light (a glowing liquid), 0 for none.
	 */
	math::vec4 spotCosines{1.f, 0.f, -1.f, 0.f};
	/**
	 * @brief
	 *  xyz: half width axis of a rectangle, first half axis of a disc, in world units; w: half height of a rectangle,
	 *  radius of a disc or a sphere (the second half axis is perpendicular to the first and to the direction).
	 */
	math::vec4 area{0.f, 0.f, 0.f, 0.f};
};

/**
 * @brief
 *  The light a participating medium (particles, volumes) receives: one sun and a uniform ambient, pre-exposed.
 */
struct MediumLight {
	/// Direction the sun light travels, normalized (straight down without a sun).
	math::vec3 sunTravel{0.f, -1.f, 0.f};
	/// Linear colour times the illuminance of the sun, pre-exposed; black without a sun.
	math::vec3 sun{0.f, 0.f, 0.f};
	/// Light a white diffuse surface receives from the sky, averaged over the directions, pre-exposed.
	math::vec3 ambient{0.f, 0.f, 0.f};
};

/**
 * @brief
 *  The directional shadow the 3D shaders sample.
 */
struct ShadowSettings {
	/**
	 * @brief
	 *  Camera-relative view-projection of each cascade's light camera: its projection times its view without the
	 *  translation (`cameraRelativeView`).
	 */
	std::array<math::mat4, 4> relativeViewProjections{};
	/// World position of each cascade's light camera, the origin of its relative view-projection.
	std::array<math::vec3, 4> origins{};
	/// View depth where each cascade ends.
	math::vec4 splitDepths{0.f, 0.f, 0.f, 0.f};
	/// World size of a shadow-map texel, per cascade.
	math::vec4 texelWorldSizes{0.f, 0.f, 0.f, 0.f};
	/// Depth each cascade's light camera covers, in world units (`ShadowCascade::depthRange`).
	math::vec4 depthRanges{0.f, 0.f, 0.f, 0.f};
	/// Tangent of the angular radius of the light: 0 for hard shadows, soft ones (PCSS) above.
	float tanAngularRadius = 0.f;
	/// Third row of the view matrix of the camera: view depth = -(row . position).
	math::vec4 viewDepthRow{0.f, 0.f, 0.f, 0.f};
	/// Shadow map of each cascade (`RedFloat`, normalized device depth).
	std::array<shared<gpu::Texture2D>, 4> maps{};
	/// Number of cascades, 0 for no shadow.
	uint32_t cascadeCount = 0;
	/// Index in the lights of the directional light casting the shadow.
	int32_t lightIndex = -1;
	/// Normal-offset bias, in texels.
	float bias = 1.5f;
	/// Size of a cascade's shadow map, in texels.
	uint32_t resolution = 1024;
};

/**
 * @brief
 *  The shadow of a spot light: a perspective map from the light covering its outer cone.
 */
struct SpotShadow {
	/// Index in the lights of the spot light casting the shadow.
	uint32_t lightIndex = 0;
	/// Camera-relative view-projection of the light camera (`cameraRelativeView`).
	math::mat4 relativeViewProjection = math::identity<float, 4>();
	/// World position of the light camera, the origin of its relative view-projection.
	math::vec3 origin{0.f, 0.f, 0.f};
	/// Tangent of the half angle of the light camera (the world size of a texel grows with it).
	float tanHalfAngle = 1.f;
	/// Shadow map (`RedFloat`, normalized device depth).
	shared<gpu::Texture2D> map;
	/// Size of the map, in texels.
	uint32_t resolution = 1024;
	/// Normal-offset bias, in texels.
	float bias = 1.5f;
};

/**
 * @brief
 *  The shadow of a point light: a cube of six 90 degree faces around the light (`computePointShadowFaces`).
 */
struct PointShadow {
	/// Index in the lights of the point light casting the shadow.
	uint32_t lightIndex = 0;
	/// Depth of a face for a point at `d` along its axis: `depth.x() + depth.y() / d`.
	math::vec2 depth{0.f, 0.f};
	/// Shadow cube (`R32F`, normalized device depth of each face).
	shared<gpu::TextureCube> cube;
	/// Size of a face, in texels.
	uint32_t resolution = 512;
	/// Normal-offset bias, in texels.
	float bias = 1.5f;
	/// Radius of the emitting surface of an area light, in world units: its shadow softens with it (0 hard).
	float lightSize = 0.f;
};

/**
 * @brief
 *  The shadows of the point and spot lights the 3D shaders sample, within the budget of the backend
 *  (`getLocalShadowBudget`): the entries past it are ignored.
 */
struct LocalShadowSettings {
	/// Shadows of spot lights.
	std::vector<SpotShadow> spots;
	/// Shadows of point lights.
	std::vector<PointShadow> points;
};

/**
 * @brief
 *  A local reflection probe the 3D shaders sample: a cube of the scene prefiltered by roughness (level i for roughness
 *  i / (levelCount - 1)) and its volume of influence, axis-aligned in world space.
 */
struct ReflectionProbeData {
	/// World position of the capture, centre of the volume.
	math::vec3 position{0.f, 0.f, 0.f};
	/// Half size of a box volume along each world axis.
	math::vec3 extents{1.f, 1.f, 1.f};
	/// Radius of a sphere volume, 0 for a box.
	float sphereRadius = 0.f;
	/// Distance over which the probe fades in from the border of its volume.
	float blendDistance = 0.f;
	/// Whether the reflected direction is projected on the volume instead of seen from infinitely far.
	bool parallax = true;
	/// Scale of the captured radiance.
	float intensity = 1.f;
	/// Exposure the cube was captured with (`Renderer3D::getExposure` then), to follow a later exposure.
	float captureExposure = 1.f;
	/// The prefiltered cube, `Rgba16F`.
	shared<gpu::TextureCube> cube;
};

/**
 * @brief
 *  The air of a planet laid over the meshes: each shaded point is dimmed by the transmittance of the air from the eye
 *  to it and gets the sunlight that air scatters, as the ground of the planet does.
 */
struct AirVeil {
	/// Centre of the planet from the eye, in metres along the world axes.
	math::vec3 centre{0.f, 0.f, 0.f};
	/// Radius of the sea surface and of the atmosphere shell, scale heights of the Rayleigh and of the Mie density.
	math::vec4 shape{1.f, 1.f, 1.f, 1.f};
	/// Scattering coefficients per metre at the sea surface: Rayleigh per channel, Mie.
	math::vec4 scattering{0.f, 0.f, 0.f, 0.f};
	/// Direction toward the sun of the planet.
	math::vec3 toSun{0.f, 1.f, 0.f};
	/// Illuminance of the sun times the scattering intensity of the planet, before the exposure.
	math::vec3 sunlight{0.f, 0.f, 0.f};
	/// Whether the shell of the planet is drawn after the meshes: it then covers those behind it itself.
	bool shellAfter = false;
};

/**
 * @brief
 *  Per-draw parameters of a mesh, written to the model uniform buffer next to the model matrix.
 */
class Material;

/**
 * @brief
 *  Image-based lighting the 3D shaders read: an equirectangular environment prefiltered by roughness and its diffuse
 *  harmonics.
 */
struct EnvironmentLighting {
	/// Prefiltered levels (level i for roughness i / (levelCount - 1)), RGBA float textures.
	std::array<shared<gpu::Texture2D>, 6> levels{};
	/// Number of valid levels, 0 without an environment.
	uint32_t levelCount = 0;
	/// Diffuse irradiance.
	SphericalHarmonics irradiance;
	/// Luminance, in cd/m², of a pixel value of 1 in the levels, or of a white `ambient`.
	float intensity = 1.f;
	/// Rotation of the environment about Y, radians.
	float rotation = 0.f;
	/// Linear colour of the constant sky lighting without levels, times `intensity`; empty keeps the layer ambient.
	std::optional<math::vec3> ambient;
	/// Sun, moon and stars drawn by the sky over the levels (a procedural sky); none by default.
	SkyBodies bodies;
	/// The sky draws its image filtered bilinearly (in the shader: a float image has no filtering sampler).
	bool filteredSky = false;
};

/**
 * @brief
 *  Per-draw parameters of a mesh, written to the model uniform buffer next to the model matrix.
 */
struct MeshDrawParams {
	/// Colour multiplied with the base colour of the material (an entity tint).
	math::vec4 tint{1.f, 1.f, 1.f, 1.f};
	/// Value written to the entity-id attachment for picking; `-1` for none.
	int32_t entityId = -1;
	/// Material of the draw; null draws the default material with the textures of the draw.
	const Material* material = nullptr;
	/// Without a material: blend with the base-colour alpha instead of drawing opaque.
	bool blended = false;
	/// Draw flat at the depth of the model origin: whole in front of or behind any other surface (a walking actor).
	bool flatDepth = false;
	/// Opaque instanced draws: the vertices carry their entity id in their tile rect (`packVertexEntityId`, a merge).
	bool vertexEntityIds = false;
	/// Without a material: the surface block of the draw, compiled into a variant of the mesh shader (planet terrain).
	const MaterialProgram* program = nullptr;
	/// Number parameters the surface block of `program` reads (`g_materialBlockValueCount` vectors at most).
	std::span<const math::vec4> programValues{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/**
	 * @brief
	 *  Stars (lights of type 6) of the draw: x the drawn-to-true position factor (1 / scaled-space scale), y to w the
	 *  share of stars 0, 1 and 2 the receiver sees past the eclipses (below 0: the eye's share).
	 */
	math::vec4 starReceiver{1.f, -1.f, -1.f, -1.f};
	/**
	 * @brief
	 *  Opaque instanced draws: the tile of an atlas the instance shows, its column plus 65536 times its row, counted
	 *  from the tile rect of the vertices in steps of its size (the card of an impostor).
	 */
	int32_t atlasTile = 0;
	/// Glow, soot and frost over the surface, packed by `packPartLook`; 0 for none.
	uint32_t partLook = 0;
	/**
	 * @brief
	 *  Opaque instanced draws of a merge (`vertexEntityIds`): the look of each part (one `packPartLook` each) by the
	 *  index its vertices carry, in place of `partLook`; null for none, else it lives until the meshes are drawn.
	 */
	gpu::StorageBuffer* partLooks = nullptr;
	/**
	 * @brief
	 *  Opaque instanced draws of a merge (`vertexEntityIds`): what moves each part to its bent place (one `PartBend`
	 *  each) by the index its vertices carry; null for none, else it lives until the meshes are drawn.
	 */
	gpu::StorageBuffer* partBends = nullptr;
	/// Farthest a vertex moves with `partBends`, in world units: the culling box grows by it.
	float bendReach = 0.f;
};

/**
 * @brief
 *  One instance of an instanced mesh draw, as the `mesh3d` shader reads it (std430, 96 bytes).
 */
struct MeshInstance {
	/// Model (object-to-world) matrix.
	math::mat4 model = math::identity<float, 4>();
	/// Colour multiplied with the base colour of the material.
	math::vec4 tint{1.f, 1.f, 1.f, 1.f};
	/**
	 * @brief
	 *  x: entity id written for picking (`-1` for none); y: bit 0 set when flat in depth (`MeshDrawParams::flatDepth`),
	 *  the look from bit 1 (`MeshDrawParams::partLook`); z: 1 when the vertices carry their entity id
	 *  (`MeshDrawParams::vertexEntityIds`), 2 when they read their look too (`MeshDrawParams::partLooks`), plus 4 when
	 *  they read their bend (`MeshDrawParams::partBends`); w: tile of the atlas (`MeshDrawParams::atlasTile`).
	 */
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

/**
 * @brief
 *  Where an instanced draw reads its instances: draw instance i is `instances[visible[visibleBase + i]]`.
 */
struct MeshInstanceBuffers {
	/// The `MeshInstance` records.
	shared<gpu::StorageBuffer> instances;
	/// Indices (one `uint32_t` each) of the instances to draw.
	shared<gpu::StorageBuffer> visible;
	/// First entry of the draw in `visible`.
	uint32_t visibleBase = 0;
	/// Looks of the parts of a merge (`MeshDrawParams::partLooks`), null for none.
	gpu::StorageBuffer* partLooks = nullptr;
	/// Bends of the parts of a merge (`MeshDrawParams::partBends`), null for none.
	gpu::StorageBuffer* partBends = nullptr;
};

/**
 * @brief
 *  Forward 3D renderer: depth-tested, PBR-shaded meshes lit by the scene lights, shadows and environment.
 *
 * A mesh is uploaded once via `createMesh` (returning an opaque GPU handle). `drawMesh` draws it with a model matrix;
 * `drawMeshInstanced` and `drawMeshIndirect` draw many instances of it with one material, reading the model, tint and
 * entity id of each instance from a storage buffer (`MeshInstance`). `RendererMesh` and `RendererVoxel` build on it.
 * Like `Renderer2D` it is a static facade with no instances; it owns its descriptor block and scene uniform buffer.
 */
class OWL_API Renderer3D final {
public:
	/**
	 * @brief
	 *  Create the renderer of an engine renderer, not initialised yet (`init`).
	 * @param[in,out] ioRenderer The engine renderer holding this one.
	 */
	explicit Renderer3D(Renderer& ioRenderer);

	~Renderer3D();

	Renderer3D(const Renderer3D&) = delete;

	Renderer3D(Renderer3D&&) = delete;

	auto operator=(const Renderer3D&) -> Renderer3D& = delete;

	auto operator=(Renderer3D&&) -> Renderer3D& = delete;

	/// Opaque handle to a GPU-resident mesh created by `createMesh`.
	using MeshHandle = shared<gpu::DrawData>;

	/// Pipeline state of an opaque mesh: depth tested and written.
	static constexpr gpu::PipelineState opaqueMeshState{.depthTest = true, .depthWrite = true};

	/// Pipeline state of a blended mesh drawn back-to-front: depth tested, not written.
	static constexpr gpu::PipelineState transparentMeshState{.depthTest = true, .depthWrite = false};

	/**
	 * @brief
	 *  Initialize the renderer (descriptor block, scene UBO, default texture, shader).
	 */
	void init();

	/**
	 * @brief
	 *  Release all GPU resources held by the renderer.
	 */
	void shutdown();

	/**
	 * @brief
	 *  Check whether the renderer is initialised.
	 * @return True between init() and shutdown().
	 */
	[[nodiscard]] auto isReady() -> bool;

	/**
	 * @brief
	 *  Begin a frame: bind the camera and enable depth testing.
	 * @param[in] iCamera The camera whose view-projection drives the frame.
	 */
	void beginScene(const Camera& iCamera);

	/**
	 * @brief
	 *  Set the seconds the material graphs read (`Time`), kept for the draws that follow.
	 * @param[in] iSeconds Seconds of the scene.
	 */
	void setTime(float iSeconds);

	/**
	 * @brief
	 *  Number of material graph shaders built so far, the failed ones included.
	 * @return The count.
	 */
	[[nodiscard]] auto getMaterialShaderCount() -> size_t;

	/**
	 * @brief
	 *  End a frame: restore depth state for subsequent 2D layers.
	 */
	void endScene();

	/**
	 * @brief
	 *  Set the lighting of the layer: its sun, lighting a scene that has no light, and its ambient, the constant sky
	 *  when the scene has no environment.
	 * @param[in] iSunDirection Direction the light travels (will be normalized).
	 * @param[in] iSunIlluminance Illuminance of the sun, in lux.
	 * @param[in] iAmbient Radiance of the constant sky, in cd/m² per channel.
	 */
	void setLighting(const math::vec3& iSunDirection, float iSunIlluminance, const math::vec3& iAmbient);

	/**
	 * @brief
	 *  Set the exposure every physical light value is multiplied by before shading (lights, sun, sky, emissive).
	 * @param[in] iExposure The exposure, `exposureOf(ev100)` for a camera set to an EV100.
	 */
	void setExposure(float iExposure);

	/**
	 * @brief
	 *  Get the exposure every physical light value is multiplied by.
	 * @return The exposure.
	 */
	[[nodiscard]] auto getExposure() -> float;

	/**
	 * @brief
	 *  Light a white diffuse surface of a normal receives from the ambient (environment, constant sky or layer
	 *  ambient), the directional scene lights and the layer sun, as the 3D shaders see it: irradiance over pi,
	 *  pre-exposed. Point and spot lights are left out. The sprites of a 3D scene take it as their ambient.
	 * @param[in] iNormal The unit normal of the surface.
	 * @return The linear light factor (1 lights a white surface to white before the exposure compensation).
	 */
	[[nodiscard]] auto getSurfaceLight(const math::vec3& iNormal) -> math::vec3;

	/**
	 * @brief
	 *  Sun and ambient a participating medium is lit by: the directional light casting the shadow (else the first
	 *  directional scene light, else the layer sun) and the ambient of `getSurfaceLight` averaged over the directions.
	 * @return The light, pre-exposed.
	 */
	[[nodiscard]] auto getMediumLight() -> MediumLight;

	/**
	 * @brief
	 *  Exposure of a camera set to an exposure value at ISO 100: 1 / (1.2 · 2^EV100).
	 * @param[in] iEv100 The exposure value (15 sunny day, 4 candle-lit room).
	 * @return The exposure.
	 */
	[[nodiscard]] static auto exposureOf(float iEv100) -> float;

	/**
	 * @brief
	 *  Set the lights of the scene; with none, the meshes are lit by the sun of `setLighting`.
	 * @param[in] iLights The lights, at most `g_maxLights` are used.
	 */
	void setSceneLights(std::span<const GpuLight> iLights);

	/**
	 * @brief
	 *  Choose whether the sun of `setLighting` lights the meshes when the scene gives no light (on by default).
	 * @param[in] iEnabled False keeps the meshes unlit by any sun, as when every light of a scene is off.
	 */
	void setLayerSun(bool iEnabled);

	/**
	 * @brief
	 *  Whether the sun of `setLighting` lights the meshes when the scene gives no light.
	 * @return True when it does.
	 */
	[[nodiscard]] auto isLayerSunEnabled() -> bool;

	/**
	 * @brief
	 *  Set a constant light added to every lit surface, unshadowed and independent of the environment (the editor
	 *  uses it to see dark places; black by default).
	 * @param[in] iRadiance Linear radiance added.
	 */
	void setEditorAmbient(const math::vec3& iRadiance);

	/**
	 * @brief
	 *  Set the directional shadow the meshes sample (`cascadeCount` 0 for none).
	 * @param[in] iShadow The shadow.
	 */
	void setShadow(const ShadowSettings& iShadow);

	/**
	 * @brief
	 *  Set the shadows of the point and spot lights the meshes sample (empty for none).
	 * @param[in] iShadows The shadows, the lights they belong to given by `setSceneLights`.
	 */
	void setLocalShadows(const LocalShadowSettings& iShadows);

	/**
	 * @brief
	 *  Set the reflection probes the meshes sample (empty for none): at most the point shadow budget of the backend
	 *  (`getLocalShadowBudget`), each one taking the cube slot after the point shadows.
	 * @param[in] iProbes The probes, the most important first.
	 */
	void setReflectionProbes(std::span<const ReflectionProbeData> iProbes);

	/**
	 * @brief
	 *  Lay the air of a planet over the meshes drawn until the next `beginScene`, which takes it off. Does nothing in a
	 *  shadow pass, nor on WebGPU, where the ground has no such air.
	 * @param[in] iVeil The air, as seen from the eye of the scene.
	 */
	void setAirVeil(const AirVeil& iVeil);

	/**
	 * @brief
	 *  Get the local shadow a light samples, after `setLocalShadows`.
	 * @param[in] iLightIndex Index of the light.
	 * @return The entry of its shadow in the shader table, -1 without shadow.
	 */
	[[nodiscard]] auto getLocalShadowEntry(uint32_t iLightIndex) -> int32_t;

	/**
	 * @brief
	 *  Draw the next meshes into a shadow map: the shaders write the depth, the transparent meshes are skipped.
	 * @param[in] iShadowPass True while a shadow cascade renders.
	 */
	void setShadowPass(bool iShadowPass);

	/**
	 * @brief
	 *  Set the image-based lighting; a `levelCount` of 0 lights the meshes with the layer ambient as a constant sky.
	 * @param[in] iEnvironment The environment.
	 */
	void setEnvironment(const EnvironmentLighting& iEnvironment);

	/**
	 * @brief
	 *  The scene behind the next draws: what the materials of a graph reading it (`MaterialProgram::readsScene`)
	 *  sample in map slots 6 (colour) and 5 (depth); null for none.
	 * @param[in] iColor A copy of the colour drawn so far.
	 * @param[in] iDepth The depth of the scene.
	 */
	void setSceneTextures(const shared<gpu::Texture2D>& iColor, const shared<gpu::Texture2D>& iDepth);

	/**
	 * @brief
	 *  Draw the environment as the sky over the whole target (no depth), for the camera of the last `beginScene`.
	 *  Nothing without an environment.
	 */
	void drawSky();

	/**
	 * @brief
	 *  Check whether a shadow cascade renders.
	 * @return True during a shadow pass.
	 */
	[[nodiscard]] auto isShadowPass() -> bool;

	/**
	 * @brief
	 *  Make a shadow pass draw the blended meshes as depth writers (a layer depth the composite of a multisampled
	 *  layer reads), instead of skipping them as a shadow map does.
	 * @param[in] iBlendedDepth True to draw the blended meshes in the next shadow pass.
	 */
	void setBlendedDepth(bool iBlendedDepth);

	/**
	 * @brief
	 *  Check whether a shadow pass draws the blended meshes (`setBlendedDepth`).
	 * @return True when the blended meshes write depth in a shadow pass.
	 */
	[[nodiscard]] auto isBlendedDepth() -> bool;

	/**
	 * @brief
	 *  Make a shadow pass draw the blended meshes only (`setBlendedDepth` on): the opaque meshes and the planets are
	 *  skipped.
	 * @param[in] iOnly True to skip what is not blended in the next shadow pass.
	 */
	void setBlendedDepthOnly(bool iOnly);

	/**
	 * @brief
	 *  Check whether a shadow pass draws the blended meshes only (`setBlendedDepthOnly`).
	 * @return True when the opaque meshes are skipped in a shadow pass.
	 */
	[[nodiscard]] auto isBlendedDepthOnly() -> bool;

	/**
	 * @brief
	 *  Get the eye position of the current pass (`beginScene`), in world space; a cascade's light camera in a shadow pass.
	 * @return The eye position.
	 */
	[[nodiscard]] auto getEyePosition() -> math::vec3;

	/**
	 * @brief
	 *  Get the view-projection of the current pass (`beginScene`), a cascade's light camera in a shadow pass.
	 * @return The view-projection.
	 */
	[[nodiscard]] auto getViewProjection() -> math::mat4;

	/// Most lights the meshes read.
	static constexpr uint32_t g_maxLights = 64;
	/// EV100 used without a camera (previews): a sunny day.
	static constexpr float g_defaultEv100 = 15.f;
	/// First texture slot of the shadow maps (one per cascade).
	static constexpr uint32_t g_shadowMapSlot = 16;
	/// First texture slot of the spot shadow maps (as many as the spot budget of the backend).
	static constexpr uint32_t g_spotShadowSlot = 20;
	/// Size of the table of reflection probes the 3D shaders read: the largest point shadow budget.
	static constexpr uint32_t g_maxReflectionProbes = 16;

	/**
	 * @brief
	 *  Get the default white texture bound to slot `0`, to bind where a mesh samples slot `1` without a texture.
	 * @return The texture, null before `init`.
	 */
	[[nodiscard]] auto getWhiteTexture() -> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Upload a skinned mesh to the GPU (`skinned3d` shader) and return a handle for `drawSkinnedMesh`.
	 * @param[in] iVertices The vertices with their joints.
	 * @param[in] iIndices Triangle-list indices into `iVertices`.
	 * @param[in] iState Fixed-function state of the draw.
	 * @return A handle to the uploaded mesh.
	 */
	[[nodiscard]] auto createSkinnedMesh(std::span<const SkinnedMesh3DVertex> iVertices,
										 std::span<const uint32_t> iIndices,
										 const gpu::PipelineState& iState = opaqueMeshState) -> MeshHandle;

	/**
	 * @brief
	 *  Draw a skinned mesh with one material, its vertices moved by a palette of skin matrices.
	 * @param[in] iMesh Handle from `createSkinnedMesh`.
	 * @param[in] iModel The model (object-to-world) matrix.
	 * @param[in] iSkin Storage buffer of skin matrices (one `math::mat4` each).
	 * @param[in] iFirstMatrix First matrix of the palette of this draw in `iSkin`.
	 * @param[in] iTextures Textures of the draw without a material (slot 1 onward).
	 * @param[in] iParams Tint, entity id and material of the draw.
	 */
	void drawSkinnedMesh(const MeshHandle& iMesh, const math::mat4& iModel, const shared<gpu::StorageBuffer>& iSkin,
						 uint32_t iFirstMatrix, std::span<const shared<gpu::Texture2D>> iTextures,
						 const MeshDrawParams& iParams);

	/// Storage binding of the skin palette, shared with the instance list (a skinned draw is never instanced).
	static constexpr uint32_t g_skinBinding = 5;

	/// Storage binding of the looks of the parts of a merge (`MeshDrawParams::partLooks`).
	static constexpr uint32_t g_partLookBinding = 8;

	/// Storage binding of the bends of the parts of a merge (`MeshDrawParams::partBends`).
	static constexpr uint32_t g_partBendBinding = 9;

	/**
	 * @brief
	 *  Upload a mesh to the GPU and return a handle for later drawing.
	 *
	 * The geometry is replaced in place with `updateMesh`. An empty index span yields a handle that draws
	 * nothing.
	 * @param[in] iVertices The mesh vertices.
	 * @param[in] iIndices Triangle indices into `iVertices`.
	 * @param[in] iShaderName Shader used to draw the mesh (`mesh3d` by default).
	 * @param[in] iState Pipeline state of every draw of the mesh (`transparentMeshState` for blended geometry).
	 * @return A handle usable with `drawMesh`.
	 */
	[[nodiscard]] auto createMesh(std::span<const Mesh3DVertex> iVertices, std::span<const uint32_t> iIndices,
								  const std::string& iShaderName = "mesh3d",
								  const gpu::PipelineState& iState = opaqueMeshState) -> MeshHandle;

	/**
	 * @brief
	 *  Replace the geometry of a mesh made by `createMesh` (an editable mesh: a deformed surface, a procedural shape).
	 *
	 * The handle, its shader and its pipeline state stay; the previous buffers are released once the frames in
	 * flight are done with them, so the update is safe between two frames on every backend. Build the new geometry
	 * before the layers draw: an upload in a frame closes the render pass.
	 * @param[in] iMesh The handle from `createMesh`.
	 * @param[in] iVertices The new vertices.
	 * @param[in] iIndices Triangle indices into `iVertices`; empty makes the mesh draw nothing.
	 * @return True when the mesh was updated; false for a null handle or a draw that cannot be edited.
	 */
	auto updateMesh(const MeshHandle& iMesh, std::span<const Mesh3DVertex> iVertices,
					std::span<const uint32_t> iIndices) -> bool;

	/**
	 * @brief
	 *  Upload a voxel chunk mesh to the GPU, drawn by the `voxel` shader with `drawMesh` or `drawMeshes`.
	 * @param[in] iVertices The compact vertices.
	 * @param[in] iIndices Triangle indices into `iVertices`.
	 * @param[in] iState Pipeline state of every draw of the mesh (`transparentMeshState` for blended geometry).
	 * @return A handle usable with `drawMesh`.
	 */
	[[nodiscard]] auto createVoxelMesh(std::span<const VoxelMeshVertex> iVertices, std::span<const uint32_t> iIndices,
									   const gpu::PipelineState& iState = opaqueMeshState) -> MeshHandle;

	/**
	 * @brief
	 *  Draw a previously created mesh with a model transform.
	 *
	 * Textures are bound to slots `1..N` (slot `0` is the default white texture);
	 * a vertex's `textureIndex` selects which slot it samples. A null handle or an
	 * empty texture span is a no-op / white-only draw.
	 * @param[in] iMesh The mesh handle from `createMesh`.
	 * @param[in] iModel The model (object-to-world) matrix.
	 * @param[in] iTextures Textures bound to slots `1..N` in order.
	 * @param[in] iParams Tint and entity id of the draw.
	 */
	void drawMesh(const MeshHandle& iMesh, const math::mat4& iModel,
				  std::span<const shared<gpu::Texture2D>> iTextures = {}, const MeshDrawParams& iParams = {});

	/**
	 * @brief
	 *  Draw many meshes that share one model matrix and texture set.
	 *
	 * Sets the model UBO and binds the textures once, then issues a geometry-only
	 * draw per mesh — far cheaper than calling `drawMesh` per mesh when they share
	 * state (e.g. all chunks of one voxel world). Null / empty handles are skipped.
	 * @param[in] iMeshes The mesh handles to draw.
	 * @param[in] iModel The shared model (object-to-world) matrix.
	 * @param[in] iTextures Textures bound to slots `1..N` in order.
	 * @param[in] iParams Tint and entity id shared by the draws.
	 */
	void drawMeshes(std::span<const MeshHandle> iMeshes, const math::mat4& iModel,
					std::span<const shared<gpu::Texture2D>> iTextures = {}, const MeshDrawParams& iParams = {});

	/**
	 * @brief
	 *  Draw instances of a mesh with one material (`mesh3d` only), the instance count known on the CPU.
	 * @param[in] iMesh The mesh to draw.
	 * @param[in] iBuffers Where the instances are read.
	 * @param[in] iInstanceCount Number of instances drawn.
	 * @param[in] iTextures Textures without a material (slot 1 onward).
	 * @param[in] iParams Material and blending of the draw; tint and entity id come from the instances.
	 */
	void drawMeshInstanced(const MeshHandle& iMesh, const MeshInstanceBuffers& iBuffers, uint32_t iInstanceCount,
						   std::span<const shared<gpu::Texture2D>> iTextures, const MeshDrawParams& iParams);

	/**
	 * @brief
	 *  Draw instances of a mesh with one material (`mesh3d` only), the instance count read on the GPU from an indirect
	 *  command a culling pass wrote.
	 * @param[in] iMesh The mesh to draw.
	 * @param[in] iBuffers Where the instances are read.
	 * @param[in] iCommands SSBO of `DrawIndexedIndirectCommand` records.
	 * @param[in] iCommandIndex Command of this draw.
	 * @param[in] iTextures Textures without a material (slot 1 onward).
	 * @param[in] iParams Material and blending of the draw; tint and entity id come from the instances.
	 */
	void drawMeshIndirect(const MeshHandle& iMesh, const MeshInstanceBuffers& iBuffers,
						  const shared<gpu::StorageBuffer>& iCommands, uint32_t iCommandIndex,
						  std::span<const shared<gpu::Texture2D>> iTextures, const MeshDrawParams& iParams);

private:
	/// State of the renderer.
	struct Data;
	/// The engine renderer holding this one.
	Renderer& m_renderer;
	/// The state (GPU resources, batches).
	uniq<Data> mp_data;
};

}// namespace owl::renderer
