/**
 * @file Renderer3D.cpp
 * @author Silmaen
 * @date 04/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer3D.h"

#include "math/linAlgebra.h"
#include "math/matrixCreation.h"
#include "renderer/AreaLights.h"
#include "renderer/ClipSpace.h"
#include "renderer/LocalShadows.h"
#include "renderer/Material.h"
#include "renderer/MaterialGraph.h"

#include "renderer/Renderer.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/Shader.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"
#if OWL_WITH_RENDER
#include "renderer/utils/shaderFileUtils.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace owl::renderer {

inline namespace detail_renderer3d {
constexpr const char* k_RendererKey = "Renderer3D";
constexpr const char* k_ShaderFolder = "renderer3D";
// Largest 2D slot count (Vulkan): the fixed slots, then the spot shadow maps of the largest budget.
constexpr uint32_t k_MaxTextureSlots = Renderer3D::g_spotShadowSlot + g_vulkanLocalShadowBudget.spot;
// Largest cube count (Vulkan): the point shadow cubes, then as many reflection probes.
constexpr uint32_t k_MaxCubeSlots = 2 * g_vulkanLocalShadowBudget.point;
constexpr uint32_t k_CubeBinding = 7;

// Identifier of this renderer's descriptor block, resolved once.
static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(k_RendererKey);
	return sId;
}

struct SceneUbo {
	math::mat4 viewProjection = math::identity<float, 4>();
	math::mat4 model = math::identity<float, 4>();
	// xyz: direction of the sun of the layer; w: its pre-exposed illuminance, 0 when it does not light.
	math::vec4 sunDirection{-0.4f, -1.0f, -0.6f, 0.f};
	// rgb: editor ambient added to every lit surface; w: exposure of the emissive.
	math::vec4 ambient{0.f, 0.f, 0.f, 0.f};
	math::vec4 tint{1.f, 1.f, 1.f, 1.f};
	// x: entity id, y: linear target, z: shadow pass, w: first visible instance (-1 for a single draw).
	std::array<int32_t, 4> ids{-1, 0, 0, -1};
	// xyz: eye, origin of the camera-relative space of the shaders; w: -1 when the projection winds faces backwards.
	math::vec4 origin{0.f, 0.f, 0.f, 1.f};
	// x: 1 when the draw is flat in depth (`MeshDrawParams::flatDepth`), y: its look (`MeshDrawParams::partLook`).
	std::array<int32_t, 4> flags{0, 0, 0, 0};
	// Where the stars light the draw from (`MeshDrawParams::starReceiver`).
	math::vec4 receiver{1.f, -1.f, -1.f, -1.f};
};

// One local shadow as the shaders read it (LocalShadow in pbr.slangh).
struct LocalShadowUbo {
	math::mat4 viewProjection = math::identity<float, 4>();
	// x: texture slot (2D slot of a spot, cube index of a point), y: resolution, z: bias in texels, w: 1 point, 2 spot.
	math::vec4 params{0.f, 0.f, 0.f, 0.f};
	// xy: depth of a point-light face (depth.x + depth.y / d), z: tangent of the half angle of the light camera.
	math::vec4 depth{0.f, 0.f, 1.f, 0.f};
};

// One reflection probe as the shaders read it (ReflectionProbe in pbr.slangh).
struct ProbeUbo {
	// xyz: centre relative to the eye, w: 0 box, 1 sphere.
	math::vec4 center{0.f, 0.f, 0.f, 0.f};
	// xyz: half size of a box, w: radius of a sphere.
	math::vec4 extents{0.f, 0.f, 0.f, 0.f};
	// x: blend distance, y: pre-exposed scale of the radiance, z: prefiltered levels, w: 1 with parallax.
	math::vec4 params{0.f, 0.f, 0.f, 0.f};
};

// The air of a planet over the meshes as the shaders read it (AirVeil in pbr.slangh).
struct AirVeilUbo {
	// xyz: centre of the planet from the eye, w: 0 no veil, 1 a veil, 2 with the shell drawn after the meshes.
	math::vec4 centre{0.f, 0.f, 0.f, 0.f};
	math::vec4 shape{1.f, 1.f, 1.f, 1.f};
	math::vec4 scattering{0.f, 0.f, 0.f, 0.f};
	math::vec4 toSun{0.f, 1.f, 0.f, 0.f};
	// rgb: pre-exposed.
	math::vec4 sunlight{0.f, 0.f, 0.f, 0.f};
};

static_assert(sizeof(SceneUbo) == 240, "SceneUbo must match the std140 layout of Scene3D in the renderer3D shaders.");

struct LightingUbo {
	// x: light count (0 lights with the sun of the layer), y: cascade count, z: index of the shadowed light.
	std::array<int32_t, 4> counts{0, 0, -1, 0};
	math::vec4 splitDepths{0.f, 0.f, 0.f, 0.f};
	math::vec4 texelWorldSizes{0.f, 0.f, 0.f, 0.f};
	math::vec4 viewDepthRow{0.f, 0.f, 0.f, 0.f};
	// x: normal-offset bias in texels, y: shadow-map size in texels, z: tangent of the angular radius of the light.
	math::vec4 shadowParams{1.5f, 1024.f, 0.f, 0.f};
	// x: intensity, y / z: cosine / sine of the rotation about Y, w: number of prefiltered levels (0 none).
	math::vec4 environment{1.f, 1.f, 0.f, 0.f};
	std::array<math::vec4, 9> irradiance{};
	std::array<math::mat4, 4> cascades{};
	// xyz: direction towards the sun (rotated as the environment is looked up), w: angular radius of the discs (0 none).
	math::vec4 skySun{0.f, 1.f, 0.f, 0.f};
	// Pre-exposed radiances: x sun disc, y moon disc, z brightest stars.
	math::vec4 skyBodies{0.f, 0.f, 0.f, 0.f};
	// Depth each cascade's light camera covers, in world units.
	math::vec4 cascadeDepths{0.f, 0.f, 0.f, 0.f};
	AirVeilUbo air;
	// Reflection probes, the table declared whole on every backend.
	std::array<ProbeUbo, Renderer3D::g_maxReflectionProbes> probes{};
	// Shadows of local lights; the OpenGL shaders declare the first entries of the table only.
	std::array<LocalShadowUbo, g_maxLocalShadows> localShadows{};
};

static_assert(Renderer3D::g_maxReflectionProbes == g_vulkanLocalShadowBudget.point,
			  "Every point shadow cube slot has its reflection probe slot.");
static_assert(sizeof(LightingUbo) == 624 + Renderer3D::g_maxReflectionProbes * 48 + g_maxLocalShadows * 96,
			  "LightingUbo must match the std140 layout of Lighting in the renderer3D shaders.");

struct MaterialUbo {
	math::vec4 baseColor{1.f, 1.f, 1.f, 1.f};
	// rgb: emitted colour (sRGB), w: alpha cutoff.
	math::vec4 emissive{0.f, 0.f, 0.f, 0.5f};
	// x metallic, y roughness, z normal scale, w occlusion strength.
	math::vec4 factors{0.f, 0.5f, 1.f, 1.f};
	// x clearcoat, y clearcoat roughness, z anisotropy, w anisotropy rotation.
	math::vec4 layers{0.f, 0.f, 0.f, 0.f};
	// rgb sheen colour (sRGB), w sheen roughness.
	math::vec4 sheen{0.f, 0.f, 0.f, 0.f};
	// x shading model, y alpha mode, z map mask, w toon bands.
	std::array<int32_t, 4> model{0, 0, 0, 3};
	// x toon rim, y emissive strength.
	math::vec4 toon{0.5f, 1.f, 0.f, 0.f};
	std::array<int32_t, 4> channels{2, 1, 0, 0};
	// x: seconds of the scene.
	math::vec4 graphTime{0.f, 0.f, 0.f, 0.f};
	// Number parameters of a material graph.
	std::array<math::vec4, g_materialBlockValueCount> graph{};
};

static_assert(sizeof(MaterialUbo) == 304,
			  "MaterialUbo must match the std140 layout of MaterialData in the renderer3D shaders.");

constexpr uint32_t g_materialSlotEnd = 1 + g_materialMapCount;
constexpr uint32_t g_environmentSlot = 7;
constexpr uint32_t g_dfgSlot = 13;
constexpr uint32_t g_dfgSize = 64;
constexpr uint32_t g_ltcSlot = 14;
constexpr uint32_t g_clippedSphereSlot = 15;
constexpr uint32_t g_instanceBinding = 5;
constexpr uint32_t g_visibleBinding = 6;

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	Renderer3D* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	// Variants of the mesh shaders a material graph compiles to, by name; null when the variant does not compile.
	std::unordered_map<std::string, shared<gpu::Shader>> materialShaders;
	shared<gpu::UniformBuffer> sceneUniformBuffer;
	shared<gpu::UniformBuffer> materialUniformBuffer;
	shared<gpu::Texture2D> dfgTexture;
	// The scene behind the draws of a graph reading it: a copy of its colour, its depth.
	shared<gpu::Texture2D> sceneColor;
	shared<gpu::Texture2D> sceneDepth;
	shared<gpu::Texture2D> ltcTexture;
	shared<gpu::Texture2D> clippedSphereTexture;
	Renderer3D::MeshHandle skyMesh;
	EnvironmentLighting environment;
	MaterialUbo material;
	shared<gpu::UniformBuffer> lightingUniformBuffer;
	shared<gpu::StorageBuffer> lightBuffer;
	shared<gpu::Texture2D> whiteTexture;
	SceneUbo scene;
	LightingUbo lighting;
	// World view-projection of the camera of the scene (the uploaded one is camera-relative).
	math::mat4 viewProjection = math::identity<float, 4>();
	// Shadow cascades as the scene gives them (relative to their light camera) and the world view depth row.
	std::array<math::mat4, 4> cascades{};
	std::array<math::vec3, 4> cascadeOrigins{};
	math::vec4 worldViewDepthRow{0.f, 0.f, 0.f, 0.f};
	// Ambient radiance of the layer in nits (`setLighting`), the constant sky when the environment gives none.
	math::vec3 layerAmbient{4200.f, 4200.f, 4800.f};
	std::array<GpuLight, Renderer3D::g_maxLights> lights{};
	// Lights as the scene gives them, before the exposure.
	std::array<GpuLight, Renderer3D::g_maxLights> sceneLights{};
	// Exposure applied to every physical light value (1 / (1.2 * 2^EV100)).
	float exposure = Renderer3D::exposureOf(Renderer3D::g_defaultEv100);
	// Illuminance of the sun of the layer, in lux, and whether it lights a scene without light.
	float layerSunIlluminance = 100000.f;
	bool layerSun = true;
	// Display-referred light added in Edit mode.
	math::vec3 editorAmbient{0.f, 0.f, 0.f};
	std::array<shared<gpu::Texture2D>, 4> shadowMaps{};
	// Local shadows as the scene gives them, within the budget, and the shadow entry of each light (-1 none).
	LocalShadowSettings localShadows;
	// Reflection probes within the budget, the most important first.
	std::vector<ReflectionProbeData> probes;
	std::array<float, Renderer3D::g_maxLights> lightShadowEntries{};
	std::array<shared<gpu::Texture2D>, k_MaxTextureSlots> textureSlots;
	std::array<shared<gpu::TextureCube>, k_MaxCubeSlots> cubeSlots;
	// Slots the shaders of the active backend declare (`getLocalShadowBudget`).
	uint32_t textureSlotCount = k_MaxTextureSlots;
	uint32_t cubeSlotCount = k_MaxCubeSlots;
	bool shadowPass = false;
	bool blendedDepth = false;
	bool blendedDepthOnly = false;
};


static void setIrradiance(InternalData& ioData, const SphericalHarmonics& iHarmonics) {
	const auto coefficients = iHarmonics.toShaderCoefficients();
	for (size_t index = 0; index < coefficients.size(); ++index) {
		const auto& c = coefficients[index];
		ioData.lighting.irradiance[index] = math::vec4{c.x(), c.y(), c.z(), 0.f};
	}
}

// Every physical light value pre-exposed: lights, sun, environment or constant sky, and the exposure of the emissive.
static void refreshLighting(InternalData& ioData) {
	auto& data = ioData;
	const float exposure = data.exposure;
	const auto& environment = data.environment;
	data.lighting.environment = math::vec4{0.f, std::cos(environment.rotation), std::sin(environment.rotation),
										   static_cast<float>(environment.levelCount)};
	const auto& bodies = environment.bodies;
	const float bodyScale = std::max(environment.intensity, 0.f) * exposure;
	data.lighting.skySun = math::vec4{bodies.sunDirection.x(), bodies.sunDirection.y(), bodies.sunDirection.z(),
									  environment.levelCount > 0 ? bodies.discRadius : 0.f};
	data.lighting.skyBodies = math::vec4{bodies.sunRadiance * bodyScale, bodies.moonRadiance * bodyScale,
										 environment.levelCount > 0 ? bodies.starRadiance * bodyScale : 0.f,
										 (environment.filteredSky ? 1.f : 0.f) + (bodies.everywhere ? 2.f : 0.f)};
	if (environment.levelCount > 0) {
		setIrradiance(ioData, environment.irradiance);
		data.lighting.environment.x() = std::max(environment.intensity, 0.f) * exposure;
	} else {
		const math::vec3 sky =
				environment.ambient ? *environment.ambient * std::max(environment.intensity, 0.f) : data.layerAmbient;
		setIrradiance(ioData, SphericalHarmonics::constant(sky));
		data.lighting.environment.x() = exposure;
	}
	data.lighting.counts[3] = static_cast<int32_t>(data.probes.size());
	for (size_t index = 0; index < data.probes.size(); ++index) {
		const auto& probe = data.probes[index];
		auto& entry = data.lighting.probes[index];
		const bool sphere = probe.sphereRadius > 0.f;
		entry.center.w() = sphere ? 1.f : 0.f;
		entry.extents = math::vec4{probe.extents.x(), probe.extents.y(), probe.extents.z(), probe.sphereRadius};
		entry.params = math::vec4{std::max(probe.blendDistance, 0.f),
								  std::max(probe.intensity, 0.f) * exposure / std::max(probe.captureExposure, 1e-12f),
								  static_cast<float>(probe.cube->getLevelCount()), probe.parallax ? 1.f : 0.f};
	}
	data.scene.sunDirection.w() = data.layerSun ? data.layerSunIlluminance * exposure : 0.f;
	data.scene.ambient = math::vec4{data.editorAmbient.x(), data.editorAmbient.y(), data.editorAmbient.z(), exposure};
	const auto count = static_cast<size_t>(data.lighting.counts[0]);
	for (size_t index = 0; index < count; ++index) {
		data.lights[index] = data.sceneLights[index];
		data.lights[index].color = data.sceneLights[index].color * exposure;
	}
}

// Slots: 0 white, 1-6 maps, 7-12 environment, 13 DFG, 14-15 area, 16-19 cascades, spot shadows; cubes: point shadows.
static void bindMeshTextures(InternalData& ioData, const std::span<const shared<gpu::Texture2D>> iTextures,
							 const Material* iMaterial) {
	auto& slots = ioData.textureSlots;
	std::ranges::fill(slots, ioData.whiteTexture);
	if (iMaterial != nullptr) {
		for (size_t index = 0; index < g_materialMapCount; ++index) {
			if (const auto& texture = iMaterial->getTexture(static_cast<MaterialMap>(index)); texture)
				slots[1 + index] = texture;
		}
		if (const auto& program = iMaterial->getProgram(); program && program->readsScene) {
			slots[g_materialMapCount] = ioData.sceneColor ? ioData.sceneColor : ioData.whiteTexture;
			slots[g_materialMapCount - 1] = ioData.sceneDepth ? ioData.sceneDepth : ioData.whiteTexture;
		}
	} else {
		size_t count = 1;
		for (const auto& texture: iTextures) {
			if (texture && count < g_materialSlotEnd)
				slots[count++] = texture;
		}
	}
	if (ioData.shadowPass) {
		ioData.device->bindTextures(std::span{slots}.first(g_materialSlotEnd),
									std::span<const shared<gpu::TextureCube>>{});
		return;
	}
	if (ioData.dfgTexture)
		slots[g_dfgSlot] = ioData.dfgTexture;
	if (ioData.ltcTexture)
		slots[g_ltcSlot] = ioData.ltcTexture;
	if (ioData.clippedSphereTexture)
		slots[g_clippedSphereSlot] = ioData.clippedSphereTexture;
	for (uint32_t level = 0; level < ioData.environment.levelCount; ++level) {
		if (const auto& texture = ioData.environment.levels[level]; texture)
			slots[g_environmentSlot + level] = texture;
	}
	for (size_t index = 0; index < ioData.shadowMaps.size(); ++index) {
		if (const auto& map = ioData.shadowMaps[index]; map)
			slots[Renderer3D::g_shadowMapSlot + index] = map;
	}
	auto& cubes = ioData.cubeSlots;
	std::ranges::fill(cubes, nullptr);
	const auto& local = ioData.localShadows;
	for (size_t index = 0; index < local.spots.size(); ++index)
		slots[Renderer3D::g_spotShadowSlot + index] = local.spots[index].map;
	for (size_t index = 0; index < local.points.size(); ++index) cubes[index] = local.points[index].cube;
	const uint32_t probeSlot = ioData.cubeSlotCount / 2;
	for (size_t index = 0; index < ioData.probes.size(); ++index) cubes[probeSlot + index] = ioData.probes[index].cube;
	ioData.device->bindTextures(std::span{slots}.first(ioData.textureSlotCount),
								std::span{cubes}.first(ioData.cubeSlotCount));
}

static void setMaterial(InternalData& ioData, const Material* iMaterial, const bool iHasBaseTexture,
						const bool iBlended, const std::span<const math::vec4> iProgramValues = {}) {
	static const Material s_default;
	const Material& material = iMaterial != nullptr ? *iMaterial : s_default;
	const auto& p = material.getParameters();
	auto& ubo = ioData.material;
	ubo.baseColor = p.baseColor;
	ubo.emissive = math::vec4{p.emissive.x(), p.emissive.y(), p.emissive.z(), p.alphaCutoff};
	// The placeholder of a map still loading is white: the whole surface would glow until it is there.
	if (const auto& glow = material.getTexture(MaterialMap::Emissive);
		glow && glow->getLoadState() == gpu::LoadState::Pending)
		ubo.emissive = math::vec4{0.f, 0.f, 0.f, p.alphaCutoff};
	ubo.factors = math::vec4{p.metallic, p.roughness, p.normalScale, p.occlusionStrength};
	ubo.layers = math::vec4{p.clearcoat, p.clearcoatRoughness, p.anisotropy, p.anisotropyRotation};
	ubo.sheen = math::vec4{p.sheenColor.x(), p.sheenColor.y(), p.sheenColor.z(), p.sheenRoughness};
	int32_t mask = 0;
	for (size_t index = 0; index < g_materialMapCount; ++index) {
		if (material.getTexture(static_cast<MaterialMap>(index)))
			mask |= 1 << index;
	}
	// Without a material the first texture of the draw is the base colour (voxel atlases pick theirs per vertex).
	if (iMaterial == nullptr && iHasBaseTexture)
		mask |= 1;
	const auto alphaMode = iMaterial == nullptr && iBlended ? AlphaMode::Blend : p.alphaMode;
	ubo.model = {static_cast<int32_t>(p.shadingModel), static_cast<int32_t>(alphaMode), mask,
				 static_cast<int32_t>(std::max(p.toonBands, 1u))};
	ubo.toon = math::vec4{p.toonRim, std::max(p.emissiveLuminance, 0.f), std::max(p.ior, 1.f),
						  std::max(p.clearcoatIor, 1.f)};
	ubo.channels = {static_cast<int32_t>(p.metallicChannel), static_cast<int32_t>(p.roughnessChannel),
					static_cast<int32_t>(p.occlusionChannel), static_cast<int32_t>(p.normalConvention)};
	ubo.graph = {};
	std::ranges::copy(material.getGraphUniforms(), ubo.graph.begin());
	std::copy_n(iProgramValues.begin(), std::min(iProgramValues.size(), ubo.graph.size()), ubo.graph.begin());
	ioData.materialUniformBuffer->setData(&ubo, sizeof(MaterialUbo), 0);
}

static auto buildMaterialShader([[maybe_unused]] InternalData& ioData, [[maybe_unused]] const std::string& iName,
								[[maybe_unused]] const std::string& iBaseShader,
								[[maybe_unused]] const MaterialProgram& iProgram) -> shared<gpu::Shader> {
#if OWL_WITH_RENDER
	const auto file = Renderer::TextureLibrary::find(std::format("shaders/{}/{}.slang", k_ShaderFolder, iBaseShader));
	if (!file.has_value()) {
		OWL_CORE_WARN("Renderer3D: Shader '{}' not found for a material graph.", iBaseShader)
		return nullptr;
	}
	const auto source = insertMaterialProgram(utils::readShaderSource(*file), iProgram);
	if (!source.has_value())
		return nullptr;
	const auto api = ioData.device->getApi();
	// WebGPU reads the WGSL of the variant that the export baked.
	if (api != gpu::RenderAPI::Type::Null && api != gpu::RenderAPI::Type::WebGpu &&
		!utils::loadOrCompileSpirv(*source, iName, k_ShaderFolder,
								   api == gpu::RenderAPI::Type::Vulkan ? utils::g_VulkanTarget
																	   : utils::ShaderTarget::OpenGl,
								   {gpu::ShaderType::Vertex, gpu::ShaderType::Fragment})
				 .has_value()) {
		OWL_CORE_ERROR("Renderer3D: The material graph shader '{}' does not compile, the parameters draw instead.",
					   iName)
		return nullptr;
	}
	OWL_CORE_DEBUG("Renderer3D: Material graph shader '{}' built.", iName)
	return gpu::Shader::createFromSource(*ioData.device, iName, k_ShaderFolder, *source);
#else
	return nullptr;
#endif
}

// The variant of a mesh shader drawing a graph material, null for a parameter material or another shader.
static auto getMaterialShader(InternalData& ioData, const Material* iMaterial, const std::string& iBaseShader,
							  const MaterialProgram* iProgram) -> shared<gpu::Shader> {
	// A block of the engine is not among the variants a Web export bakes.
	if (iProgram != nullptr && ioData.device->getApi() == gpu::RenderAPI::Type::WebGpu)
		return nullptr;
	if (iProgram == nullptr && iMaterial != nullptr && iMaterial->getProgram())
		iProgram = iMaterial->getProgram().get();
	if (iProgram == nullptr || std::ranges::find(g_materialGraphShaders, iBaseShader) == g_materialGraphShaders.end())
		return nullptr;
	const auto& program = *iProgram;
	const auto name = getMaterialShaderName(iBaseShader, program);
	if (const auto found = ioData.materialShaders.find(name); found != ioData.materialShaders.end())
		return found->second;
	return ioData.materialShaders[name] = buildMaterialShader(ioData, name, iBaseShader, program);
}

// Draws a mesh with the shader variant of its material for the length of a scope.
class ScopedMaterialShader final {
public:
	ScopedMaterialShader(const ScopedMaterialShader&) = delete;
	ScopedMaterialShader(ScopedMaterialShader&&) = delete;
	auto operator=(const ScopedMaterialShader&) -> ScopedMaterialShader& = delete;
	auto operator=(ScopedMaterialShader&&) -> ScopedMaterialShader& = delete;

	ScopedMaterialShader(InternalData& ioData, const Renderer3D::MeshHandle& iMesh, const Material* iMaterial,
						 const MaterialProgram* iProgram = nullptr)
		: m_mesh{iMesh} {
		if (const auto shader = getMaterialShader(ioData, iMaterial, iMesh->getShaderName(), iProgram); shader) {
			m_mesh->setShaderVariant(shader);
			m_active = true;
		}
	}

	~ScopedMaterialShader() {
		if (m_active)
			m_mesh->setShaderVariant(nullptr);
	}

private:
	const Renderer3D::MeshHandle& m_mesh;
	bool m_active = false;
};

static void setDrawParams(InternalData& ioData, const math::mat4& iModel, const MeshDrawParams& iParams,
						  const bool iHasBaseTexture, const int32_t iVisibleBase = -1) {
	ioData.scene.ids[3] = iVisibleBase;
	ioData.scene.model = iModel;
	ioData.scene.tint = iParams.tint;
	ioData.scene.ids[0] = iParams.entityId;
	ioData.scene.ids[2] = ioData.shadowPass ? 1 : 0;
	ioData.scene.flags[0] = iParams.flatDepth ? 1 : 0;
	ioData.scene.flags[1] = static_cast<int32_t>(iParams.partLook);
	ioData.scene.receiver = iParams.starReceiver;
	ioData.lightBuffer->bind();
	ioData.scene.ids[1] = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;
	ioData.sceneUniformBuffer->setData(&ioData.scene, sizeof(SceneUbo), 0);
	setMaterial(ioData, iParams.material, iHasBaseTexture, iParams.blended, iParams.programValues);
}
}// namespace detail_renderer3d

static_assert(sizeof(Mesh3DVertex) == 56, "Mesh3DVertex must stay tightly packed for direct VBO upload.");
static_assert(sizeof(SkinnedMesh3DVertex) == 88, "SkinnedMesh3DVertex must match the skinned3d vertex input.");
static_assert(sizeof(MeshInstance) == 96, "MeshInstance must match the std430 layout of MeshInstance in mesh3d.");

struct Renderer3D::Data : InternalData {};

Renderer3D::Renderer3D(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

Renderer3D::~Renderer3D() = default;

void Renderer3D::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("Renderer3D: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	const auto budget = getLocalShadowBudget(m_renderer.getDevice());
	mp_data->textureSlotCount = g_spotShadowSlot + budget.spot;
	mp_data->cubeSlotCount = 2 * budget.point;
	mp_data->lightShadowEntries.fill(-1.f);
	refreshLighting(*mp_data);

	const std::array<gpu::BindingDecl, 10> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = mp_data->textureSlotCount,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 2,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 3,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 4,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 5,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = 6,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = k_CubeBinding,
							 .type = gpu::BindingType::CombinedImageSamplerCube,
							 .count = mp_data->cubeSlotCount,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = g_partLookBinding,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = g_partBendBinding,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), k_RendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	mp_data->whiteTexture = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	uint32_t whiteData = 0xffffffff;
	mp_data->whiteTexture->setData(&whiteData, sizeof(uint32_t));

	mp_data->sceneUniformBuffer =
			gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(SceneUbo), 0, k_RendererKey);
	mp_data->sceneUniformBuffer->bind();
	mp_data->lightingUniformBuffer =
			gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(LightingUbo), 3, k_RendererKey);
	mp_data->lightingUniformBuffer->bind();
	mp_data->materialUniformBuffer =
			gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(MaterialUbo), 4, k_RendererKey);
	mp_data->materialUniformBuffer->bind();
	{
		const auto table = computeDfgTable(g_dfgSize, 128);
		std::vector<float> pixels;
		pixels.reserve(table.size() * 4);
		for (const auto& value: table) pixels.insert(pixels.end(), {value.x(), value.y(), value.z(), 1.f});
		mp_data->dfgTexture = gpu::Texture2D::create(
				m_renderer.getDevice(),
				gpu::Texture2D::Specification{.size = {g_dfgSize, g_dfgSize}, .format = gpu::ImageFormat::Rgba32F});
		mp_data->dfgTexture->setData(pixels.data(), static_cast<uint32_t>(pixels.size() * sizeof(float)));
	}
	{
		const auto ltc = getLtcTable();
		std::vector<float> pixels;
		pixels.reserve(ltc.size() * 4);
		for (const auto& texel: ltc) pixels.insert(pixels.end(), {texel.x(), texel.y(), texel.z(), texel.w()});
		const gpu::Texture2D::Specification spec{.size = {g_ltcTableSize, g_ltcTableSize},
												 .format = gpu::ImageFormat::Rgba32F};
		mp_data->ltcTexture = gpu::Texture2D::create(m_renderer.getDevice(), spec);
		mp_data->ltcTexture->setData(pixels.data(), static_cast<uint32_t>(pixels.size() * sizeof(float)));
		pixels.clear();
		for (const float value: computeClippedSphereTable(g_ltcTableSize))
			pixels.insert(pixels.end(), {value, 0.f, 0.f, 1.f});
		mp_data->clippedSphereTexture = gpu::Texture2D::create(m_renderer.getDevice(), spec);
		mp_data->clippedSphereTexture->setData(pixels.data(), static_cast<uint32_t>(pixels.size() * sizeof(float)));
	}
	setIrradiance(*mp_data, SphericalHarmonics::constant({mp_data->scene.ambient.x(), mp_data->scene.ambient.y(),
														  mp_data->scene.ambient.z()}));
	{
		std::vector<uint32_t> quad{0, 1, 2, 2, 3, 0};
		mp_data->skyMesh = gpu::DrawData::create(m_renderer.getDevice());
		mp_data->skyMesh->init({{"i_Position", gpu::ShaderDataType::Float3}}, k_ShaderFolder, quad, "sky",
							   {.blendMode = gpu::BlendMode::Opaque, .depthTest = false, .depthWrite = false});
		constexpr std::array<float, 12> corners{-1.f, -1.f, 0.f, 1.f, -1.f, 0.f, 1.f, 1.f, 0.f, -1.f, 1.f, 0.f};
		mp_data->skyMesh->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	}
	mp_data->lightBuffer =
			gpu::StorageBuffer::create(m_renderer.getDevice(), g_maxLights * sizeof(GpuLight), 2, k_RendererKey);
	mp_data->lightBuffer->setData(mp_data->lights.data(), static_cast<uint32_t>(sizeof(GpuLight)), 0);
}

void Renderer3D::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("Renderer3D: Already shut down.")
		return;
	}
	mp_data->sceneUniformBuffer.reset();
	mp_data->lightingUniformBuffer.reset();
	mp_data->materialUniformBuffer.reset();
	mp_data->dfgTexture.reset();
	mp_data->ltcTexture.reset();
	mp_data->clippedSphereTexture.reset();
	mp_data->skyMesh.reset();
	mp_data->environment = {};
	mp_data->lightBuffer.reset();
	mp_data->shadowMaps = {};
	mp_data->localShadows = {};
	mp_data->textureSlots = {};
	mp_data->cubeSlots = {};
	mp_data->probes.clear();
	mp_data->whiteTexture.reset();
	mp_data.reset();
	gpu::RendererDescriptors::release(k_RendererKey);
}

auto Renderer3D::isReady() -> bool { return mp_data != nullptr; }

void Renderer3D::setTime(const float iSeconds) {
	if (mp_data)
		mp_data->material.graphTime = math::vec4{iSeconds, 0.f, 0.f, 0.f};
}

auto Renderer3D::getMaterialShaderCount() -> size_t { return mp_data ? mp_data->materialShaders.size() : 0; }

void Renderer3D::beginScene(const Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	gpu::beginRenderPass(m_renderer.getDevice());
	auto& data = *mp_data;
	const auto& device = m_renderer.getDevice();
	data.viewProjection = toDeviceClipSpace(device, iCamera, iCamera.getViewProjection());
	const math::vec4 eye = inverse(iCamera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 origin{eye.x(), eye.y(), eye.z()};
	// A cube face keeps the OpenGL clip space: on a flipping device, it winds faces backwards.
	const bool mirrored = iCamera.isCubeFace() && getClipSpace(device) == ClipSpace::Vulkan;
	data.scene.origin = math::vec4{origin.x(), origin.y(), origin.z(), mirrored ? -1.f : 1.f};
	data.scene.viewProjection =
			toDeviceClipSpace(device, iCamera, iCamera.getProjection() * cameraRelativeView(iCamera.getView()));
	if (data.shadowPass)
		return;
	// Only the small offset between the two eyes enters a matrix: a far-away scene keeps precise shadows.
	for (size_t index = 0; index < data.cascades.size(); ++index)
		data.lighting.cascades[index] =
				toDeviceClipSpace(device, data.cascades[index] * math::translate(math::identity<float, 4>(),
																				 origin - data.cascadeOrigins[index]));
	const auto& row = data.worldViewDepthRow;
	data.lighting.viewDepthRow = math::vec4{
			row.x(), row.y(), row.z(), row.w() + row.x() * origin.x() + row.y() * origin.y() + row.z() * origin.z()};
	for (size_t index = 0; index < data.localShadows.spots.size(); ++index) {
		const auto& spot = data.localShadows.spots[index];
		data.lighting.localShadows[index].viewProjection =
				toDeviceClipSpace(device, spot.relativeViewProjection *
												  math::translate(math::identity<float, 4>(), origin - spot.origin));
	}
	for (size_t index = 0; index < data.probes.size(); ++index) {
		const auto& position = data.probes[index].position;
		auto& center = data.lighting.probes[index].center;
		center =
				math::vec4{position.x() - origin.x(), position.y() - origin.y(), position.z() - origin.z(), center.w()};
	}
	const auto lightCount = static_cast<size_t>(std::max(data.lighting.counts[0], 0));
	for (size_t index = 0; index < lightCount; ++index) {
		const auto& world = data.sceneLights[index].positionRange;
		data.lights[index].positionRange =
				math::vec4{world.x() - origin.x(), world.y() - origin.y(), world.z() - origin.z(), world.w()};
		data.lights[index].spotCosines.z() = data.lightShadowEntries[index];
	}
	data.lighting.air = {};
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	data.lightingUniformBuffer->setData(&data.lighting, sizeof(LightingUbo), 0);
	const auto uploadCount = static_cast<uint32_t>(std::max<size_t>(lightCount, 1));
	data.lightBuffer->setData(data.lights.data(), uploadCount * static_cast<uint32_t>(sizeof(GpuLight)), 0);
}

void Renderer3D::endScene() {}

void Renderer3D::setLighting(const math::vec3& iSunDirection, const float iSunIlluminance, const math::vec3& iAmbient) {
	mp_data->scene.sunDirection = math::vec4{iSunDirection.x(), iSunDirection.y(), iSunDirection.z(), 0.f};
	mp_data->layerSunIlluminance = std::max(iSunIlluminance, 0.f);
	mp_data->layerAmbient = iAmbient;
	refreshLighting(*mp_data);
}

void Renderer3D::setLayerSun(const bool iEnabled) {
	if (!mp_data)
		return;
	mp_data->layerSun = iEnabled;
	refreshLighting(*mp_data);
}

auto Renderer3D::isLayerSunEnabled() -> bool { return !mp_data || mp_data->layerSun; }

void Renderer3D::setEditorAmbient(const math::vec3& iRadiance) {
	if (!mp_data)
		return;
	mp_data->editorAmbient = iRadiance;
	refreshLighting(*mp_data);
}

void Renderer3D::setExposure(const float iExposure) {
	if (!mp_data)
		return;
	mp_data->exposure = std::max(iExposure, 0.f);
	refreshLighting(*mp_data);
}

auto Renderer3D::getExposure() -> float { return mp_data ? mp_data->exposure : exposureOf(g_defaultEv100); }

auto Renderer3D::getSurfaceLight(const math::vec3& iNormal) -> math::vec3 {
	if (!mp_data)
		return math::vec3{1.f, 1.f, 1.f};
	const auto& data = *mp_data;
	const auto& environment = data.environment;
	math::vec3 total{0.f, 0.f, 0.f};
	if (environment.levelCount > 0) {
		total = environment.irradiance.evaluate(iNormal) * std::max(environment.intensity, 0.f);
	} else {
		total = environment.ambient ? *environment.ambient * std::max(environment.intensity, 0.f) : data.layerAmbient;
	}
	const auto lambert = [&iNormal](const math::vec3& iTravel) -> float {
		const float length = iTravel.norm();
		return length > 0.f ? std::max(-(iNormal * iTravel) / length, 0.f) / std::numbers::pi_v<float> : 0.f;
	};
	const auto count = static_cast<size_t>(data.lighting.counts[0]);
	for (size_t index = 0; index < count; ++index) {
		const auto& light = data.sceneLights[index];
		if (static_cast<int>(light.directionType.w()) != 0)
			continue;
		const math::vec3 travel{light.directionType.x(), light.directionType.y(), light.directionType.z()};
		total += math::vec3{light.color.x(), light.color.y(), light.color.z()} * lambert(travel);
	}
	if (data.layerSun) {
		const math::vec3 travel{data.scene.sunDirection.x(), data.scene.sunDirection.y(), data.scene.sunDirection.z()};
		total += math::vec3{1.f, 1.f, 1.f} * (data.layerSunIlluminance * lambert(travel));
	}
	return total * data.exposure;
}

auto Renderer3D::getMediumLight() -> MediumLight {
	MediumLight result;
	if (!mp_data)
		return result;
	const auto& data = *mp_data;
	const auto& environment = data.environment;
	if (environment.levelCount > 0) {
		math::vec3 sum{0.f, 0.f, 0.f};
		for (const auto& axis: {math::vec3{1.f, 0.f, 0.f}, math::vec3{-1.f, 0.f, 0.f}, math::vec3{0.f, 1.f, 0.f},
								math::vec3{0.f, -1.f, 0.f}, math::vec3{0.f, 0.f, 1.f}, math::vec3{0.f, 0.f, -1.f}})
			sum += environment.irradiance.evaluate(axis);
		result.ambient = sum * (std::max(environment.intensity, 0.f) / 6.f);
	} else {
		result.ambient =
				environment.ambient ? *environment.ambient * std::max(environment.intensity, 0.f) : data.layerAmbient;
	}
	result.ambient *= data.exposure;
	const auto count = static_cast<int32_t>(data.lighting.counts[0]);
	int32_t chosen = data.lighting.counts[2] >= 0 && data.lighting.counts[2] < count ? data.lighting.counts[2] : -1;
	for (int32_t index = 0; chosen < 0 && index < count; ++index) {
		if (const int type = static_cast<int>(data.sceneLights[static_cast<size_t>(index)].directionType.w());
			type == 0 || type == 6)
			chosen = index;
	}
	if (chosen >= 0) {
		const auto& light = data.sceneLights[static_cast<size_t>(chosen)];
		// A star holds its illuminance at the eye, the share of it the eye sees past the eclipses apart.
		const float seen = static_cast<int>(light.directionType.w()) == 6 ? light.area.y() : 1.f;
		result.sunTravel = math::vec3{light.directionType.x(), light.directionType.y(), light.directionType.z()};
		result.sun = math::vec3{light.color.x(), light.color.y(), light.color.z()} * (data.exposure * seen);
	} else if (data.layerSun) {
		result.sunTravel =
				math::vec3{data.scene.sunDirection.x(), data.scene.sunDirection.y(), data.scene.sunDirection.z()};
		result.sun = math::vec3{1.f, 1.f, 1.f} * (data.layerSunIlluminance * data.exposure);
	}
	if (const float length = result.sunTravel.norm(); length > 0.f)
		result.sunTravel /= length;
	else
		result.sunTravel = math::vec3{0.f, -1.f, 0.f};
	return result;
}

auto Renderer3D::exposureOf(const float iEv100) -> float { return 1.f / (1.2f * std::exp2(iEv100)); }

void Renderer3D::drawSky() {
	if (!mp_data || mp_data->environment.levelCount == 0 || !mp_data->skyMesh)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->lightingUniformBuffer->setData(&mp_data->lighting, sizeof(LightingUbo), 0);
	drawMesh(mp_data->skyMesh, inverse(mp_data->scene.viewProjection), {}, {});
}

void Renderer3D::setSceneTextures(const shared<gpu::Texture2D>& iColor, const shared<gpu::Texture2D>& iDepth) {
	if (!mp_data)
		return;
	mp_data->sceneColor = iColor;
	mp_data->sceneDepth = iDepth;
}

void Renderer3D::setEnvironment(const EnvironmentLighting& iEnvironment) {
	if (!mp_data)
		return;
	mp_data->environment = iEnvironment;
	mp_data->environment.levelCount = std::min<uint32_t>(iEnvironment.levelCount, 6);
	refreshLighting(*mp_data);
}

void Renderer3D::setSceneLights(const std::span<const GpuLight> iLights) {
	if (!mp_data)
		return;
	const auto count = std::min(iLights.size(), static_cast<size_t>(g_maxLights));
	std::copy_n(iLights.begin(), count, mp_data->sceneLights.begin());
	mp_data->lighting.counts[0] = static_cast<int32_t>(count);
	refreshLighting(*mp_data);
}

void Renderer3D::setShadow(const ShadowSettings& iShadow) {
	if (!mp_data)
		return;
	auto& lighting = mp_data->lighting;
	const uint32_t count = std::min(iShadow.cascadeCount, static_cast<uint32_t>(lighting.cascades.size()));
	lighting.counts[1] = static_cast<int32_t>(count);
	lighting.counts[2] = count > 0 ? iShadow.lightIndex : -1;
	lighting.splitDepths = iShadow.splitDepths;
	lighting.texelWorldSizes = iShadow.texelWorldSizes;
	mp_data->worldViewDepthRow = iShadow.viewDepthRow;
	lighting.shadowParams = {iShadow.bias, static_cast<float>(iShadow.resolution), iShadow.tanAngularRadius, 0.f};
	lighting.cascadeDepths = iShadow.depthRanges;
	mp_data->cascades = iShadow.relativeViewProjections;
	mp_data->cascadeOrigins = iShadow.origins;
	mp_data->shadowMaps = iShadow.maps;
}

void Renderer3D::setLocalShadows(const LocalShadowSettings& iShadows) {
	if (!mp_data)
		return;
	auto& data = *mp_data;
	if (iShadows.spots.empty() && iShadows.points.empty() && data.localShadows.spots.empty() &&
		data.localShadows.points.empty())
		return;
	const auto budget = getLocalShadowBudget(m_renderer.getDevice());
	auto& local = data.localShadows;
	local.spots.assign(iShadows.spots.begin(), iShadows.spots.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(
																				iShadows.spots.size(), budget.spot)));
	local.points.assign(iShadows.points.begin(),
						iShadows.points.begin() +
								static_cast<std::ptrdiff_t>(std::min<size_t>(iShadows.points.size(), budget.point)));
	data.lightShadowEntries.fill(-1.f);
	data.lighting.localShadows = {};
	uint32_t entry = 0;
	for (size_t index = 0; index < local.spots.size(); ++index, ++entry) {
		const auto& spot = local.spots[index];
		auto& shadow = data.lighting.localShadows[entry];
		shadow.params = math::vec4{static_cast<float>(g_spotShadowSlot + index), static_cast<float>(spot.resolution),
								   spot.bias, 2.f};
		shadow.depth = math::vec4{0.f, 0.f, spot.tanHalfAngle, 0.f};
		if (spot.lightIndex < g_maxLights)
			data.lightShadowEntries[spot.lightIndex] = static_cast<float>(entry);
	}
	for (size_t index = 0; index < local.points.size(); ++index, ++entry) {
		const auto& point = local.points[index];
		auto& shadow = data.lighting.localShadows[entry];
		shadow.params = math::vec4{static_cast<float>(index), static_cast<float>(point.resolution), point.bias, 1.f};
		shadow.depth = math::vec4{point.depth.x(), point.depth.y(), 1.f, std::max(point.lightSize, 0.f)};
		if (point.lightIndex < g_maxLights)
			data.lightShadowEntries[point.lightIndex] = static_cast<float>(entry);
	}
}

void Renderer3D::setReflectionProbes(const std::span<const ReflectionProbeData> iProbes) {
	if (!mp_data || (iProbes.empty() && mp_data->probes.empty()))
		return;
	auto& probes = mp_data->probes;
	probes.clear();
	for (const auto& probe: iProbes) {
		if (probes.size() >= getLocalShadowBudget(m_renderer.getDevice()).point)
			break;
		if (probe.cube)
			probes.push_back(probe);
	}
	refreshLighting(*mp_data);
}

void Renderer3D::setAirVeil(const AirVeil& iVeil) {
	// WebGPU draws the ground without its surface block, so without air: a veil would set the meshes apart from it.
	if (!mp_data || mp_data->shadowPass || m_renderer.getDevice().getApi() == gpu::RenderAPI::Type::WebGpu)
		return;
	const float length = iVeil.toSun.norm();
	const math::vec3 toSun = length > 0.f ? iVeil.toSun * (1.f / length) : math::vec3{0.f, 1.f, 0.f};
	const math::vec3 sunlight = iVeil.sunlight * mp_data->exposure;
	mp_data->lighting.air = {
			.centre = {iVeil.centre.x(), iVeil.centre.y(), iVeil.centre.z(), iVeil.shellAfter ? 2.f : 1.f},
			.shape = iVeil.shape,
			.scattering = iVeil.scattering,
			.toSun = {toSun.x(), toSun.y(), toSun.z(), 0.f},
			.sunlight = {sunlight.x(), sunlight.y(), sunlight.z(), 0.f}};
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->lightingUniformBuffer->setData(&mp_data->lighting, sizeof(LightingUbo), 0);
}

auto Renderer3D::getLocalShadowEntry(const uint32_t iLightIndex) -> int32_t {
	if (!mp_data || iLightIndex >= g_maxLights)
		return -1;
	return static_cast<int32_t>(mp_data->lightShadowEntries[iLightIndex]);
}

void Renderer3D::setShadowPass(const bool iShadowPass) {
	if (mp_data)
		mp_data->shadowPass = iShadowPass;
}

auto Renderer3D::isShadowPass() -> bool { return mp_data && mp_data->shadowPass; }

void Renderer3D::setBlendedDepth(const bool iBlendedDepth) {
	if (mp_data)
		mp_data->blendedDepth = iBlendedDepth;
}

auto Renderer3D::isBlendedDepth() -> bool { return mp_data && mp_data->blendedDepth; }

void Renderer3D::setBlendedDepthOnly(const bool iOnly) {
	if (mp_data)
		mp_data->blendedDepthOnly = iOnly;
}

auto Renderer3D::isBlendedDepthOnly() -> bool { return mp_data && mp_data->blendedDepthOnly; }

auto Renderer3D::getEyePosition() -> math::vec3 {
	if (!mp_data)
		return {0.f, 0.f, 0.f};
	const auto& origin = mp_data->scene.origin;
	return {origin.x(), origin.y(), origin.z()};
}

auto Renderer3D::getViewProjection() -> math::mat4 {
	return mp_data ? mp_data->viewProjection : math::identity<float, 4>();
}

auto Renderer3D::getWhiteTexture() -> shared<gpu::Texture2D> { return mp_data ? mp_data->whiteTexture : nullptr; }

auto Renderer3D::createMesh(std::span<const Mesh3DVertex> iVertices, std::span<const uint32_t> iIndices,
							const std::string& iShaderName, const gpu::PipelineState& iState) -> MeshHandle {
	auto draw = gpu::DrawData::create(m_renderer.getDevice());
	std::vector<uint32_t> indices{iIndices.begin(), iIndices.end()};
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	draw->init({{"i_Position", gpu::ShaderDataType::Float3},
				{"i_Normal", gpu::ShaderDataType::Float3},
				{"i_Uv", gpu::ShaderDataType::Float2},
				{"i_TexIndex", gpu::ShaderDataType::Int},
				{"i_TileRect", gpu::ShaderDataType::Float4},
				{"i_Ao", gpu::ShaderDataType::Float}},
			   k_ShaderFolder, indices, iShaderName, iState);
	draw->setVertexData(iVertices.data(), static_cast<uint32_t>(iVertices.size() * sizeof(Mesh3DVertex)));
	return draw;
}

auto Renderer3D::updateMesh(const MeshHandle& iMesh, const std::span<const Mesh3DVertex> iVertices,
							const std::span<const uint32_t> iIndices) -> bool {
	if (!iMesh) {
		OWL_CORE_WARN("Renderer3D: Update of a null mesh.")
		return false;
	}
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	return iMesh->setGeometry(iVertices.data(), static_cast<uint32_t>(iVertices.size() * sizeof(Mesh3DVertex)),
							  iIndices);
}

auto Renderer3D::createVoxelMesh(std::span<const VoxelMeshVertex> iVertices, std::span<const uint32_t> iIndices,
								 const gpu::PipelineState& iState) -> MeshHandle {
	auto draw = gpu::DrawData::create(m_renderer.getDevice());
	std::vector<uint32_t> indices{iIndices.begin(), iIndices.end()};
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	draw->init({{"i_Position", gpu::ShaderDataType::Float3},
				{"i_Packed", gpu::ShaderDataType::Int},
				{"i_Surface", gpu::ShaderDataType::Int},
				{"i_TileRect", gpu::ShaderDataType::Int2}},
			   k_ShaderFolder, indices, "voxel", iState);
	draw->setVertexData(iVertices.data(), static_cast<uint32_t>(iVertices.size() * sizeof(VoxelMeshVertex)));
	return draw;
}

auto Renderer3D::createSkinnedMesh(std::span<const SkinnedMesh3DVertex> iVertices, std::span<const uint32_t> iIndices,
								   const gpu::PipelineState& iState) -> MeshHandle {
	auto draw = gpu::DrawData::create(m_renderer.getDevice());
	std::vector<uint32_t> indices{iIndices.begin(), iIndices.end()};
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	draw->init({{"i_Position", gpu::ShaderDataType::Float3},
				{"i_Normal", gpu::ShaderDataType::Float3},
				{"i_Uv", gpu::ShaderDataType::Float2},
				{"i_TexIndex", gpu::ShaderDataType::Int},
				{"i_TileRect", gpu::ShaderDataType::Float4},
				{"i_Ao", gpu::ShaderDataType::Float},
				{"i_Joints", gpu::ShaderDataType::Int4},
				{"i_Weights", gpu::ShaderDataType::Float4}},
			   k_ShaderFolder, indices, "skinned3d", iState);
	draw->setVertexData(iVertices.data(), static_cast<uint32_t>(iVertices.size() * sizeof(SkinnedMesh3DVertex)));
	return draw;
}

void Renderer3D::drawSkinnedMesh(const MeshHandle& iMesh, const math::mat4& iModel,
								 const shared<gpu::StorageBuffer>& iSkin, const uint32_t iFirstMatrix,
								 const std::span<const shared<gpu::Texture2D>> iTextures,
								 const MeshDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	if (!iMesh || iMesh->getIndexCount() == 0 || !iSkin)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	setDrawParams(*mp_data, iModel, iParams, !iTextures.empty() && iTextures.front(),
				  static_cast<int32_t>(iFirstMatrix));
	iSkin->bind(g_skinBinding);
	bindMeshTextures(*mp_data, iTextures, iParams.material);
	const ScopedMaterialShader variant{*mp_data, iMesh, iParams.material};
	m_renderer.getDevice().drawData(iMesh, iMesh->getIndexCount());
}

void Renderer3D::drawMesh(const MeshHandle& iMesh, const math::mat4& iModel,
						  std::span<const shared<gpu::Texture2D>> iTextures, const MeshDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	if (!iMesh || iMesh->getIndexCount() == 0)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	setDrawParams(*mp_data, iModel, iParams, !iTextures.empty() && iTextures.front());
	bindMeshTextures(*mp_data, iTextures, iParams.material);
	const ScopedMaterialShader variant{*mp_data, iMesh, iParams.material, iParams.program};
	m_renderer.getDevice().drawData(iMesh, iMesh->getIndexCount());
}

void Renderer3D::drawMeshes(std::span<const MeshHandle> iMeshes, const math::mat4& iModel,
							std::span<const shared<gpu::Texture2D>> iTextures, const MeshDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	if (iMeshes.empty())
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};

	setDrawParams(*mp_data, iModel, iParams, !iTextures.empty() && iTextures.front());
	bindMeshTextures(*mp_data, iTextures, iParams.material);
	for (const auto& mesh: iMeshes) {
		if (!mesh || mesh->getIndexCount() == 0)
			continue;
		const ScopedMaterialShader variant{*mp_data, mesh, iParams.material};
		m_renderer.getDevice().drawData(mesh, mesh->getIndexCount());
	}
}

inline namespace detail_renderer3d {
static void bindInstances(InternalData& ioData, const MeshInstanceBuffers& iBuffers,
						  const std::span<const shared<gpu::Texture2D>> iTextures, const MeshDrawParams& iParams) {
	MeshDrawParams params = iParams;
	params.tint = math::vec4{1.f, 1.f, 1.f, 1.f};
	params.entityId = -1;
	setDrawParams(ioData, math::identity<float, 4>(), params, !iTextures.empty() && iTextures.front(),
				  static_cast<int32_t>(iBuffers.visibleBase));
	iBuffers.instances->bind(g_instanceBinding);
	iBuffers.visible->bind(g_visibleBinding);
	if (iBuffers.partLooks != nullptr)
		iBuffers.partLooks->bind(Renderer3D::g_partLookBinding);
	if (iBuffers.partBends != nullptr)
		iBuffers.partBends->bind(Renderer3D::g_partBendBinding);
	bindMeshTextures(ioData, iTextures, iParams.material);
}
}// namespace detail_renderer3d

void Renderer3D::drawMeshInstanced(const MeshHandle& iMesh, const MeshInstanceBuffers& iBuffers,
								   const uint32_t iInstanceCount,
								   const std::span<const shared<gpu::Texture2D>> iTextures,
								   const MeshDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	if (!iMesh || iMesh->getIndexCount() == 0 || iInstanceCount == 0 || !iBuffers.instances || !iBuffers.visible)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	bindInstances(*mp_data, iBuffers, iTextures, iParams);
	const ScopedMaterialShader variant{*mp_data, iMesh, iParams.material, iParams.program};
	m_renderer.getDevice().drawDataInstanced(iMesh, iMesh->getIndexCount(), iInstanceCount);
}

void Renderer3D::drawMeshIndirect(const MeshHandle& iMesh, const MeshInstanceBuffers& iBuffers,
								  const shared<gpu::StorageBuffer>& iCommands, const uint32_t iCommandIndex,
								  const std::span<const shared<gpu::Texture2D>> iTextures,
								  const MeshDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	if (!iMesh || iMesh->getIndexCount() == 0 || !iCommands || !iBuffers.instances || !iBuffers.visible)
		return;
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	bindInstances(*mp_data, iBuffers, iTextures, iParams);
	const ScopedMaterialShader variant{*mp_data, iMesh, iParams.material};
	m_renderer.getDevice().drawIndexedIndirectAt(iMesh, iCommands, iCommandIndex);
}

}// namespace owl::renderer
