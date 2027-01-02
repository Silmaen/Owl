/**
 * @file SceneRenderer.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/render/SceneRenderer.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/task/Scheduler.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/voxel/Chunk.h"
#include "data/voxel/TerrainGenerator.h"
#include "input/Input.h"
#include "math/Frustum.h"
#include "math/elementaryFunctions.h"
#include "physics/PhysicCommand.h"
#include "renderer/AntiAliasing.h"
#include "renderer/BackgroundRenderer.h"
#include "renderer/CameraOrtho.h"
#include "renderer/ClipSpace.h"
#include "renderer/ColorEncoder.h"
#include "renderer/DecalPass.h"
#include "renderer/MaterialLibrary.h"
#include "renderer/PlanetRelief.h"
#include "renderer/PlanetScatter.h"
#include "renderer/PlanetScatterCache.h"
#include "renderer/PlasmaPass.h"
#include "renderer/PostProcess.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2DLayer.h"
#include "renderer/RendererIsometric.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererMesh.h"
#include "renderer/RendererParticles.h"
#include "renderer/RendererPlanet.h"
#include "renderer/RendererPlanetLayer.h"
#include "renderer/RendererRaycast.h"
#include "renderer/RendererRaycastLayer.h"
#include "renderer/RendererTilemap.h"
#include "renderer/RendererVoxel.h"
#include "renderer/TemporalAntiAliasing.h"
#include "renderer/TextureDecoder.h"
#include "renderer/VolumePass.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/utils/Billboards.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/HudLibrary.h"
#include "scene/HudTheme.h"
#include "scene/HudThemeLibrary.h"
#include "scene/Scene.h"
#include "scene/ScreenTransition.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/WorldStreamer.h"
#include "scene/component/components.h"
#include "scene/nav/NavDebugDraw.h"
#include "scene/nav/NavWorld.h"
#include "scene/ui/HudPass.h"
#include "script/ScriptInstance.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::scene::render {

namespace {

template<typename T, typename Pred>
auto anyInView(const entt::registry& iRegistry, Pred&& iPredicate) -> bool {
	return std::ranges::any_of(iRegistry.view<T>(), [&](const entt::entity e) -> bool { return iPredicate(e); });
}

auto isWorldLayerType(const std::string_view iType) -> bool {
	return iType == "RendererVoxel" || iType == "RendererMesh" || iType == "RendererParticles" ||
		   iType == "RendererPlanet";
}

// A 3D layer: it reads the shadow maps and may draw in pixel art, at a lower resolution or with MSAA.
auto isThreeDLayerType(const std::string_view iType) -> bool {
	return iType == "RendererVoxel" || iType == "RendererMesh" || iType == "RendererPlanet";
}

// How the passes of a world layer are recorded.
enum struct WorldPass : uint8_t {
	PixelArt,// Low-resolution pixel-art passes.
	Scaled,// One pass in the reduced target of a run of layers at the render scale.
	Msaa,// Multisampled passes.
	ShadowsAndDepth,// One pass reading the shadow maps and the effect depth.
	Shadows,// One pass reading the shadow maps.
	SoftDepth,// One pass reading the effect depth.
	Plain// One pass writing the scene colour only.
};

// What the choice of the passes of a world layer depends on.
struct WorldPassInputs {
	// The layer is a 3D one.
	bool threeD = false;
	// The scene is being edited.
	bool editorMode = false;
	// The layer draws in pixel art.
	bool pixelArt = false;
	// Render scale of the quality settings.
	float renderScale = 1.f;
	// MSAA samples of the clamped quality settings.
	uint32_t msaaSamples = 1;
	// The effect depth target exists this frame.
	bool effectDepth = false;
	// The layer is a particle layer.
	bool particles = false;
};

// The way the passes of a world layer are recorded, from its inputs.
auto selectWorldPass(const WorldPassInputs& iInputs) -> WorldPass {
	if (iInputs.threeD && !iInputs.editorMode) {
		if (iInputs.pixelArt)
			return WorldPass::PixelArt;
		if (iInputs.renderScale < 1.f)
			return WorldPass::Scaled;
		if (iInputs.msaaSamples > 1)
			return WorldPass::Msaa;
	}
	if (iInputs.threeD)
		return iInputs.effectDepth ? WorldPass::ShadowsAndDepth : WorldPass::Shadows;
	if (iInputs.particles && iInputs.effectDepth)
		return WorldPass::SoftDepth;
	return WorldPass::Plain;
}

// Loads the textures of a planet laid over its ground, once they hold their pixels (a white placeholder would glow).
void loadPlanetTextures(renderer::Renderer& ioRenderer, const renderer::PlanetSettings& iSettings,
						renderer::PlanetDrawParams& ioParams) {
	const auto loaded = [&ioRenderer](const std::string& iPath) -> shared<renderer::gpu::Texture2D> {
		if (iPath.empty())
			return nullptr;
		auto texture = ioRenderer.getTexture(iPath);
		return texture && texture->isReady() ? texture : nullptr;
	};
	for (size_t shell = 0; shell < iSettings.shells.size(); ++shell)
		if (auto texture = loaded(iSettings.shells[shell].texture); texture)
			ioParams.shellTextures[shell] = std::move(texture);
	if (iSettings.nightIntensity > 0.f)
		ioParams.nightTexture = loaded(iSettings.nightLights);
	ioParams.overlayTexture = loaded(iSettings.overlay);
}

// The decoded RGBA image of a texture reference, invalid when it cannot be read.
auto decodeTextureReference(const std::string& iReference) -> renderer::DecodedImage {
	if (iReference.empty())
		return {};
	const std::string serialized = data::assets::fromTextureReference(iReference);
	const std::string path = serialized.size() > 4 && serialized[3] == ':' ? serialized.substr(4) : serialized;
	const auto bytes = data::assets::readAssetBytes(path);
	if (!bytes) {
		OWL_CORE_WARN("SceneRenderer: The planet layer image '{}' is not found, its atlas cell stays plain.",
					  iReference)
		return {};
	}
	if (renderer::isKtx2(*bytes)) {
		if (auto levels = renderer::transcodeKtx2(*bytes, renderer::gpu::ImageFormat::Rgba8);
			levels && !levels->levels.empty())
			return {.size = levels->size,
					.format = renderer::gpu::ImageFormat::Rgba8,
					.pixels = std::move(levels->levels.front()),
					.valid = true};
		OWL_CORE_WARN("SceneRenderer: The cooked planet layer image '{}' cannot be read, its atlas cell stays plain.",
					  iReference)
		return {};
	}
	auto image = renderer::decodeImageBytes(*bytes, 4);
	if (!image.valid)
		OWL_CORE_WARN("SceneRenderer: The planet layer image '{}' cannot be decoded, its atlas cell stays plain.",
					  iReference)
	return image;
}

auto makeAtlasTexture(renderer::Renderer& ioRenderer, const renderer::gpu::TextureLevels& iLevels)
		-> shared<renderer::gpu::Texture2D> {
	auto texture = renderer::gpu::Texture2D::create(
			ioRenderer.getDevice(),
			renderer::gpu::Texture2D::Specification{.size = iLevels.size,
													.format = renderer::gpu::ImageFormat::Rgba8,
													.generateMips = false,
													.filterMode = renderer::gpu::FilterMode::Linear,
													.levelCount = static_cast<uint32_t>(iLevels.levels.size()),
													.atlasCell = {}});
	if (texture && !texture->setLevels(iLevels)) {
		OWL_CORE_WARN("SceneRenderer: The planet layer atlas cannot be uploaded.")
		return nullptr;
	}
	return texture;
}

auto levelBytes(const renderer::gpu::TextureLevels& iLevels) -> uint64_t {
	uint64_t bytes = 0;
	for (const auto& level: iLevels.levels) bytes += level.size();
	return bytes;
}

// The atlases made from a list of layer images, shared by the planets of every scene that use the same list.
struct SharedAtlases {
	weak<PlanetAtlasBuild> build;
	weak<renderer::gpu::Texture2D> albedo;
	weak<renderer::gpu::Texture2D> normal;
	bool hasAlbedo = false;
	bool hasNormal = false;
	uint64_t bytes = 0;

	[[nodiscard]] auto isAlive() const -> bool {
		return (hasAlbedo || hasNormal) && (!hasAlbedo || !albedo.expired()) && (!hasNormal || !normal.expired());
	}
};

// The shared atlases of a device, by the key of their layers; those nobody holds any more are forgotten.
auto sharedAtlasesOf(const renderer::gpu::RenderDevice& iDevice, const std::string& iKey) -> SharedAtlases& {
	static std::map<std::pair<const renderer::gpu::RenderDevice*, std::string>, SharedAtlases> s_atlases;
	const std::pair key{&iDevice, iKey};
	if (const auto found = s_atlases.find(key); found != s_atlases.end())
		return found->second;
	std::erase_if(s_atlases,
				  [](const auto& iEntry) -> bool { return !iEntry.second.isAlive() && iEntry.second.build.expired(); });
	return s_atlases[key];
}

// Decodes the images of one atlas and builds its levels, none when no layer has an image.
auto buildAtlasLevels(const std::vector<std::string>& iReferences, const std::array<uint8_t, 4>& iFill)
		-> renderer::gpu::TextureLevels {
	OWL_PROFILE_SCOPE("Planet layer atlas")

	if (std::ranges::all_of(iReferences, [](const auto& iReference) -> bool { return iReference.empty(); }))
		return {};
	std::vector<renderer::DecodedImage> images;
	images.reserve(iReferences.size());
	for (const auto& reference: iReferences) images.push_back(decodeTextureReference(reference));
	return renderer::buildPlanetLayerAtlas(images, iFill);
}

// Starts the build of both atlases, each in its own task; without a scheduler they are built here.
auto startAtlasBuild(const std::span<const renderer::PlanetLayer> iLayers, const std::string& iKey,
					 core::task::Scheduler* ioScheduler) -> shared<PlanetAtlasBuild> {
	auto build = mkShared<PlanetAtlasBuild>();
	build->key = iKey;
	std::vector<std::string> albedos;
	std::vector<std::string> normals;
	for (const auto& layer: iLayers) {
		albedos.push_back(layer.texture);
		normals.push_back(layer.normal);
	}
	const auto start = [&build, ioScheduler](std::vector<std::string> iReferences, const std::array<uint8_t, 4>& iFill,
											 renderer::gpu::TextureLevels PlanetAtlasBuild::* const iTarget) -> void {
		auto work = [build, references = std::move(iReferences), iFill, iTarget]() -> void {
			renderer::gpu::TextureLevels levels;
			try {
				levels = buildAtlasLevels(references, iFill);
			} catch (const std::exception& error) {
				OWL_CORE_WARN("SceneRenderer: The planet layer atlas cannot be built: {}.", error.what())
			}
			const std::lock_guard<std::mutex> lock{build->mutex};
			(*build).*iTarget = std::move(levels);
			--build->pending;
		};
		if (ioScheduler != nullptr)
			ioScheduler->pushTask(core::task::Task{std::move(work)});
		else
			work();
	};
	start(std::move(albedos), {128, 128, 128, 255}, &PlanetAtlasBuild::albedo);
	start(std::move(normals), {128, 128, 255, 255}, &PlanetAtlasBuild::normal);
	return build;
}

// The atlases of a planet: those another planet holds, else built on the workers and uploaded within the budget.
void updatePlanetAtlases(renderer::Renderer& ioRenderer, component::PlanetRuntime& ioRuntime, PlanetResidency& ioBody,
						 const std::span<const renderer::PlanetLayer> iLayers, const std::string& iKey,
						 core::task::Scheduler* ioScheduler, uint32_t& ioUploads) {
	auto& common = sharedAtlasesOf(ioRenderer.getDevice(), iKey);
	const auto adopt = [&]() -> void {
		ioRuntime.atlasKey = iKey;
		ioBody.atlases = common.bytes;
		ioBody.atlasesReleased = false;
		ioBody.atlasBuild.reset();
	};
	if (common.isAlive()) {
		ioRuntime.layerAtlas = common.albedo.lock();
		ioRuntime.normalAtlas = common.normal.lock();
		adopt();
		return;
	}
	if (!ioBody.atlasBuild || ioBody.atlasBuild->key != iKey) {
		ioBody.atlasBuild = common.build.lock();
		if (!ioBody.atlasBuild)
			ioBody.atlasBuild = startAtlasBuild(iLayers, iKey, ioScheduler);
		common.build = ioBody.atlasBuild;
	}
	// Held here: the build outlives its own lock when the body lets it go.
	const auto pending = ioBody.atlasBuild;
	const std::lock_guard<std::mutex> lock{pending->mutex};
	if (pending->pending > 0 || ioUploads == 0)
		return;
	--ioUploads;
	const auto& albedo = pending->albedo;
	const auto& normal = pending->normal;
	ioRuntime.layerAtlas = albedo.levels.empty() ? nullptr : makeAtlasTexture(ioRenderer, albedo);
	ioRuntime.normalAtlas = normal.levels.empty() ? nullptr : makeAtlasTexture(ioRenderer, normal);
	common.albedo = ioRuntime.layerAtlas;
	common.normal = ioRuntime.normalAtlas;
	common.hasAlbedo = ioRuntime.layerAtlas != nullptr;
	common.hasNormal = ioRuntime.normalAtlas != nullptr;
	common.bytes = levelBytes(albedo) + levelBytes(normal);
	adopt();
}

// The albedo and normal atlases of a layered planet with textured layers; until they are made, it draws without.
void preparePlanetAtlases(renderer::Renderer& ioRenderer, component::Planet& ioPlanet,
						  const renderer::PlanetSettings& iSettings, renderer::PlanetDrawParams& ioParams,
						  PlanetResidency& ioBody, core::task::Scheduler* ioScheduler, uint32_t& ioUploads) {
	auto& runtime = ioPlanet.m_runtime;
	const size_t count = std::min(iSettings.layers.size(), renderer::g_planetMaxLayers);
	const auto layers = std::span{iSettings.layers}.first(count);
	const bool textured = std::ranges::any_of(
			layers, [](const auto& iLayer) -> bool { return !iLayer.texture.empty() || !iLayer.normal.empty(); });
	if (!iSettings.layered || !textured || ioRenderer.getDevice().getApi() == renderer::gpu::RenderAPI::Type::Null) {
		runtime.layerAtlas.reset();
		runtime.normalAtlas.reset();
		runtime.atlasKey.clear();
		return;
	}
	std::string key;
	for (const auto& layer: layers) key += layer.texture + "|" + layer.normal + "|";
	if (key != runtime.atlasKey)
		updatePlanetAtlases(ioRenderer, runtime, ioBody, layers, key, ioScheduler, ioUploads);
	ioParams.layerAtlas = runtime.layerAtlas;
	ioParams.normalAtlas = runtime.normalAtlas;
}

// Draws every submesh of a scatter mesh that has a material.
void drawScatterMesh(renderer::Renderer& ioRenderer, renderer::MeshResource& ioMesh, const math::mat4& iModel,
					 const int iEntityId) {
	for (size_t submesh = 0; submesh < ioMesh.getSubmeshes().size(); ++submesh) {
		const auto& material = ioMesh.getFileMaterial(submesh);
		if (!material)
			continue;
		ioRenderer.getMesh().drawSubmesh(ioMesh, submesh, iModel, {.entityId = iEntityId, .material = material.get()});
	}
}

// A world-space string takes its em height from the Y scale: the X scale does not squeeze the glyphs.
auto uniformTextTransform(math::Transform iTransform) -> math::Transform {
	iTransform.scale().x() = std::copysign(iTransform.scale().y(), iTransform.scale().x());
	return iTransform;
}

// Entities drawn only by one layer type: a tagged one on its layer, an untagged one on the first layer of the type.
auto isRoutedToLayer(renderer::Renderer& ioRenderer, const Entity& iEntity, const std::string& iLayerName,
					 const std::string_view iTypeKey) -> bool {
	if (iEntity.hasComponent<component::RendererTag>())
		return iEntity.getComponent<component::RendererTag>().rendererName == iLayerName;
	for (const auto& layer: ioRenderer.getRenderStack().getLayers()) {
		if (std::string_view{layer->getTypeKey()} == iTypeKey)
			return layer->getName() == iLayerName;
	}
	return false;
}

// Particles and trails draw only on a particle layer: untagged ones go to the first one of the stack.
auto isEffectOfLayer(renderer::Renderer& ioRenderer, const Entity& iEntity, const std::string& iLayerName) -> bool {
	return isRoutedToLayer(ioRenderer, iEntity, iLayerName, "RendererParticles");
}

// Planets draw only on a planet layer: untagged ones go to the first one of the stack.
auto isPlanetOfLayer(renderer::Renderer& ioRenderer, const Entity& iEntity, const std::string& iLayerName) -> bool {
	return isRoutedToLayer(ioRenderer, iEntity, iLayerName, "RendererPlanet");
}

auto hasPlanetLayer(renderer::Renderer& ioRenderer) -> bool {
	return std::ranges::any_of(ioRenderer.getRenderStack().getLayers(), [](const auto& iLayer) -> bool {
		return std::string_view{iLayer->getTypeKey()} == "RendererPlanet";
	});
}

auto toDoubleVector(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto toFloat(const math::vec3d& iVector) -> math::vec3 {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

// The sun of a planet layer, for the planets of a scene without a directional light.
auto getLayerSun(const renderer::RenderLayer* iLayer) -> renderer::PlanetSun {
	renderer::PlanetSun sun;
	if (const auto* layer = dynamic_cast<const renderer::RendererPlanetLayer*>(iLayer); layer != nullptr) {
		const auto& config = layer->getConfig();
		sun.toSun = config.sunDirection * -1.f;
		sun.illuminance = math::vec3{1.f, 1.f, 1.f} * config.sunIlluminance;
	}
	return sun;
}

// Distance from the floating origin past which a render target draws relative to its own eye (float step: 1 mm).
constexpr double g_farViewDistance = 1.e4;

// Residency updates after a change before the memory of the body is logged (the maps baked on the workers).
constexpr uint32_t g_residencySettleFrames = 120;

auto toMegabytes(const uint64_t iBytes) -> double { return static_cast<double>(iBytes) / (1024.0 * 1024.0); }

// The local transforms of an entity's ancestors below its root, and that root.

}// namespace

SceneRenderer::SceneRenderer(Scene& ioScene) : m_scene{ioScene} {}

SceneRenderer::~SceneRenderer() = default;

auto SceneRenderer::rendering() const -> renderer::Renderer& { return m_scene.rendering(); }

void SceneRenderer::renderView(const renderer::Camera& iCamera) {
	// Inverse of the projection times the view rotation, for the skybox (includes the field of view and aspect ratio).
	math::mat4 viewRotation = iCamera.getView();
	viewRotation(0, 3) = 0.0f;
	viewRotation(1, 3) = 0.0f;
	viewRotation(2, 3) = 0.0f;
	m_inverseViewRotation = inverse(
			renderer::toDeviceClipSpace(rendering().getDevice(), iCamera, iCamera.getProjection() * viewRotation));
	// The main view in Play holds the frame time: its render scale follows the GPU time of the last timed frame.
	if (m_scene.status != Scene::Status::Editing && !m_drawingRenderTarget)
		rendering().updateDynamicResolution();
	auto& temporal = rendering().getTemporalAntiAliasing();
	if (!usesTemporalAntiAliasing(iCamera)) {
		temporal.releaseHistory();
		m_motions.clear();
		renderWithStack(iCamera);
		endShadowStatistics();
		return;
	}
	// The frame is drawn with a sub-pixel offset of the pixels of the 3D layers (the reduced ones at a render scale).
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const float scale = rendering().getQuality().clamped().renderScale;
	const auto drawn = [scale](const uint32_t iSize) -> uint32_t {
		return std::max(1u, static_cast<uint32_t>(std::lround(static_cast<float>(iSize) * scale)));
	};
	const auto jitter = renderer::TemporalAntiAliasing::getJitter(temporal.getFrameIndex(),
																  {drawn(frameSize.x()), drawn(frameSize.y())});
	renderer::Camera jittered{renderer::TemporalAntiAliasing::jitterProjection(iCamera.getProjection(), jitter)};
	// The offset in pixels of the drawn target, along the texture coordinates (the device may flip the Y axis).
	const float flip = renderer::toDeviceClipSpace(rendering().getDevice(), iCamera, math::identity<float, 4>())(1, 1);
	m_drawnSize = {drawn(frameSize.x()), drawn(frameSize.y())};
	m_drawnJitter = {jitter.x() * 0.5f * static_cast<float>(m_drawnSize.x()),
					 jitter.y() * flip * 0.5f * static_cast<float>(m_drawnSize.y())};
	jittered.setTransform(inverse(iCamera.getView()));
	jittered.setToneMapping(iCamera.getToneMapping());
	jittered.setPostProcess(iCamera.getPostProcess());
	const math::vec4 eye = inverse(iCamera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	m_motionEye = toDoubleVector(math::vec3{eye.x(), eye.y(), eye.z()});
	m_motions.beginFrame(getViewOrigin() + m_motionEye);
	mp_unjitteredCamera = &iCamera;
	renderWithStack(jittered);
	mp_unjitteredCamera = nullptr;
	endShadowStatistics();
}

void SceneRenderer::endShadowStatistics() {
	m_shadowStats = m_shadowStatsPending;
	m_shadowStatsPending = {};
	if (!m_scene.m_registry.view<component::Planet>().empty())
		updateResidency();
}

auto SceneRenderer::usesTemporalAntiAliasing(const renderer::Camera& iCamera) const -> bool {
	return rendering().getQuality().temporalAntiAliasing && m_scene.status != Scene::Status::Editing &&
		   !m_drawingRenderTarget && dynamic_cast<const renderer::IsometricCamera*>(&iCamera) == nullptr;
}

auto SceneRenderer::getFrameSamples() const -> uint32_t {
	return mp_unjitteredCamera != nullptr ? 1u : rendering().getQuality().clamped().msaaSamples;
}

auto SceneRenderer::recordTemporalResolve(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iColor,
										  const renderer::RenderGraph::Resource iSceneColor,
										  const math::vec2ui& iFrameSize) -> renderer::RenderGraph::Resource {
	if (mp_unjitteredCamera == nullptr)
		return iColor;
	const auto& camera = *mp_unjitteredCamera;
	const math::mat4 world = inverse(camera.getView());
	const math::vec3d eye = getViewOrigin() + toDoubleVector(math::vec3{world(0, 3), world(1, 3), world(2, 3)});
	return rendering().getTemporalAntiAliasing().recordResolve(
			ioGraph, iColor, renderer::RenderGraph::getDepth(iSceneColor),
			{.projection = renderer::toDeviceClipSpace(rendering().getDevice(), camera, camera.getProjection()),
			 .view = camera.getView(),
			 .eye = eye,
			 .frameSize = iFrameSize,
			 .drawnSize = m_drawnSize,
			 .drawnJitter = m_drawnJitter,
			 .anchor = getTemporalAnchor(eye)},
			{.table = &m_motions,
			 .reduced = m_reducedRuns.empty() ? renderer::RenderGraph::Resource{} : m_reducedRuns.back().color});
}

auto SceneRenderer::recordsMotions() const -> bool {
	return mp_unjitteredCamera != nullptr && !rendering().get3D().isShadowPass() && !m_flowPass &&
		   m_meshFilterRoot == entt::null;
}

auto SceneRenderer::recordMotion(const entt::entity iEntity, const math::mat4& iModel, const bool iSeeThrough) -> bool {
	static_assert(entt::to_entity(static_cast<entt::entity>(0xFFFFFFFFu)) == renderer::MotionTable::g_slotMask);
	return recordsMotions() && m_motions.record(static_cast<int32_t>(iEntity),
												renderer::MotionTable::toPose(iModel, m_motionEye), iSeeThrough);
}

auto SceneRenderer::getTemporalAnchor(const math::vec3d& iEye) const -> renderer::TemporalAntiAliasing::Anchor {
	const auto isDynamic = [this](const Entity& iEntity) -> bool {
		const auto* const physic =
				m_scene.m_registry.try_get<component::PhysicBody>(static_cast<entt::entity>(iEntity));
		return physic != nullptr && physic->body.type == SceneBody::BodyType::Dynamic && !physic->body.part;
	};
	// The nearest dynamic body above the camera, else the root of its hierarchy.
	Entity carrier;
	if (const auto camera = m_scene.getPrimaryCamera(); camera) {
		const auto parentOf = [this](const Entity& iEntity) -> Entity {
			const auto* const link =
					m_scene.m_registry.try_get<component::Hierarchy>(static_cast<entt::entity>(iEntity));
			return link == nullptr || link->parentId == core::UUID{0} ? Entity{}
																	  : m_scene.findEntityByUUID(link->parentId);
		};
		for (auto parent = parentOf(camera); parent; parent = parentOf(parent)) {
			carrier = parent;
			if (isDynamic(parent))
				break;
		}
	}
	if (!carrier) {
		// The body nearest to the eye; the last anchor stays until another is clearly nearer.
		const uint64_t last = rendering().getTemporalAntiAliasing().getAnchorId();
		double nearest = std::numeric_limits<double>::max();
		for (const auto handle: m_scene.m_registry.view<component::PhysicBody, component::Transform>()) {
			const Entity entity{handle, &m_scene};
			if (!isDynamic(entity))
				continue;
			const double distance =
					(getViewOrigin() + toDoubleVector(drawnWorld(entity).translation()) - iEye).normSq() *
					(static_cast<uint64_t>(entity.getUUID()) == last ? 0.64 : 1.0);
			if (distance < nearest) {
				nearest = distance;
				carrier = entity;
			}
		}
	}
	if (!carrier)
		return {};
	// A body welded into an assembly moves with its root, the same anchor for every part.
	if (const auto root = physics::PhysicCommand::getAssemblyRoot(carrier); root != core::UUID{0}) {
		if (const auto entity = m_scene.findEntityByUUID(root); entity)
			carrier = entity;
	}
	const math::mat4 world = drawnWorld(carrier)();
	math::mat4 rotation = math::identity<float, 4>();
	for (size_t column = 0; column < 3; ++column) {
		const float length = math::vec3{world(0, column), world(1, column), world(2, column)}.norm();
		if (length <= 0.f)
			return {};
		for (size_t row = 0; row < 3; ++row) rotation(row, column) = world(row, column) / length;
	}
	return {.id = static_cast<uint64_t>(carrier.getUUID()),
			.position = getViewOrigin() + toDoubleVector(math::vec3{world(0, 3), world(1, 3), world(2, 3)}),
			.rotation = rotation};
}

void SceneRenderer::renderHudOnly() {
	OWL_PROFILE_FUNCTION()

	using Graph = renderer::RenderGraph;
	auto& graph = rendering().getRenderGraph();
	graph.reset();
	const Graph::Resource display = graph.importTarget("target");
	const renderer::ColorVisionFilter vision = m_scene.getColorVisionFilter();
	// A target of the graph is cleared on its first write; the imported one is cleared here.
	const Graph::Resource target =
			vision.isActive() ? graph.createTarget("filtered frame", Graph::TargetFormat::Display) : display;
	graph.addPass(
			"HUD over a cleared frame", [target](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(target); },
			[this, clear = !vision.isActive()](const Graph::PassContext&) -> void {
				if (clear) {
					rendering().getDevice().setClearColor({0.f, 0.f, 0.f, 1.f});
					rendering().getDevice().clear();
					if (auto* const bound = renderer::gpu::Framebuffer::getBound(); bound != nullptr)
						bound->clearAttachment(1, -1);
				}
				ui::HudPass::render(m_scene, m_scene.m_viewportSize, false);
				renderToast();
			});
	if (vision.isActive()) {
		graph.addPass(
				"colour vision",
				[target, display](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(target);
					ioBuilder.write(display);
				},
				[target, vision, this](const Graph::PassContext& iContext) -> void {
					rendering().getColorVision().draw(iContext.getTexture(target), vision, iContext.getSize());
				});
	}
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	if (graph.compile())
		graph.execute(bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize);
}

auto SceneRenderer::hasDepthTested2DLayer() const -> bool {
	return std::ranges::any_of(rendering().getRenderStack().getLayers(), [](const auto& iLayer) -> bool {
		const auto* const layer2D = dynamic_cast<const renderer::Renderer2DLayer*>(iLayer.get());
		return layer2D != nullptr && layer2D->getSpace() == renderer::Renderer2DLayer::Space::World &&
			   (layer2D->isDepthTested() || layer2D->getBillboard() != renderer::Renderer2DLayer::Billboard::None);
	});
}

namespace {
// Whether a layer is the first mesh layer of the stack, the one drawing the scattered objects of the planets.
template<typename Layers>
auto isFirstMeshLayer(const Layers& iLayers, const std::string_view iName) -> bool {
	for (const auto& layer: iLayers) {
		if (std::string_view{layer->getTypeKey()} == "RendererMesh")
			return layer->getName() == iName;
	}
	return false;
}
}// namespace

auto SceneRenderer::layerAccepts(const Entity& iEntity) const -> bool {
	if (m_currentLayerName.empty())
		return true;// single pass without a stack — every entity is drawn.
	if (!iEntity.hasComponent<component::RendererTag>())
		return currentLayerTakesUntagged();
	return iEntity.getComponent<component::RendererTag>().rendererName == m_currentLayerName;
}

auto SceneRenderer::getSelfDrawnLayer() const -> shared<renderer::RenderLayer> {
	const auto& layers = rendering().getRenderStack().getLayers();
	for (const auto& layer: layers) {
		if (layer->drawsOwnEntities() && layerHasContent(layer->getName()))
			return layer;
	}
	return nullptr;
}

auto SceneRenderer::projectToViewport(const Entity& iEntity, const math::vec3& iWorld,
									  const math::vec2ui& iViewport) const -> std::optional<renderer::ViewportPoint> {
	if (mp_renderCamera == nullptr)
		return std::nullopt;
	const auto& stack = rendering().getRenderStack();
	const auto layer = iEntity.hasComponent<component::RendererTag>()
							   ? stack.findByName(iEntity.getComponent<component::RendererTag>().rendererName)
							   : stack.getDefaultLayer();
	if (layer != nullptr)
		return layer->projectToViewport(getSteadyCamera(), iViewport, iWorld);
	return renderer::projectToViewport(getSteadyCamera().getViewProjection(), iViewport, iWorld);
}

auto SceneRenderer::projectionView(const Entity& iCamera) const -> std::optional<ProjectionView> {
	// In the frame being drawn (the HUD pass), its own camera: the editor one in the editor viewport.
	if (!iCamera && mp_renderCamera != nullptr && !m_drawingRenderTarget)
		return ProjectionView{.camera = getSteadyCamera(),
							  .origin = getViewOrigin(),
							  .viewport = m_scene.m_viewportSize};
	const Entity camera = iCamera ? iCamera : m_scene.getPrimaryCamera();
	if (!camera || !camera.hasComponent<component::Camera>())
		return std::nullopt;
	scene::SceneCamera sceneCamera = camera.getComponent<component::Camera>().camera;
	math::vec2ui viewport = m_scene.m_viewportSize;
	bool target = false;
	if (const auto* renderTarget =
				m_scene.m_registry.try_get<component::RenderTarget>(static_cast<entt::entity>(camera));
		renderTarget != nullptr && renderTarget->enabled && !renderTarget->targetName.empty()) {
		viewport = renderTarget->size;
		target = true;
	}
	if (viewport.x() == 0 || viewport.y() == 0)
		return std::nullopt;
	sceneCamera.setViewportSize(viewport);
	// As `renderTargets` draws it: a render target far from the floating origin is relative to its own eye.
	math::vec3d origin = m_scene.m_worldOrigin;
	if (target) {
		const math::vec3d eye = getPreciseWorldPosition(camera);
		if ((eye - m_scene.m_worldOrigin).norm() > g_farViewDistance)
			origin = eye;
	}
	sceneCamera.setTransform(origin == m_scene.m_worldOrigin ? getCameraTransform(camera)()
															 : worldRelativeTo(camera, origin)());
	return ProjectionView{.camera = static_cast<const renderer::Camera&>(sceneCamera),
						  .origin = origin,
						  .viewport = viewport};
}

auto SceneRenderer::projectInView(const ProjectionView& iView, const Entity& iRouted, const math::vec3& iPoint) const
		-> renderer::ViewportPoint {
	// Without a renderer (a scene of a test), the plain view-projection of the camera.
	shared<renderer::RenderLayer> layer;
	if (const auto* engine = m_scene.getRenderer(); engine != nullptr) {
		const auto& stack = engine->getRenderStack();
		layer = iRouted && iRouted.hasComponent<component::RendererTag>()
						? stack.findByName(iRouted.getComponent<component::RendererTag>().rendererName)
						: stack.getDefaultLayer();
	}
	auto point = layer != nullptr
						 ? layer->projectToViewport(iView.camera, iView.viewport, iPoint)
						 : renderer::projectToViewport(iView.camera.getViewProjection(), iView.viewport, iPoint);
	// A raycast layer measures along its own axis; any other along the view axis of the camera.
	if (dynamic_cast<const renderer::RendererRaycastLayer*>(layer.get()) == nullptr) {
		const math::vec4 eyeSpace = iView.camera.getView() * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
		point.depth = -eyeSpace.z();
	}
	return point;
}

auto SceneRenderer::worldToViewport(const math::vec3& iWorld, const Entity& iCamera, const Entity& iRouted) const
		-> std::optional<renderer::ViewportPoint> {
	const auto view = projectionView(iCamera);
	if (!view)
		return std::nullopt;
	const math::vec3 point = view->origin == m_scene.m_worldOrigin
									 ? iWorld
									 : toFloat(toDoubleVector(iWorld) + (m_scene.m_worldOrigin - view->origin));
	return projectInView(*view, iRouted, point);
}

auto SceneRenderer::worldPositionToViewport(const math::vec3d& iPosition, const Entity& iCamera) const
		-> std::optional<renderer::ViewportPoint> {
	const auto view = projectionView(iCamera);
	if (!view)
		return std::nullopt;
	return projectInView(*view, Entity{}, toFloat(iPosition - view->origin));
}

auto SceneRenderer::getCameraTransform(const Entity& iCamera) const -> math::Transform {
	if (iCamera.getComponent<component::Hierarchy>().parentId == core::UUID{0})
		return m_scene.getWorldTransform(iCamera);
	return worldRelativeTo(iCamera, m_scene.m_worldOrigin);
}

auto SceneRenderer::entityToViewport(const Entity& iEntity, const math::vec3& iOffset, const Entity& iCamera) const
		-> std::optional<renderer::ViewportPoint> {
	const auto view = projectionView(iCamera);
	if (!view || !iEntity)
		return std::nullopt;
	const auto [columns, place] = m_scene.composeWorldInDouble(iEntity);
	const math::vec3d offset = columns[0] * static_cast<double>(iOffset.x()) +
							   columns[1] * static_cast<double>(iOffset.y()) +
							   columns[2] * static_cast<double>(iOffset.z());
	return projectInView(*view, iEntity, toFloat(place + offset - view->origin));
}

auto SceneRenderer::getViewerPosition() const -> std::optional<math::vec3> {
	if (const auto player = m_scene.getPrimaryPlayer())
		return drawnWorld(player).translation();
	if (mp_renderCamera == nullptr)
		return std::nullopt;
	const math::vec4 eye = math::inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	return math::vec3{eye.x(), eye.y(), eye.z()};
}

auto SceneRenderer::currentLayerTakesUntagged() const -> bool {
	if (mp_currentLayer == nullptr)
		return m_currentLayerIsFirst;
	const auto& layers = rendering().getRenderStack().getLayers();
	const auto layer =
			std::ranges::find_if(layers, [](const auto& iLayer) -> bool { return iLayer->takesUntaggedEntities(); });
	return layer == layers.end() ? m_currentLayerIsFirst : layer->get() == mp_currentLayer;
}

auto SceneRenderer::layerHasContent(const std::string& iLayerName) const -> bool {
	OWL_PROFILE_FUNCTION()

	auto& cache = m_layerContentCache;
	const auto& stack = rendering().getRenderStack();
	const auto defaultLayer = stack.getDefaultLayer();
	const bool takesUntagged = defaultLayer != nullptr && defaultLayer->getName() == iLayerName;
	const bool isFirst = !stack.getLayers().empty() && stack.getLayers().front()->getName() == iLayerName;
	if (m_scene.m_inUpdatePass) {
		if (const auto it = cache.find(iLayerName); it != cache.end())
			return it->second;
	}

	auto* self = &m_scene;
	const auto matches = [&](const entt::entity e) -> bool {
		const Entity ent{e, self};
		if (!m_scene.isEffectivelyVisible(ent, /*iEditorMode=*/false))
			return false;
		if (!ent.hasComponent<component::RendererTag>())
			return takesUntagged;
		return ent.getComponent<component::RendererTag>().rendererName == iLayerName;
	};
	const auto matchesEffect = [&](const entt::entity e) -> bool {
		const Entity ent{e, self};
		return m_scene.isEffectivelyVisible(ent, /*iEditorMode=*/false) &&
			   isEffectOfLayer(rendering(), ent, iLayerName);
	};
	const auto matchesPlanet = [&](const entt::entity e) -> bool {
		const Entity ent{e, self};
		return m_scene.isEffectivelyVisible(ent, /*iEditorMode=*/false) &&
			   isPlanetOfLayer(rendering(), ent, iLayerName);
	};
	const auto scan = [&]() -> bool {
		if (anyInView<component::Tilemap>(m_scene.m_registry, matches) ||
			anyInView<component::SpriteRenderer>(m_scene.m_registry, matches) ||
			anyInView<component::AnimatedSpriteRenderer>(m_scene.m_registry, matches) ||
			anyInView<component::CircleRenderer>(m_scene.m_registry, matches) ||
			anyInView<component::Text>(m_scene.m_registry, matches) ||
			anyInView<component::VoxelWorld>(m_scene.m_registry, matches) ||
			anyInView<component::MeshRenderer>(m_scene.m_registry, matches) ||
			anyInView<component::Polyline>(m_scene.m_registry, matches))
			return true;
		if (anyInView<component::ParticleEmitter>(m_scene.m_registry, matchesEffect) ||
			anyInView<component::Trail>(m_scene.m_registry, matchesEffect) ||
			anyInView<component::Planet>(m_scene.m_registry, matchesPlanet))
			return true;
		const auto scatters = [&](const entt::entity e) -> bool {
			return !m_scene.m_registry.get<component::Planet>(e).settings.scatter.empty() &&
				   m_scene.isEffectivelyVisible(Entity{e, self}, /*iEditorMode=*/false);
		};
		const auto debris = [&](const entt::entity e) -> bool {
			return m_scene.isEffectivelyVisible(Entity{e, self}, /*iEditorMode=*/false);
		};
		if (isFirstMeshLayer(rendering().getRenderStack().getLayers(), iLayerName) &&
			(anyInView<component::Planet>(m_scene.m_registry, scatters) ||
			 anyInView<component::DebrisField>(m_scene.m_registry, debris)))
			return true;
		// Backgrounds always sit behind every layer — they only contribute to the first one.
		return isFirst &&
			   anyInView<component::BackgroundTexture>(m_scene.m_registry, [&](const entt::entity e) -> bool {
				   return m_scene.isEffectivelyVisible(Entity{e, self}, /*iEditorMode=*/false);
			   });
	};
	const bool result = scan();
	if (m_scene.m_inUpdatePass)
		cache.emplace(iLayerName, result);
	return result;
}

void SceneRenderer::renderWithStack(const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	prepareVoxelRenderData();
	prepareTilemapRenderData();
	prepareMeshRenderData();
	chooseImpostors(iCamera);
	rendering().get3D().setTime(static_cast<float>(std::fmod(m_scene.m_materialSeconds, 3600.0)));
	m_scene.updateSpatialIndex();
	rendering().getMesh().clearOcclusion();
	mp_renderCamera = &iCamera;
	m_frameAccessibility = m_scene.getAccessibility();
	prepareParticleRenderData();
	preparePlanetRenderData();
	using Graph = renderer::RenderGraph;
	auto& graph = rendering().getRenderGraph();
	graph.reset();
	const Graph::Resource display = graph.importTarget("target");
	const renderer::ColorVisionFilter vision =
			m_drawingRenderTarget ? renderer::ColorVisionFilter{} : m_scene.getColorVisionFilter();
	// The colour vision filter reads the whole frame, HUD included: the frame is then drawn into a target of its own.
	const Graph::Resource target =
			vision.isActive() ? graph.createTarget("filtered frame", Graph::TargetFormat::Display) : display;
	const Graph::Resource sceneColor = graph.createTarget("scene colour", Graph::TargetFormat::Linear);
	// The first write of the scene colour clears it, even when no layer has anything to draw.
	graph.addPass(
			"scene clear", [sceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(sceneColor); },
			[](const Graph::PassContext&) -> void {});
	recordPlasmaPasses(graph);
	recordLightPasses(graph);
	recordOcclusionPasses(graph);
	recordEnvironmentPass(graph, sceneColor);
	recordReflectionProbePasses(graph);
	recordWorldPasses(graph, sceneColor);
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const auto& post = iCamera.getPostProcess();
	const Graph::Resource postColor =
			recordTemporalResolve(graph, recordDepthEffects(graph, sceneColor, frameSize), sceneColor, frameSize);
	m_postTargets.sceneColor = postColor;
	m_postTargets.exposure = rendering().getPostProcess().recordExposure(graph, postColor, post, frameSize);
	m_postTargets.bloom =
			rendering().getPostProcess().recordBloom(graph, postColor, post, frameSize, m_postTargets.exposure);
	const auto encodeSetup = [sceneColor, target](Graph::PassBuilder& ioBuilder) -> void {
		ioBuilder.read(sceneColor);
		ioBuilder.write(target);
	};
	// The anti-aliasing reads the whole encoded world: the encoding then goes to a target of its own.
	const Graph::Resource encoded =
			post.antiAliasing ? graph.createTarget("encoded frame", Graph::TargetFormat::Display) : target;
	graph.addPass(
			"colour encode",
			[targets = m_postTargets, encoded](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(targets.sceneColor);
				if (targets.bloom.isValid())
					ioBuilder.read(targets.bloom);
				if (targets.exposure.isValid())
					ioBuilder.read(targets.exposure);
				ioBuilder.write(encoded);
			},
			[this](const Graph::PassContext& iContext) -> void {
				const auto& targets = m_postTargets;
				const auto& settings = mp_renderCamera->getPostProcess();
				const auto lut = rendering().getPostProcess().getLut(settings.lut);
				rendering().getColorEncoder().draw(
						iContext.getTexture(targets.sceneColor), mp_renderCamera->getToneMapping(),
						{.settings = &settings,
						 .bloom = targets.bloom.isValid() ? iContext.getTexture(targets.bloom) : nullptr,
						 .lut = lut.texture,
						 .lutSize = lut.size,
						 .frameSize = iContext.getSize(),
						 .exposure = targets.exposure.isValid() ? iContext.getTexture(targets.exposure) : nullptr,
						 .staticGrain = m_frameAccessibility.reducedMotion,
						 .displayAdjust = !m_drawingRenderTarget});
			});
	if (post.antiAliasing) {
		graph.addPass(
				"anti-aliasing",
				[encoded, target](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(encoded);
					ioBuilder.write(target);
				},
				[encoded, this](const Graph::PassContext& iContext) -> void {
					rendering().getAntiAliasing().draw(iContext.getTexture(encoded), mp_renderCamera->getPostProcess(),
													   iContext.getSize());
				});
	}
	if (!m_drawingRenderTarget)
		recordOutlinePasses(graph, target, sceneColor);
	// The display target takes the entity ids and the depth of the world, for picking and the depth-tested overlays.
	graph.addPass("entity ids and depth", encodeSetup,
				  [sceneColor, target](const Graph::PassContext& iContext) -> void {
					  auto* const source = iContext.getFramebuffer(sceneColor);
					  auto* const destination = iContext.getFramebuffer(target);
					  if (source == nullptr || destination == nullptr)
						  return;
					  source->copyAttachment(1, *destination);
					  source->copyAttachment(2, *destination);
				  });
	graph.addPass(
			"overlays and HUD", [target](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(target); },
			[this](const Graph::PassContext&) -> void {
				if (m_drawingRenderTarget)
					return;
				renderOverlays(getSteadyCamera());
				if (m_scene.status != Scene::Status::Editing || m_scene.m_editorHudVisible)
					ui::HudPass::render(m_scene, m_scene.m_viewportSize, m_scene.status == Scene::Status::Editing);
				renderToast();
			});
	if (vision.isActive()) {
		graph.addPass(
				"colour vision",
				[target, display](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(target);
					ioBuilder.write(display);
				},
				[target, display, vision, this](const Graph::PassContext& iContext) -> void {
					rendering().getColorVision().draw(iContext.getTexture(target), vision, iContext.getSize());
					auto* const source = iContext.getFramebuffer(target);
					auto* const destination = iContext.getFramebuffer(display);
					if (source == nullptr || destination == nullptr)
						return;
					source->copyAttachment(1, *destination);
					source->copyAttachment(2, *destination);
				});
	}
	if (graph.compile()) {
		graph.execute(frameSize);
	}
	// Renderer3D is shared: a mesh preview drawn later in the frame must not see this scene's lights.
	rendering().get3D().setSceneLights({});
	rendering().get3D().setLayerSun(true);
	rendering().get3D().setEditorAmbient({});
	rendering().get3D().setExposure(renderer::Renderer3D::exposureOf(renderer::Renderer3D::g_defaultEv100));
	rendering().get3D().setShadow({});
	rendering().get3D().setLocalShadows({});
	rendering().get3D().setReflectionProbes({});
	rendering().get3D().setEnvironment({});
	mp_renderCamera = nullptr;
}

auto SceneRenderer::isLayerIsolated(const std::string& iLayerName) const -> bool {
	const auto view = m_scene.m_registry.view<const component::RenderTarget, const component::Camera>();
	return std::ranges::any_of(view, [&view, &iLayerName](const entt::entity iHandle) -> bool {
		const auto& target = view.get<const component::RenderTarget>(iHandle);
		return target.enabled && !target.targetName.empty() && target.ownsLayer(iLayerName);
	});
}

void SceneRenderer::renderTargets(const bool iWarmUp) {
	OWL_PROFILE_FUNCTION()

	captureImpostors(iWarmUp);
	auto* const previous = renderer::gpu::Framebuffer::getBound();
	const math::mat4 mainInverseViewRotation = m_inverseViewRotation;
	bool drawn = false;
	// A requested image is not counted while textures, meshes or pipelines are still on their way.
	const auto* const scheduler = std::as_const(m_scene).getTaskScheduler();
	const auto isLoading = [this, scheduler]() -> bool {
		return (scheduler != nullptr && scheduler->hasPendingTasks()) ||
			   rendering().getDevice().getPendingPipelineCount() > 0;
	};
	for (const auto view = m_scene.m_registry.view<component::RenderTarget, component::Camera>();
		 const auto handle: view) {
		auto& target = view.get<component::RenderTarget>(handle);
		if (!target.enabled || target.targetName.empty() || !view.get<component::Camera>(handle).enabled)
			continue;
		// A resized image is rebuilt now and redrawn, even when it is kept between requests.
		if (target.m_framebuffer && target.m_framebuffer->getSpecification().size != target.size) {
			target.m_framebuffer->resize(target.size);
			target.requestUpdate();
		}
		// A kept image keeps its last picture until it is asked for again.
		if (!target.needsUpdate())
			continue;
		if (!target.m_framebuffer) {
			using Attachment = renderer::gpu::AttachmentSpecification;
			target.m_framebuffer = renderer::gpu::Framebuffer::create(
					rendering().getDevice(),
					{.size = target.size,
					 .attachments = {{.format = Attachment::Format::Surface, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
					 .samples = 1,
					 .swapChainTarget = false,
					 .debugName = "render_target"});
		}
		auto& camera = view.get<component::Camera>(handle).camera;
		camera.setViewportSize(target.size);
		// A camera far from the floating origin draws relative to its own eye, in double.
		const Entity cameraEntity{handle, &m_scene};
		const math::vec3d eye = getPreciseWorldPosition(cameraEntity);
		m_farView = (eye - m_scene.m_worldOrigin).norm() > g_farViewDistance;
		m_viewOrigin = eye;
		camera.setTransform(drawnWorld(cameraEntity)());
		target.m_framebuffer->bind();
		rendering().getDevice().setClearColor(target.clearColor);
		rendering().getDevice().clear();
		target.m_framebuffer->clearAttachment(1, -1);
		math::mat4 viewRotation = camera.getView();
		viewRotation(0, 3) = 0.0f;
		viewRotation(1, 3) = 0.0f;
		viewRotation(2, 3) = 0.0f;
		m_inverseViewRotation = inverse(
				renderer::toDeviceClipSpace(rendering().getDevice(), camera, camera.getProjection() * viewRotation));
		m_drawingRenderTarget = true;
		mp_drawnTarget = &target;
		m_drawnTargetCamera = handle;
		renderWithStack(camera);
		mp_drawnTarget = nullptr;
		m_drawnTargetCamera = entt::null;
		m_drawingRenderTarget = false;
		m_farView = false;
		target.m_framebuffer->unbind();
		if (target.update == component::RenderTarget::Update::OnRequest && target.m_pendingFrames > 0 && !isLoading())
			--target.m_pendingFrames;
		drawn = true;
	}
	m_inverseViewRotation = mainInverseViewRotation;
	if (drawn && previous != nullptr)
		previous->bind();
}

auto SceneRenderer::warmUp(const Entity& iCamera, renderer::gpu::Framebuffer& iTarget) -> bool {
	OWL_PROFILE_FUNCTION()

	auto* const previous = renderer::gpu::Framebuffer::getBound();
	auto& camera = iCamera.getComponent<component::Camera>().camera;
	camera.setTransform(getCameraTransform(iCamera)());
	iTarget.bind();
	rendering().getDevice().setClearColor({0.f, 0.f, 0.f, 1.f});
	rendering().getDevice().clear();
	iTarget.clearAttachment(1, -1);
	math::mat4 viewRotation = camera.getView();
	for (uint8_t row = 0; row < 3; ++row) viewRotation(row, 3) = 0.f;
	m_inverseViewRotation = inverse(
			renderer::toDeviceClipSpace(rendering().getDevice(), camera, camera.getProjection() * viewRotation));
	// As a render target: neither the temporal history nor the frame time control of the shown scene moves.
	m_drawingRenderTarget = true;
	m_warmingUp = true;
	renderWithStack(camera);
	m_warmingUp = false;
	m_drawingRenderTarget = false;
	ui::HudPass::render(m_scene, m_scene.m_viewportSize, false);
	iTarget.unbind();
	if (previous != nullptr)
		previous->bind();
	return std::ranges::none_of(m_bodies, [](const auto& iBody) -> bool { return iBody.second.atlasBuild != nullptr; });
}

void SceneRenderer::prepareParticleRenderData() {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr)
		return;
	for (const auto [handle, emitter]: m_scene.m_registry.view<component::ParticleEmitter>().each()) {
		if (emitter.m_slot.system)
			rendering().getParticles().prepare(*emitter.m_slot.system, emitter.settings, *mp_renderCamera);
	}
}

void SceneRenderer::renderParticles(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	// The particles and the trails live in the space of the scene: a far view sees them from its eye moved there.
	if (m_farView && mp_renderCamera != nullptr) {
		renderer::Camera sceneSpace = *mp_renderCamera;
		sceneSpace.setTransform(
				math::translate(math::identity<float, 4>(), toFloat(m_viewOrigin - m_scene.m_worldOrigin)) *
				inverse(mp_renderCamera->getView()));
		rendering().getParticles().beginScene(sceneSpace);
	}
	const auto acceptsEffect = [this](const Entity& iEntity) -> bool {
		return m_currentLayerName.empty() || isEffectOfLayer(rendering(), iEntity, m_currentLayerName);
	};
	for (const auto view = m_scene.m_registry.view<component::Transform, component::ParticleEmitter>();
		 const auto handle: view) {
		const Entity entity{handle, &m_scene};
		auto& emitter = view.get<component::ParticleEmitter>(handle);
		if (!emitter.m_slot.system || !m_scene.isEffectivelyVisible(entity, iEditorMode) || !acceptsEffect(entity))
			continue;
		rendering().getParticles().drawSystem(*emitter.m_slot.system, emitter.settings, static_cast<int32_t>(handle));
	}
	for (const auto view = m_scene.m_registry.view<component::Transform, component::Trail>(); const auto handle: view) {
		const Entity entity{handle, &m_scene};
		auto& trail = view.get<component::Trail>(handle);
		if (!trail.enabled || trail.m_points.size() < 2 || !m_scene.isEffectivelyVisible(entity, iEditorMode) ||
			!acceptsEffect(entity))
			continue;
		trail.m_tables = trail.bakeTables();
		rendering().getParticles().drawTrail(
				trail.m_points,
				{.tables = &trail.m_tables, .width = trail.width, .emissive = trail.emissive, .blend = trail.blend},
				static_cast<int32_t>(handle));
	}
}

void SceneRenderer::preparePlanetRenderData() {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr || m_scene.m_registry.view<component::Planet>().empty() ||
		!hasPlanetLayer(rendering()))
		return;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eye = getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	const auto& quality = rendering().getQuality().clamped();
	m_residency.setPolicy({.farPixels = quality.farBodyPixels,
						   .budgetBytes = static_cast<uint64_t>(quality.bodyMemoryMb) * 1024 * 1024});
	const bool resident = m_residency.getPolicy().isEnabled();
	for (const auto [handle, planet]: m_scene.m_registry.view<component::Planet>().each()) {
		const Entity entity{handle, &m_scene};
		if (!m_scene.isEffectivelyVisible(entity, editorMode))
			continue;
		component::syncPlanetRivers(m_scene, entity);
		// A planet whose first surface builds on the workers is drawn once it is built.
		if (!planet.hasSurface())
			continue;
		const auto frame = component::getPlanetFrame(m_scene, entity);
		const auto placement = renderer::placePlanet(planet.settings, frame.centre - eye);
		auto& terrain = planet.getTerrain();
		// Each view reports the size the body covers; the residency of the last update decides what it keeps.
		if (resident) {
			const auto id = static_cast<renderer::ResidencyManager::Id>(entt::to_integral(handle));
			m_residency.report(
					id, getScreenPixels(terrain.getSurface()->getMaxSurfaceRadius(), (frame.centre - eye).norm()),
					m_residencyClock);
			terrain.setFar(m_residency.getResidency(id) == renderer::Residency::Far);
		} else {
			terrain.setFar(false);
		}
		// The terrain is chosen in the planet frame: it turns with the planet.
		terrain.update(rendering(), frame.toLocal(eye), placement.scaledSpace, m_scene.mp_taskScheduler);
	}
}

auto SceneRenderer::getScreenPixels(const double iRadius, const double iDistance) const -> float {
	if (mp_renderCamera == nullptr)
		return 0.f;
	const auto& projection = mp_renderCamera->getProjection();
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const auto height =
			static_cast<double>(bound != nullptr ? bound->getSpecification().size.y() : m_scene.m_viewportSize.y());
	const double scale = static_cast<double>(projection(1, 1)) * height;
	// A perspective projection divides by the distance; inside the sphere it fills the view.
	if (std::abs(projection(3, 3)) < 1e-6f) {
		const double reach = iDistance * iDistance - iRadius * iRadius;
		if (reach <= 0.0)
			return std::numeric_limits<float>::max();
		return static_cast<float>(iRadius / std::sqrt(reach) * scale);
	}
	return static_cast<float>(iRadius * scale);
}

void SceneRenderer::updateResidency() {
	std::erase_if(m_bodies, [this](const auto& iEntry) -> bool {
		return !m_scene.m_registry.valid(iEntry.first) || !m_scene.m_registry.all_of<component::Planet>(iEntry.first);
	});
	m_bodyBytes = 0;
	for (const auto [handle, planet]: m_scene.m_registry.view<component::Planet>().each()) {
		if (!planet.m_runtime.terrain)
			continue;
		const auto& terrain = *planet.m_runtime.terrain;
		auto& body = m_bodies[handle];
		const auto memory = getBodyMemory(handle).value_or(renderer::PlanetMemory{});
		m_bodyBytes += memory.total();
		const auto chunks = terrain.getMemory();
		if (terrain.isFar())
			body.farChunks = chunks.chunks;
		else
			body.fullChunks = chunks.chunks;
		const uint32_t fullSide = terrain.getFullReliefSide();
		const uint64_t fullBytes = renderer::getPlanetReliefBytes(fullSide) + body.atlases +
								   std::max(body.fullChunks, chunks.chunks) + memory.heights + memory.scatter;
		const uint64_t farBytes = renderer::getPlanetReliefBytes(std::min(fullSide, renderer::g_planetReliefFarSide)) +
								  (body.farChunks > 0 ? body.farChunks : chunks.roots) + memory.heights;
		const auto id = static_cast<renderer::ResidencyManager::Id>(entt::to_integral(handle));
		m_residency.setBytes(id, fullBytes, farBytes);
		// A change of residency is logged with the bytes before it and, once settled, after it.
		const auto residency = m_residency.getResidency(id);
		if (residency != body.residency) {
			body.residency = residency;
			body.settleFrames = 1;
			body.bytesBefore = body.bytes;
		} else if (body.settleFrames > g_residencySettleFrames) {
			body.settleFrames = 0;
			OWL_CORE_INFO("Residency: '{}' {}, {:.1f} to {:.1f} MB (relief {:.1f}, chunks {:.1f}, atlases {:.1f}).",
						  Entity(handle, &m_scene).getName(), residency == renderer::Residency::Far ? "far" : "near",
						  toMegabytes(body.bytesBefore), toMegabytes(memory.total()), toMegabytes(memory.relief),
						  toMegabytes(memory.chunks), toMegabytes(memory.atlases))
		}
		if (body.settleFrames > 0)
			++body.settleFrames;
		body.bytes = memory.total();
	}
	m_residency.update(m_residencyClock);
}

auto SceneRenderer::getBodyMemory(const entt::entity iPlanet) const -> std::optional<renderer::PlanetMemory> {
	const auto* planet = m_scene.m_registry.try_get<component::Planet>(iPlanet);
	if (planet == nullptr || !planet->m_runtime.terrain)
		return std::nullopt;
	const auto& terrain = *planet->m_runtime.terrain;
	const auto chunks = terrain.getMemory();
	renderer::PlanetMemory memory{.relief = chunks.relief, .chunks = chunks.chunks, .far = terrain.isFar()};
	if (const auto found = m_bodies.find(iPlanet); found != m_bodies.end() && !found->second.atlasesReleased)
		memory.atlases = found->second.atlases;
	if (const auto& surface = terrain.getSurface(); surface) {
		const auto& heights = surface->getHeights();
		memory.heights = heights.values.size() * sizeof(float) + heights.packed.size() * sizeof(uint16_t);
		memory.scatter = surface->getScatterCache().getBytes();
	}
	return memory;
}

auto SceneRenderer::getResidencyStats() const -> renderer::ResidencyStats {
	auto stats = m_residency.getStats();
	stats.residentBytes = m_bodyBytes;
	return stats;
}

auto SceneRenderer::getPlanetSuns(const Entity& iPlanet, const math::vec3d& iCentre, const bool iEditorMode) const
		-> std::array<std::optional<renderer::PlanetSun>, 2> {
	const auto toSun = [this, &iPlanet, &iCentre](const Entity& iLight) -> renderer::PlanetSun {
		const auto seen = component::getStarLight(iLight, iCentre);
		const math::vec3 direction = toFloat(seen.toLight);
		// A star is eclipsed as the planet sees it, a plain directional light as the eye does.
		const float visibility = seen.star ? getSunVisibilityFrom(iCentre, direction, seen.angularRadius,
																  static_cast<entt::entity>(iPlanet))
										   : getSunVisibility(direction, seen.angularRadius);
		return {.toSun = direction, .illuminance = seen.illuminance * visibility};
	};
	std::array<std::optional<renderer::PlanetSun>, 2> suns;
	const Entity chosen = component::getPlanetSun(iPlanet, iEditorMode);
	if (!chosen)
		return suns;
	if (iPlanet.getComponent<component::Planet>().sun == chosen.getUUID()) {
		suns[0] = toSun(chosen);
		return suns;
	}
	std::array<std::pair<Entity, float>, 2> brightest{std::pair{Entity{}, -1.f}, std::pair{Entity{}, -1.f}};
	for (const auto [handle, light]: m_scene.m_registry.view<component::Light>().each()) {
		const Entity entity{handle, &m_scene};
		if (!light.enabled || light.type != component::Light::Type::Directional ||
			!m_scene.isEffectivelyVisible(entity, iEditorMode))
			continue;
		const float brightness = component::getBrightness(component::getStarLight(entity, iCentre));
		if (brightness > brightest[0].second) {
			brightest[1] = brightest[0];
			brightest[0] = {entity, brightness};
		} else if (brightness > brightest[1].second) {
			brightest[1] = {entity, brightness};
		}
	}
	suns[0] = toSun(brightest[0].first);
	if (brightest[1].first && brightest[1].second > component::g_starLightThreshold * brightest[0].second)
		suns[1] = toSun(brightest[1].first);
	return suns;
}

auto SceneRenderer::getViewOrigin() const -> const math::vec3d& {
	return m_farView ? m_viewOrigin : m_scene.m_worldOrigin;
}

auto SceneRenderer::getPreciseWorldPosition(const Entity& iEntity) const -> math::vec3d {
	return m_scene.getEntityWorldPosition(iEntity);
}

auto SceneRenderer::drawnWorld(const Entity& iEntity) const -> math::Transform {
	const auto* hierarchy = m_scene.m_registry.try_get<component::Hierarchy>(static_cast<entt::entity>(iEntity));
	const bool child = hierarchy != nullptr && hierarchy->parentId != core::UUID{0};
	if (!m_farView && !child)
		return m_scene.getWorldTransform(iEntity);
	return worldRelativeTo(iEntity, getViewOrigin());
}

auto SceneRenderer::worldRelativeTo(const Entity& iEntity, const math::vec3d& iOrigin) const -> math::Transform {
	const auto [columns, place] = m_scene.composeWorldInDouble(iEntity);
	const math::vec3d drawn = place - iOrigin;
	math::mat4 world = math::identity<float, 4>();
	for (size_t row = 0; row < 3; ++row) {
		for (size_t column = 0; column < 3; ++column) world(row, column) = static_cast<float>(columns[column][row]);
		world(row, 3) = static_cast<float>(drawn[row]);
	}
	return math::Transform{world};
}

auto SceneRenderer::getCullingViewProjection(const math::mat4& iViewProjection) const -> math::mat4 {
	if (!m_farView)
		return iViewProjection;
	return iViewProjection * math::translate(math::identity<float, 4>(), toFloat(m_scene.m_worldOrigin - m_viewOrigin));
}

void SceneRenderer::renderPlanets(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr)
		return;
	const renderer::PlanetSun fallback = getLayerSun(mp_currentLayer);
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eyeLocal = toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	const math::vec3d eye = getViewOrigin() + eyeLocal;
	if (!rendering().get3D().isShadowPass()) {
		const auto& layers = rendering().getRenderStack().getLayers();
		const auto found = std::ranges::find_if(
				layers, [this](const auto& iLayer) -> bool { return iLayer.get() == mp_currentLayer; });
		const auto index = static_cast<size_t>(std::distance(layers.begin(), found));
		if (found != layers.end() && index < m_cloudTargets.size())
			rendering().getPlanet().setCloudComposite(m_cloudTargets[index].colorTexture,
													  m_cloudTargets[index].depthTexture);
		else
			rendering().getPlanet().setCloudComposite(nullptr, nullptr);
	}
	const double sharedScale = getScaledSpaceScale(eye, iEditorMode);
	// One planet a draw sends its atlases to the GPU: several done at once do not add up in one frame.
	uint32_t atlasUploads = 1;
	for (const auto [handle, planet]: m_scene.m_registry.view<component::Planet>().each()) {
		const Entity entity{handle, &m_scene};
		if (!m_scene.isEffectivelyVisible(entity, iEditorMode) ||
			(!m_currentLayerName.empty() && !isPlanetOfLayer(rendering(), entity, m_currentLayerName)) ||
			!planet.m_runtime.terrain || !planet.m_runtime.terrain->getSurface())
			continue;
		const auto frame = component::getPlanetFrame(m_scene, entity);
		const auto placement = renderer::placePlanet(planet.settings, frame.centre - eye, sharedScale);
		const auto& settings = planet.m_runtime.terrain->getSurface()->getSettings();
		renderer::PlanetDrawParams params{.settings = &settings,
										  .placement = placement,
										  .eye = eyeLocal,
										  .axisX = frame.axisX,
										  .axisY = frame.axisY,
										  .axisZ = frame.axisZ,
										  .entityId = static_cast<int32_t>(handle),
										  .shellTextures = {},
										  .time = m_scene.m_materialSeconds,
										  .nightTexture = nullptr,
										  .overlayTexture = nullptr,
										  .layerAtlas = nullptr,
										  .normalAtlas = nullptr};
		if (recordsMotions())
			m_motions.record(params.entityId, {.axisX = frame.axisX * placement.scale,
											   .axisY = frame.axisY * placement.scale,
											   .axisZ = frame.axisZ * placement.scale,
											   .position = placement.center});
		params.cloudSteps = rendering().getQuality().clamped().volumeSteps;
		params.frameSize = m_scene.m_viewportSize;
		if (const auto* air = m_scene.m_registry.try_get<component::Atmosphere>(handle); air != nullptr)
			params.shellWindSpin = component::cloudWindSpins(*air, settings, frame.axisY);
		loadPlanetTextures(rendering(), settings, params);
		auto& body = m_bodies[handle];
		if (planet.m_runtime.terrain->isFar()) {
			// A far body draws no layer texture (they fade out within a few kilometres of the ground).
			body.atlasesReleased = true;
			planet.m_runtime.layerAtlas.reset();
			planet.m_runtime.normalAtlas.reset();
			planet.m_runtime.atlasKey.clear();
		} else {
			preparePlanetAtlases(rendering(), planet, settings, params, body, m_scene.mp_taskScheduler, atlasUploads);
		}
		const auto suns = getPlanetSuns(entity, frame.centre, iEditorMode);
		rendering().getPlanet().setSun(suns[0].value_or(fallback));
		rendering().getPlanet().setSecondSun(
				suns[1].value_or(renderer::PlanetSun{.toSun = {0.f, 1.f, 0.f}, .illuminance = {0.f, 0.f, 0.f}}));
		// The eye on or near the planet sees the eclipses of its own ground; farther away, the planet sees its own.
		if ((frame.centre - eye).norm() > 2. * planet.settings.radius) {
			for (size_t index = 0; index < std::min<size_t>(m_starLights.size(), 3); ++index) {
				const Entity star{m_starLights[index], &m_scene};
				const auto seen = component::getStarLight(star, frame.centre);
				params.starsSeen[index] =
						getSunVisibilityFrom(frame.centre, toFloat(seen.toLight), seen.angularRadius, handle);
			}
		}
		rendering().getPlanet().drawPlanet(*planet.m_runtime.terrain, params);
	}
}

void SceneRenderer::applyAirVeil(const bool iEditorMode) {
	auto& renderer3D = rendering().get3D();
	if (mp_renderCamera == nullptr || renderer3D.isShadowPass())
		return;
	const auto view = m_scene.m_registry.view<const component::Planet>();
	if (view.empty())
		return;
	const math::vec3d eye = getViewOrigin() + toDoubleVector(renderer3D.getEyePosition());
	const auto& layers = rendering().getRenderStack().getLayers();
	entt::entity chosen = entt::null;
	size_t chosenLayer = 0;
	double lowest = std::numeric_limits<double>::max();
	for (const auto [handle, planet]: view.each()) {
		if (!planet.m_runtime.terrain || !planet.m_runtime.terrain->getSurface())
			continue;
		const auto& settings = planet.m_runtime.terrain->getSurface()->getSettings();
		const Entity entity{handle, &m_scene};
		if (!settings.atmosphereVeilObjects || !settings.atmosphereContinuous || !settings.atmosphere ||
			settings.atmosphereHeight <= 0.f || !m_scene.isEffectivelyVisible(entity, iEditorMode))
			continue;
		const math::vec3d fromEye = component::getPlanetFrame(m_scene, entity).centre - eye;
		// A body in scaled space stands elsewhere than where it is drawn, its shell too.
		if (renderer::placePlanet(planet.settings, fromEye).scaledSpace)
			continue;
		const double above = fromEye.norm() - settings.radius - static_cast<double>(settings.atmosphereHeight);
		if (above >= lowest)
			continue;
		const auto layer = std::ranges::find_if(layers, [this, &entity, iEditorMode](const auto& iLayer) -> bool {
			return isPlanetOfLayer(rendering(), entity, iLayer->getName()) && !isLayerSkipped(*iLayer, iEditorMode);
		});
		if (layer == layers.end())
			continue;
		chosen = handle;
		chosenLayer = static_cast<size_t>(std::distance(layers.begin(), layer));
		lowest = above;
	}
	if (chosen == entt::null)
		return;
	const Entity entity{chosen, &m_scene};
	const auto& settings = view.get<const component::Planet>(chosen).m_runtime.terrain->getSurface()->getSettings();
	const math::vec3d centre = component::getPlanetFrame(m_scene, entity).centre;
	const auto sun = getPlanetSuns(entity, centre, iEditorMode)[0].value_or(getLayerSun(layers[chosenLayer].get()));
	const auto air = renderer::getPlanetAir(settings);
	const auto current = std::ranges::find_if(
			layers, [this](const auto& iLayer) -> bool { return iLayer.get() == mp_currentLayer; });
	const bool shellAfter = std::distance(layers.begin(), current) < static_cast<std::ptrdiff_t>(chosenLayer);
	renderer3D.setAirVeil({.centre = toFloat(centre - eye),
						   .shape = air.shape,
						   .scattering = air.scattering,
						   .toSun = sun.toSun,
						   .sunlight = sun.illuminance * settings.scatteringIntensity,
						   .shellAfter = shellAfter});
}

void SceneRenderer::readWorldInputs(renderer::RenderGraph::PassBuilder& ioBuilder) const {
	readShadowTargets(ioBuilder);
	for (const auto& capture: m_probeCaptures) {
		ioBuilder.read(capture.chainTargets.front());
		for (const auto& target: capture.filterTargets) ioBuilder.read(target);
	}
	if (m_occlusionToken.isValid())
		ioBuilder.read(m_occlusionToken);
	for (const auto& plasma: m_plasmas) ioBuilder.read(plasma.shape);
}

void SceneRenderer::recordEditorPasses(renderer::RenderGraph& ioGraph,
									   const renderer::RenderGraph::Resource iSceneColor, const bool iEditorMode) {
	using Graph = renderer::RenderGraph;
	const auto writeScene = [iSceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iSceneColor); };
	const auto writeSceneReadShadows = [this, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
		ioBuilder.write(iSceneColor);
		readWorldInputs(ioBuilder);
	};
	const auto& layers = rendering().getRenderStack().getLayers();
	// The editor composite is one world-space 2D pass drawing every entity.
	ioGraph.addPass("editor composite", writeScene, [this](const Graph::PassContext&) -> void {
		renderer::Renderer2DLayer composite{"editor"};
		m_currentLayerName.clear();
		m_currentLayerIsFirst = true;
		mp_currentLayer = nullptr;
		composite.onBeginFrame(rendering(), *mp_renderCamera);
		composite.onRender(rendering(), m_scene);
		render();
		composite.onEndFrame(rendering());
	});
	if (!iEditorMode)
		return;
	// The editor composite above is 2D-only: the 3D voxel and mesh layers draw as passes of their own.
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		const std::string_view type{layer->getTypeKey()};
		if (!isWorldLayerType(type) || !layerHasContent(layer->getName()))
			continue;
		if (type == "RendererPlanet" && hasMarchedClouds(layer->getName(), iEditorMode))
			recordCloudPasses(ioGraph, index);
		ioGraph.addPass(
				layer->getName(),
				[this, index, &writeSceneReadShadows](Graph::PassBuilder& ioBuilder) -> void {
					writeSceneReadShadows(ioBuilder);
					readCloudTargets(ioBuilder, index);
				},
				[this, index](const Graph::PassContext& iContext) -> void {
					useShadowMaps(iContext);
					const auto& stackLayer = rendering().getRenderStack().getLayers()[index];
					stackLayer->setViewport(m_scene.m_viewportSize);
					stackLayer->onBeginFrame(rendering(), *mp_renderCamera);
					m_currentLayerName = stackLayer->getName();
					m_currentLayerIsFirst = index == 0;
					mp_currentLayer = stackLayer.get();
					if (const std::string_view layerType{stackLayer->getTypeKey()}; layerType == "RendererVoxel")
						renderVoxelWorlds(true);
					else if (layerType == "RendererParticles")
						renderParticles(true);
					else if (layerType == "RendererPlanet")
						renderPlanets(true);
					else {
						applyAirVeil(true);
						renderMeshes(true);
					}
					stackLayer->onEndFrame(rendering());
					m_currentLayerName.clear();
					m_currentLayerIsFirst = true;
					mp_currentLayer = nullptr;
				});
	}
}

void SceneRenderer::bindSceneBehind(const renderer::RenderGraph::PassContext& iContext, const size_t iIndex) {
	if (m_sceneBehind[iIndex].isValid())
		rendering().get3D().setSceneTextures(iContext.getTexture(m_sceneBehind[iIndex]),
											 iContext.getTexture(m_softParticleDepth));
}

auto SceneRenderer::isLayerSkipped(const renderer::RenderLayer& iLayer, const bool iEditorMode) const -> bool {
	// The raycaster casts from the scene camera: the editor never draws it.
	if (iEditorMode && std::string_view{iLayer.getTypeKey()} == "RendererRaycast")
		return true;
	if (!layerHasContent(iLayer.getName()))
		return true;
	if (mp_drawnTarget != nullptr)
		return !mp_drawnTarget->drawsLayer(iLayer.getName());
	return isLayerIsolated(iLayer.getName());
}

void SceneRenderer::recordSceneBehindPass(renderer::RenderGraph& ioGraph, const size_t iIndex,
										  const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	m_sceneBehind[iIndex] = ioGraph.createTarget("scene behind", Graph::TargetFormat::Linear,
												 isInReducedRun(iIndex) ? getReducedSize() : math::vec2ui{0, 0});
	ioGraph.addPass(
			"scene behind",
			[this, iIndex, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.write(m_sceneBehind[iIndex]);
				ioBuilder.read(iSceneColor);
			},
			[this, iSceneColor](const Graph::PassContext& iContext) -> void {
				const auto scene = iContext.getTexture(iSceneColor);
				const auto size = iContext.getFramebuffer(iSceneColor)->getSpecification().size;
				rendering().getPixelArt().draw({.color = scene,
												.depth = scene,
												.size = size,
												.frameSize = size,
												.settings = {},
												.smooth = false,
												.cover = true,
												.copyScene = true,
												.coverRank = 0});
			});
}

void SceneRenderer::recordEffectDepth(renderer::RenderGraph& ioGraph, const bool iEditorMode,
									  const bool iSceneReaders) {
	using Graph = renderer::RenderGraph;
	if ((iEditorMode || !hasSoftParticles()) && !hasDecals() && !hasVolumes() && m_plasmas.empty() && !iSceneReaders)
		return;
	// Every 3D layer drawn into one target: the effects read a copy of its depth, taken in the world passes.
	const EffectDepth source = selectEffectDepth(iEditorMode);
	const Graph::Resource effect =
			ioGraph.createTarget("effect depth", Graph::TargetFormat::Depth,
								 source == EffectDepth::Reduced ? getReducedSize() : math::vec2ui{0, 0});
	m_effectDepthFromScene = source != EffectDepth::Drawn;
	m_softParticleDepth = m_effectDepthFromScene ? Graph::getDepth(effect) : effect;
	if (m_effectDepthFromScene)
		ioGraph.addPass(
				"effect depth", [effect](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(effect); },
				[](const Graph::PassContext&) -> void {});
	else
		ioGraph.addPass(
				"effect depth", [effect](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(effect); },
				[this](const Graph::PassContext&) -> void { renderShadowCasters(*mp_renderCamera); });
}

void SceneRenderer::runStackLayer(const renderer::RenderGraph::PassContext& iContext, const size_t iIndex) {
	const auto& stackLayer = rendering().getRenderStack().getLayers()[iIndex];
	stackLayer->setViewport(m_scene.m_viewportSize);
	stackLayer->onBeginFrame(rendering(), *mp_renderCamera);
	m_currentLayerName = stackLayer->getName();
	m_currentLayerIsFirst = iIndex == 0;
	mp_currentLayer = stackLayer.get();
	stackLayer->onRender(rendering(), m_scene);
	if (!stackLayer->drawsOwnEntities())
		render();
	if (m_softParticleDepth.isValid() && std::string_view{stackLayer->getTypeKey()} == "RendererMesh")
		queueEffects(iContext);
	stackLayer->onEndFrame(rendering());
	if (m_softParticleDepth.isValid() && std::string_view{stackLayer->getTypeKey()} == "RendererMesh")
		renderDecals(iContext.getTexture(m_softParticleDepth));
}

void SceneRenderer::drawWorldLayer(const renderer::RenderGraph::PassContext& iContext, const size_t iIndex) {
	const auto& stackLayer = rendering().getRenderStack().getLayers()[iIndex];
	const std::string_view layerType{stackLayer->getTypeKey()};
	if (isThreeDLayerType(layerType))
		useShadowMaps(iContext);
	if (layerType == "RendererParticles" && m_softParticleDepth.isValid()) {
		copyEffectDepth(iContext);
		rendering().getParticles().setSceneDepth(iContext.getTexture(m_softParticleDepth));
	}
	// A mesh layer reads the depth of the layers before, then its own once its opaque meshes are drawn.
	if (layerType == "RendererMesh" && m_effectDepthFromScene)
		copyEffectDepth(iContext);
	if (layerType == "RendererPlanet")
		rendering().getPlanet().setLiquidsDeferred(m_liquidPasses[iIndex].kept);
	if (m_liquidPasses[iIndex].drawn || (layerType == "RendererMesh" && m_effectDepthFromScene))
		rendering().getMesh().setAfterOpaque([this, &iContext]() -> void {
			drawSceneLiquids(iContext);
			copyEffectDepth(iContext);
		});
	bindSceneBehind(iContext, iIndex);
	m_polylinesAfterComposite = isInReducedRun(iIndex);
	runStackLayer(iContext, iIndex);
	m_polylinesAfterComposite = false;
	rendering().getMesh().setAfterOpaque({});
	rendering().getPlanet().setLiquidsDeferred(false);
	rendering().getParticles().setSceneDepth(nullptr);
	rendering().get3D().setSceneTextures(nullptr, nullptr);
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
}

void SceneRenderer::recordWorldPasses(renderer::RenderGraph& ioGraph,
									  const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const auto writeScene = [iSceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iSceneColor); };
	const auto writeSceneReadShadows = [this, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
		ioBuilder.write(iSceneColor);
		readWorldInputs(ioBuilder);
	};
	const auto& layers = rendering().getRenderStack().getLayers();
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	for (auto& clouds: m_cloudTargets) clouds = {};
	if (layers.empty() || (editorMode && getSelfDrawnLayer() == nullptr && !hasDepthTested2DLayer())) {
		recordEditorPasses(ioGraph, iSceneColor, editorMode);
		return;
	}
	rendering().get2D().resetStats();
	m_softParticleDepth = {};
	m_msaaChain = {};
	m_msaaBlendedDepths.clear();
	const bool sceneReaders = hasSceneReaders();
	m_sceneBehind.assign(layers.size(), {});
	m_effectDepthFromScene = false;
	m_reducedRuns.clear();
	m_liquidPasses.assign(layers.size(), {});
	m_liquidScene = {};
	std::optional<size_t> openRun;
	bool sceneDrawn = false;
	recordEffectDepth(ioGraph, editorMode, sceneReaders);
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		if (isLayerSkipped(*layer, editorMode))
			continue;
		const std::string_view type{layer->getTypeKey()};
		const auto& quality = rendering().getQuality();
		const WorldPass pass = selectWorldPass({.threeD = isThreeDLayerType(type),
												.editorMode = editorMode,
												.pixelArt = layer->getPixelArt().isActive(),
												.renderScale = quality.renderScale,
												.msaaSamples = getFrameSamples(),
												.effectDepth = m_softParticleDepth.isValid(),
												.particles = type == "RendererParticles"});
		// Consecutive layers at the render scale share one reduced target, composited before the next other layer.
		if (pass == WorldPass::Scaled) {
			if (!openRun)
				openRun = openReducedRun(ioGraph, iSceneColor, sceneDrawn);
			m_reducedRuns[*openRun].layers.push_back(index);
		} else if (openRun) {
			closeReducedRun(ioGraph, *openRun, iSceneColor);
			openRun.reset();
		}
		sceneDrawn = true;
		const Graph::Resource drawn = openRun ? m_reducedRuns[*openRun].color : iSceneColor;
		if (sceneReaders && type == "RendererMesh")
			recordSceneBehindPass(ioGraph, index, drawn);
		if (type == "RendererPlanet" && pass != WorldPass::PixelArt && hasNearLiquids(layer->getName(), editorMode))
			recordLiquidScene(ioGraph, index, sceneReaders || pass == WorldPass::Msaa, pass == WorldPass::Msaa);
		// Two pointer-sized captures at most: the body stays in the small buffer of `std::function`, no allocation.
		const auto body = [this, index](const Graph::PassContext& iContext) -> void {
			drawWorldLayer(iContext, index);
		};
		const auto writeSceneReadSoftDepth = [this, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
			ioBuilder.write(iSceneColor);
			ioBuilder.read(m_softParticleDepth);
		};
		const auto writeDrawnReadShadowsAndDepth = [this, drawn](Graph::PassBuilder& ioBuilder) -> void {
			ioBuilder.write(drawn);
			readWorldInputs(ioBuilder);
			if (m_softParticleDepth.isValid())
				ioBuilder.read(m_softParticleDepth);
		};
		if (type == "RendererPlanet" && hasMarchedClouds(layer->getName(), editorMode))
			recordCloudPasses(ioGraph, index);
		const auto withClouds = [this, index](const auto& iSetup) -> auto {
			return [this, index, &iSetup](Graph::PassBuilder& ioBuilder) -> void {
				iSetup(ioBuilder);
				readCloudTargets(ioBuilder, index);
				if (m_sceneBehind[index].isValid())
					ioBuilder.read(m_sceneBehind[index]);
				if (m_liquidPasses[index].drawn) {
					ioBuilder.read(m_liquidScene);
					ioBuilder.read(Graph::getDepth(m_liquidScene));
				}
			};
		};
		switch (pass) {
			case WorldPass::PixelArt:
				recordPixelArtPasses(ioGraph, index, iSceneColor);
				break;
			case WorldPass::Msaa:
				recordMsaaPasses(ioGraph, index, iSceneColor);
				break;
			case WorldPass::Scaled:
			case WorldPass::ShadowsAndDepth:
				ioGraph.addPass(layer->getName(), withClouds(writeDrawnReadShadowsAndDepth), body);
				break;
			case WorldPass::Shadows:
				ioGraph.addPass(layer->getName(), withClouds(writeSceneReadShadows), body);
				break;
			case WorldPass::SoftDepth:
				ioGraph.addPass(layer->getName(), withClouds(writeSceneReadSoftDepth), body);
				break;
			case WorldPass::Plain:
				ioGraph.addPass(layer->getName(), withClouds(writeScene), body);
				break;
		}
	}
	if (openRun)
		closeReducedRun(ioGraph, *openRun, iSceneColor);
}

auto SceneRenderer::hasNearLiquids(const std::string& iLayer, const bool iEditorMode) const -> bool {
	if (rendering().getQuality().liquidDetail == 0 || mp_renderCamera == nullptr)
		return false;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eye = getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	const auto view = m_scene.m_registry.view<const component::Planet>();
	return std::ranges::any_of(view, [&](const entt::entity iHandle) -> bool {
		const auto& terrain = view.get<const component::Planet>(iHandle).m_runtime.terrain;
		const Entity entity{iHandle, &m_scene};
		return terrain && terrain->getSurface() && terrain->getSurface()->hasLiquidMeshes() &&
			   m_scene.isEffectivelyVisible(entity, iEditorMode) && isPlanetOfLayer(rendering(), entity, iLayer) &&
			   (component::getPlanetFrame(m_scene, entity).centre - eye).norm() <
					   terrain->getSurface()->getMaxSurfaceRadius() + renderer::RendererPlanet::g_liquidSceneDistance;
	});
}

void SceneRenderer::recordLiquidScene(renderer::RenderGraph& ioGraph, const size_t iIndex, const bool iInPlace,
									  const bool iMultisampled) {
	using Graph = renderer::RenderGraph;
	const auto& layers = rendering().getRenderStack().getLayers();
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	// The meshes drawn next in the same target show in the liquids, unless their materials read the scene before them.
	size_t drawn = iIndex;
	for (size_t next = iIndex + 1; !iInPlace && next < layers.size(); ++next) {
		if (isLayerSkipped(*layers[next], editorMode))
			continue;
		if (std::string_view{layers[next]->getTypeKey()} == "RendererMesh" && !layers[next]->getPixelArt().isActive())
			drawn = next;
		break;
	}
	m_liquidPasses[iIndex].kept = true;
	m_liquidPasses[drawn].drawn = true;
	if (m_liquidScene.isValid())
		return;
	m_liquidScene = ioGraph.createTarget("liquid scene", Graph::TargetFormat::Linear,
										 isInReducedRun(iIndex) ? getReducedSize() : math::vec2ui{0, 0});
	// Filled by `drawSceneLiquids`, in the pass that reads it; the depth of a multisampled target cannot be copied.
	const Graph::Resource before = iMultisampled ? m_msaaChain : Graph::Resource{};
	ioGraph.addPass(
			"liquid scene",
			[this, before](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.write(m_liquidScene);
				ioBuilder.read(before);
			},
			[this, before, iIndex, iMultisampled](const Graph::PassContext& iContext) -> void {
				if (!iMultisampled)
					return;
				rendering().getPlanet().setLiquidsHidden(true);
				renderLayerDepth(iIndex, DepthKind::Opaque, before.isValid() ? iContext.getTexture(before) : nullptr,
								 iContext.getSize());
				rendering().getPlanet().setLiquidsHidden(false);
			});
}

void SceneRenderer::drawSceneLiquids(const renderer::RenderGraph::PassContext& iContext) const {
	auto& planet = rendering().getPlanet();
	if (!m_liquidScene.isValid() || !planet.hasDeferredLiquids())
		return;
	auto* const scene = renderer::gpu::Framebuffer::getBound();
	auto* const copy = iContext.getFramebuffer(m_liquidScene);
	if (scene == nullptr || copy == nullptr || scene->getSpecification().size != copy->getSpecification().size) {
		planet.drawLiquids(nullptr, nullptr);
		return;
	}
	const auto depth = iContext.getTexture(renderer::RenderGraph::getDepth(m_liquidScene));
	if (scene->getSpecification().samples > 1) {
		// Unbinding resolves the colour drawn so far.
		scene->unbind();
		scene->bind();
		planet.drawLiquids(scene->getAttachmentTexture(0), depth);
		return;
	}
	scene->copyAttachment(0, *copy);
	scene->copyAttachment(renderer::RenderGraph::g_depthAttachment, *copy);
	planet.drawLiquids(iContext.getTexture(m_liquidScene), depth);
}

void SceneRenderer::copyEffectDepth(const renderer::RenderGraph::PassContext& iContext) const {
	if (!m_effectDepthFromScene)
		return;
	auto* const scene = renderer::gpu::Framebuffer::getBound();
	auto* const effect = iContext.getFramebuffer(m_softParticleDepth);
	// A layer drawn at the frame size reads the depth the reduced layers left.
	if (scene != nullptr && effect != nullptr && scene != effect &&
		scene->getSpecification().size == effect->getSpecification().size)
		scene->copyAttachment(renderer::RenderGraph::g_depthAttachment, *effect);
}

auto SceneRenderer::selectEffectDepth(const bool iEditorMode) const -> EffectDepth {
	const auto& quality = rendering().getQuality();
	size_t runs = 0;
	bool inRun = false;
	for (const auto& layer: rendering().getRenderStack().getLayers()) {
		if (isLayerSkipped(*layer, iEditorMode))
			continue;
		const auto pass = selectWorldPass({.threeD = isThreeDLayerType(layer->getTypeKey()),
										   .editorMode = iEditorMode,
										   .pixelArt = layer->getPixelArt().isActive(),
										   .renderScale = quality.renderScale,
										   .msaaSamples = getFrameSamples(),
										   .effectDepth = false,
										   .particles = false});
		if (pass == WorldPass::PixelArt || pass == WorldPass::Msaa)
			return EffectDepth::Drawn;
		const bool reduced = pass == WorldPass::Scaled;
		runs += reduced && !inRun ? 1 : 0;
		inRun = reduced;
	}
	if (runs == 0)
		return EffectDepth::Scene;
	return runs == 1 ? EffectDepth::Reduced : EffectDepth::Drawn;
}

auto SceneRenderer::hasSceneReaders() const -> bool {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const auto view = m_scene.m_registry.view<const component::MeshRenderer>();
	return std::ranges::any_of(view, [this, &view, editorMode](const entt::entity iHandle) -> bool {
		const auto& meshRenderer = view.get<const component::MeshRenderer>(iHandle);
		return std::ranges::any_of(meshRenderer.materials,
								   [](const component::MeshRenderer::MaterialSlot& iSlot) -> bool {
									   return iSlot.resolved && iSlot.resolved->getProgram() &&
											  iSlot.resolved->getProgram()->readsScene;
								   }) &&
			   m_scene.isEffectivelyVisible(Entity{iHandle, &m_scene}, editorMode);
	});
}

auto SceneRenderer::hasDecals() const -> bool {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const auto view = m_scene.m_registry.view<const component::Decal>();
	return std::ranges::any_of(view, [this, &view, editorMode](const entt::entity iHandle) -> bool {
		return view.get<const component::Decal>(iHandle).enabled &&
			   m_scene.isEffectivelyVisible(Entity{iHandle, &m_scene}, editorMode);
	});
}

void SceneRenderer::renderDecals(const shared<renderer::gpu::Texture2D>& iDepth) {
	OWL_PROFILE_FUNCTION()

	if (!iDepth || mp_renderCamera == nullptr)
		return;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const math::mat4 inverseViewProjection = inverse(renderer::toDeviceClipSpace(
			rendering().getDevice(), *mp_renderCamera, mp_renderCamera->getViewProjection()));
	for (const auto view = m_scene.m_registry.view<component::Transform, component::Decal>(); const auto handle: view) {
		const auto& decal = view.get<component::Decal>(handle);
		const Entity entity{handle, &m_scene};
		if (!decal.enabled || !m_scene.isEffectivelyVisible(entity, editorMode) ||
			!isRoutedToLayer(rendering(), entity, m_currentLayerName, "RendererMesh"))
			continue;
		rendering().getDecal().draw({.sceneDepth = iDepth,
									 .image = decal.texture,
									 .inverseViewProjection = inverseViewProjection,
									 .model = drawnWorld(entity)(),
									 .tint = decal.tint,
									 .depthFade = decal.depthFade,
									 .angleFade = decal.angleFade,
									 .frameSize = frameSize,
									 .entityId = static_cast<int32_t>(handle)});
	}
}

auto SceneRenderer::hasVolumes() const -> bool {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const auto view = m_scene.m_registry.view<const component::Volume>();
	return std::ranges::any_of(view, [this, &view, editorMode](const entt::entity iHandle) -> bool {
		return view.get<const component::Volume>(iHandle).enabled &&
			   m_scene.isEffectivelyVisible(Entity{iHandle, &m_scene}, editorMode);
	});
}

void SceneRenderer::queueVolumes(const shared<renderer::gpu::Texture2D>& iDepth) {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr || m_scene.m_registry.view<component::Volume>().empty())
		return;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const math::mat4 inverseViewProjection = inverse(renderer::toDeviceClipSpace(
			rendering().getDevice(), *mp_renderCamera, mp_renderCamera->getViewProjection()));
	const math::vec4 eye = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	auto& pass = rendering().getVolume();
	pass.setSteps(rendering().getQuality().clamped().volumeSteps);
	pass.begin(iDepth, inverseViewProjection, math::vec3{eye.x(), eye.y(), eye.z()}, frameSize);
	for (const auto view = m_scene.m_registry.view<component::Transform, component::Volume>();
		 const auto handle: view) {
		const auto& volume = view.get<component::Volume>(handle);
		const Entity entity{handle, &m_scene};
		if (!volume.enabled || !m_scene.isEffectivelyVisible(entity, editorMode) ||
			!isRoutedToLayer(rendering(), entity, m_currentLayerName, "RendererMesh"))
			continue;
		pass.queue({.look = &volume.look,
					.model = drawnWorld(entity)(),
					.noiseOffset = volume.m_runtime.drift,
					.texture = volume.texture,
					.grid = volume.m_runtime.grid.get(),
					.entityId = static_cast<int32_t>(handle)});
	}
}

void SceneRenderer::queueEffects(const renderer::RenderGraph::PassContext& iContext) {
	const auto depth = iContext.getTexture(m_softParticleDepth);
	queueVolumes(depth);
	if (m_plasmas.empty() || mp_renderCamera == nullptr)
		return;
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::mat4 camera = inverse(mp_renderCamera->getView());
	auto& pass = rendering().getPlasma();
	pass.begin({.sceneDepth = depth,
				.relativeViewProjection = renderer::toDeviceClipSpace(
						rendering().getDevice(), *mp_renderCamera,
						mp_renderCamera->getProjection() * renderer::cameraRelativeView(mp_renderCamera->getView())),
				.eye = {camera(0, 3), camera(1, 3), camera(2, 3)},
				.frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize,
				.seconds = m_frameAccessibility.reducedMotion
								   ? 0.f
								   : static_cast<float>(std::fmod(m_scene.m_materialSeconds, 1200.0)),
				.steps = rendering().getQuality().clamped().volumeSteps});
	for (const auto& draw: m_plasmas) {
		if (isRoutedToLayer(rendering(), Entity{draw.handle, &m_scene}, m_currentLayerName, "RendererMesh"))
			pass.queue({.look = &draw.glow->look,
						.flow = &draw.flow,
						.shape = iContext.getTexture(draw.shape),
						.strength = draw.strength,
						.entityId = static_cast<int32_t>(draw.handle)});
	}
}

auto SceneRenderer::hasMarchedClouds(const std::string& iLayerName, const bool iEditorMode) const -> bool {
	if (mp_renderCamera == nullptr)
		return false;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eye = getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	const double sharedScale = getScaledSpaceScale(eye, iEditorMode);
	for (const auto [handle, planet]: m_scene.m_registry.view<const component::Planet>().each()) {
		const Entity entity{handle, &m_scene};
		if (!m_scene.isEffectivelyVisible(entity, iEditorMode) || !isPlanetOfLayer(rendering(), entity, iLayerName) ||
			!planet.m_runtime.terrain || !planet.m_runtime.terrain->getSurface())
			continue;
		const auto& settings = planet.m_runtime.terrain->getSurface()->getSettings();
		const auto placement = renderer::placePlanet(
				planet.settings, component::getPlanetFrame(m_scene, entity).centre - eye, sharedScale);
		if (std::ranges::any_of(settings.shells, [&settings, &placement](const renderer::PlanetShell& iShell) -> bool {
				return renderer::isCloudLayerMarched(settings, iShell, placement);
			}))
			return true;
	}
	return false;
}

auto SceneRenderer::getScaledSpaceScale(const math::vec3d& iEye, const bool iEditorMode) const -> double {
	std::vector<renderer::PlanetInView> planets;
	for (const auto [handle, planet]: m_scene.m_registry.view<const component::Planet>().each()) {
		const Entity entity{handle, &m_scene};
		if (m_scene.isEffectivelyVisible(entity, iEditorMode))
			planets.push_back({.settings = &planet.settings,
							   .centerFromEye = component::getPlanetFrame(m_scene, entity).centre - iEye});
	}
	return renderer::getScaledSpaceScale(planets);
}

void SceneRenderer::recordCloudPasses(renderer::RenderGraph& ioGraph, const size_t iIndex) {
	using Graph = renderer::RenderGraph;
	if (m_cloudTargets.size() <= iIndex)
		m_cloudTargets.resize(iIndex + 1);
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const float scale = rendering().getQuality().clamped().cloudScale;
	const auto scaled = [scale](const uint32_t iSize) -> uint32_t {
		return std::max(1u, static_cast<uint32_t>(std::lround(static_cast<float>(iSize) * scale)));
	};
	auto& targets = m_cloudTargets[iIndex];
	targets.depth = ioGraph.createTarget("cloud depth", Graph::TargetFormat::Depth);
	targets.color = ioGraph.createTarget("planet clouds", Graph::TargetFormat::Linear,
										 {scaled(frameSize.x()), scaled(frameSize.y())});
	ioGraph.addPass(
			"cloud depth",
			[this, iIndex](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(m_cloudTargets[iIndex].depth); },
			[this, iIndex](const Graph::PassContext&) -> void {
				rendering().getPlanet().setCloudCapture(true);
				renderLayerDepth(iIndex);
				rendering().getPlanet().setCloudCapture(false);
			});
	ioGraph.addPass(
			"planet clouds",
			[this, iIndex](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(m_cloudTargets[iIndex].depth);
				ioBuilder.write(m_cloudTargets[iIndex].color);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				auto& clouds = m_cloudTargets[iIndex];
				clouds.depthTexture = iContext.getTexture(clouds.depth);
				clouds.colorTexture = iContext.getTexture(clouds.color);
				rendering().getPlanet().drawClouds(clouds.depthTexture);
			});
}

void SceneRenderer::readCloudTargets(renderer::RenderGraph::PassBuilder& ioBuilder, const size_t iIndex) const {
	if (iIndex >= m_cloudTargets.size() || !m_cloudTargets[iIndex].color.isValid())
		return;
	ioBuilder.read(m_cloudTargets[iIndex].depth);
	ioBuilder.read(m_cloudTargets[iIndex].color);
}

auto SceneRenderer::hasSoftParticles() const -> bool {
	const auto view = m_scene.m_registry.view<const component::ParticleEmitter>();
	return std::ranges::any_of(view, [this, &view](const entt::entity iHandle) -> bool {
		const auto& emitter = view.get<const component::ParticleEmitter>(iHandle);
		return emitter.settings.softDistance > 0.f && emitter.m_slot.system &&
			   m_scene.isEffectivelyVisible(Entity{iHandle, &m_scene}, false);
	});
}

void SceneRenderer::recordPixelArtPasses(renderer::RenderGraph& ioGraph, const size_t iIndex,
										 const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const auto& layer = rendering().getRenderStack().getLayers()[iIndex];
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	if (m_pixelArtTargets.size() <= iIndex)
		m_pixelArtTargets.resize(iIndex + 1);
	auto& targets = m_pixelArtTargets[iIndex];
	targets.color = ioGraph.createTarget("pixel art colour", Graph::TargetFormat::Linear,
										 layer->getPixelArt().getTargetSize(frameSize));
	// The composite reads the depth the layer drew its colour with.
	targets.depth = Graph::getDepth(targets.color);
	ioGraph.addPass(
			layer->getName(),
			[this, iIndex](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.write(m_pixelArtTargets[iIndex].color);
				readWorldInputs(ioBuilder);
				readCloudTargets(ioBuilder, iIndex);
				if (m_softParticleDepth.isValid())
					ioBuilder.read(m_softParticleDepth);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				useShadowMaps(iContext);
				runStackLayer(iContext, iIndex);
				m_currentLayerName.clear();
				m_currentLayerIsFirst = true;
				mp_currentLayer = nullptr;
			});
	ioGraph.addPass(
			"pixel art composite",
			[this, iIndex, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(m_pixelArtTargets[iIndex].color);
				ioBuilder.read(m_pixelArtTargets[iIndex].depth);
				ioBuilder.write(iSceneColor);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				const auto settings = rendering().getRenderStack().getLayers()[iIndex]->getPixelArt();
				const auto& layerTargets = m_pixelArtTargets[iIndex];
				rendering().getPixelArt().draw({.color = iContext.getTexture(layerTargets.color),
												.depth = iContext.getTexture(layerTargets.depth),
												.size = settings.getTargetSize(iContext.getSize()),
												.frameSize = iContext.getSize(),
												.settings = settings,
												.smooth = false,
												.cover = false,
												.coverRank = static_cast<uint32_t>(iIndex)});
			});
}

auto SceneRenderer::getReducedSize() const -> math::vec2ui {
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const auto reduced = [scale = rendering().getQuality().clamped().renderScale](const uint32_t iSize) -> uint32_t {
		return std::clamp(static_cast<uint32_t>(std::lround(static_cast<float>(iSize) * scale)), 1u,
						  std::max(iSize, 1u));
	};
	return {reduced(frameSize.x()), reduced(frameSize.y())};
}

auto SceneRenderer::isInReducedRun(const size_t iIndex) const -> bool {
	return std::ranges::any_of(m_reducedRuns, [iIndex](const ReducedRun& iRun) -> bool {
		return std::ranges::find(iRun.layers, iIndex) != iRun.layers.end();
	});
}

auto SceneRenderer::openReducedRun(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iSceneColor,
								   const bool iOverScene) -> size_t {
	using Graph = renderer::RenderGraph;
	const size_t run = m_reducedRuns.size();
	auto& targets = m_reducedRuns.emplace_back();
	targets.color = ioGraph.createTarget("reduced scene", Graph::TargetFormat::Linear, getReducedSize());
	targets.overScene = iOverScene;
	// The run starts from the scene drawn before it, so its blended surfaces blend over that scene; cleared without one.
	ioGraph.addPass(
			"reduced scene",
			[this, run, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.write(m_reducedRuns[run].color);
				ioBuilder.read(iSceneColor);
			},
			[this, run, iSceneColor](const Graph::PassContext& iContext) -> void {
				if (!m_reducedRuns[run].overScene)
					return;
				const auto scene = iContext.getTexture(iSceneColor);
				rendering().getPixelArt().draw(
						{.color = scene,
						 .depth = scene,
						 .size = iContext.getSize(),
						 .frameSize = iContext.getFramebuffer(m_reducedRuns[run].color)->getSpecification().size,
						 .settings = {},
						 .smooth = true,
						 .cover = true,
						 .copyScene = true,
						 .coverRank = 0});
			});
	return run;
}

void SceneRenderer::closeReducedRun(renderer::RenderGraph& ioGraph, const size_t iRun,
									const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const auto& layers = rendering().getRenderStack().getLayers();
	auto& targets = m_reducedRuns[iRun];
	const Graph::Resource depth = Graph::getDepth(targets.color);
	// Every pixel for a run drawn first, a sky or a plasma glow (no depth), else where it drew, the 2D behind sharp.
	const bool cover = !targets.overScene || !m_plasmas.empty() ||
					   std::ranges::any_of(targets.layers, [&layers](const size_t iIndex) -> bool {
						   return std::string_view{layers[iIndex]->getTypeKey()} == "RendererPlanet";
					   });
	if (!cover) {
		targets.blendedDepth =
				ioGraph.createTarget("reduced blended depth", Graph::TargetFormat::Depth, getReducedSize());
		ioGraph.addPass(
				"reduced blended depth",
				[this, iRun, depth](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(depth);
					ioBuilder.write(m_reducedRuns[iRun].blendedDepth);
					readWorldInputs(ioBuilder);
				},
				[this, iRun, depth](const Graph::PassContext& iContext) -> void {
					shared<renderer::gpu::Texture2D> base = iContext.getTexture(depth);
					const auto size = iContext.getFramebuffer(m_reducedRuns[iRun].color)->getSpecification().size;
					for (const size_t index: m_reducedRuns[iRun].layers)
						renderLayerDepth(index, DepthKind::Blended, std::exchange(base, nullptr), size);
				});
	}
	ioGraph.addPass(
			"reduced composite",
			[this, iRun, iSceneColor, depth](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(m_reducedRuns[iRun].color);
				ioBuilder.read(depth);
				if (m_reducedRuns[iRun].blendedDepth.isValid())
					ioBuilder.read(m_reducedRuns[iRun].blendedDepth);
				ioBuilder.write(iSceneColor);
			},
			[this, iRun, depth](const Graph::PassContext& iContext) -> void {
				const auto& run = m_reducedRuns[iRun];
				const bool blended = run.blendedDepth.isValid();
				renderer::PixelArtPass::Inputs inputs{
						.color = iContext.getTexture(run.color),
						.depth = blended ? iContext.getTexture(run.blendedDepth) : nullptr,
						.size = iContext.getFramebuffer(run.color)->getSpecification().size,
						.frameSize = iContext.getSize(),
						.settings = {},
						.smooth = true,
						.cover = false,
						.depthWrite = false,
						.coverRank = static_cast<uint32_t>(run.layers.back())};
				// The colour lands where the blended meshes too are in front; the depth keeps the opaque ones only.
				if (blended)
					rendering().getPixelArt().draw(inputs);
				inputs.depth = iContext.getTexture(depth);
				// The temporal upscaler reads one sample per texel.
				inputs.smooth = mp_unjitteredCamera == nullptr;
				inputs.cover = !blended;
				inputs.depthWrite = true;
				rendering().getPixelArt().draw(inputs);
			});
	for (const size_t index: targets.layers) recordCompositePolylines(ioGraph, index, iSceneColor);
}

void SceneRenderer::recordMsaaPasses(renderer::RenderGraph& ioGraph, const size_t iIndex,
									 const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	if (m_msaaDepths.size() <= iIndex)
		m_msaaDepths.resize(iIndex + 1);
	m_msaaDepths[iIndex] = ioGraph.createTarget("msaa depth", Graph::TargetFormat::Depth);
	// The layer starts from the depth of the multisampled layers before it, and hands its own on to the next.
	const Graph::Resource before = m_msaaChain;
	m_msaaChain = m_msaaDepths[iIndex];
	ioGraph.addPass(
			rendering().getRenderStack().getLayers()[iIndex]->getName(),
			[this, iIndex, iSceneColor, before](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.write(m_msaaDepths[iIndex]);
				ioBuilder.read(iSceneColor);
				ioBuilder.read(before);
				readWorldInputs(ioBuilder);
				readCloudTargets(ioBuilder, iIndex);
				if (m_softParticleDepth.isValid())
					ioBuilder.read(m_softParticleDepth);
				if (m_liquidPasses[iIndex].drawn)
					ioBuilder.read(Graph::getDepth(m_liquidScene));
			},
			[this, iIndex, iSceneColor, before](const Graph::PassContext& iContext) -> void {
				renderMultisampledLayer(iIndex, iSceneColor, before, iContext);
				renderLayerDepth(iIndex, DepthKind::Opaque, before.isValid() ? iContext.getTexture(before) : nullptr,
								 iContext.getSize());
			});
	// The same depth with the blended meshes: it decides where the colour of the layer lands, and is not handed on.
	m_msaaBlendedDepths.resize(m_msaaDepths.size());
	m_msaaBlendedDepths[iIndex] = ioGraph.createTarget("msaa blended depth", Graph::TargetFormat::Depth);
	ioGraph.addPass(
			"msaa blended depth",
			[this, iIndex](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(m_msaaDepths[iIndex]);
				ioBuilder.write(m_msaaBlendedDepths[iIndex]);
				readWorldInputs(ioBuilder);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				renderLayerDepth(iIndex, DepthKind::Blended, iContext.getTexture(m_msaaDepths[iIndex]),
								 iContext.getSize());
			});
	ioGraph.addPass(
			"msaa composite",
			[this, iIndex, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(m_msaaDepths[iIndex]);
				ioBuilder.read(m_msaaBlendedDepths[iIndex]);
				ioBuilder.write(iSceneColor);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				if (!m_msaaTarget)
					return;
				// The colour lands where the blended meshes too are in front; the depth keeps the opaque ones only.
				rendering().getPixelArt().draw({.color = m_msaaTarget->getAttachmentTexture(0),
												.depth = iContext.getTexture(m_msaaBlendedDepths[iIndex]),
												.size = iContext.getSize(),
												.frameSize = iContext.getSize(),
												.settings = {},
												.smooth = false,
												.cover = true,
												.depthWrite = false,
												.coverRank = static_cast<uint32_t>(iIndex)});
				rendering().getPixelArt().draw({.color = m_msaaTarget->getAttachmentTexture(0),
												.depth = iContext.getTexture(m_msaaDepths[iIndex]),
												.size = iContext.getSize(),
												.frameSize = iContext.getSize(),
												.settings = {},
												.smooth = false,
												.cover = true,
												.coverRank = static_cast<uint32_t>(iIndex)});
			});
	recordCompositePolylines(ioGraph, iIndex, iSceneColor);
}

void SceneRenderer::renderMultisampledLayer(const size_t iIndex, const renderer::RenderGraph::Resource iSceneColor,
											const renderer::RenderGraph::Resource iSceneDepth,
											const renderer::RenderGraph::PassContext& iContext) {
	auto& device = rendering().getDevice();
	const uint32_t samples = getFrameSamples();
	const math::vec2ui size = iContext.getSize();
	if (!m_msaaTarget || m_msaaTarget->getSpecification().size != size || m_msaaSamples != samples) {
		m_msaaSamples = samples;
		using Attachment = renderer::gpu::AttachmentSpecification;
		m_msaaTarget = renderer::gpu::Framebuffer::create(
				device,
				{.size = size,
				 .attachments = {{.format = Attachment::Format::Rgba16F, .tiling = Attachment::Tiling::Optimal},
								 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
								 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
				 .samples = samples,
				 .swapChainTarget = false,
				 .debugName = "msaa"});
		if (!m_msaaTarget) {
			OWL_CORE_ERROR_ONCE("SceneRenderer: Cannot create the multisampled target.")
			return;
		}
	}
	auto* const graphTarget = renderer::gpu::Framebuffer::getBound();
	if (graphTarget != nullptr)
		graphTarget->unbind();
	m_msaaTarget->bind();
	const math::vec4 clearColor = device.getClearColor();
	device.setClearColor({renderer::ColorEncoder::srgbToLinear(clearColor.r()),
						  renderer::ColorEncoder::srgbToLinear(clearColor.g()),
						  renderer::ColorEncoder::srgbToLinear(clearColor.b()), clearColor.a()});
	device.clear();
	device.setClearColor(clearColor);
	m_msaaTarget->clearAttachment(1, -1);
	// The scene and its depth so far: the edges blend with it, what is in front of the layer hides it.
	rendering().getPixelArt().draw(
			{.color = iContext.getTexture(iSceneColor),
			 .depth = iContext.getTexture(iSceneDepth.isValid() ? iSceneDepth : m_msaaDepths[iIndex]),
			 .size = size,
			 .frameSize = size,
			 .settings = {},
			 .smooth = false,
			 .cover = true,
			 .coverRank = 0});
	const auto& stackLayer = rendering().getRenderStack().getLayers()[iIndex];
	useShadowMaps(iContext);
	stackLayer->setViewport(m_scene.m_viewportSize);
	m_polylinesAfterComposite = true;
	const auto& liquids = m_liquidPasses[iIndex];
	if (std::string_view{stackLayer->getTypeKey()} == "RendererPlanet")
		rendering().getPlanet().setLiquidsDeferred(liquids.kept);
	if (liquids.drawn)
		rendering().getMesh().setAfterOpaque([this, &iContext]() -> void { drawSceneLiquids(iContext); });
	stackLayer->onBeginFrame(rendering(), *mp_renderCamera);
	m_currentLayerName = stackLayer->getName();
	m_currentLayerIsFirst = iIndex == 0;
	mp_currentLayer = stackLayer.get();
	stackLayer->onRender(rendering(), m_scene);
	if (!stackLayer->drawsOwnEntities())
		render();
	if (m_softParticleDepth.isValid() && std::string_view{stackLayer->getTypeKey()} == "RendererMesh")
		queueEffects(iContext);
	stackLayer->onEndFrame(rendering());
	rendering().getMesh().setAfterOpaque({});
	rendering().getPlanet().setLiquidsDeferred(false);
	if (m_softParticleDepth.isValid() && std::string_view{stackLayer->getTypeKey()} == "RendererMesh")
		renderDecals(iContext.getTexture(m_softParticleDepth));
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
	m_polylinesAfterComposite = false;
	m_msaaTarget->unbind();
	if (graphTarget != nullptr)
		graphTarget->bind();
}

void SceneRenderer::renderLayerDepth(const size_t iIndex, const DepthKind iKind,
									 const shared<renderer::gpu::Texture2D>& iBase, const math::vec2ui& iSize) {
	const auto& layer = rendering().getRenderStack().getLayers()[iIndex];
	if (iBase)
		rendering().getPixelArt().draw({.color = iBase,
										.depth = iBase,
										.size = iSize,
										.frameSize = iSize,
										.settings = {},
										.smooth = false,
										.cover = true,
										.coverRank = 0});
	rendering().get3D().setShadowPass(true);
	rendering().get3D().setBlendedDepth(iKind != DepthKind::Opaque);
	rendering().get3D().setBlendedDepthOnly(iKind == DepthKind::Blended);
	layer->onBeginFrame(rendering(), *mp_renderCamera);
	m_currentLayerName = layer->getName();
	m_currentLayerIsFirst = iIndex == 0;
	mp_currentLayer = layer.get();
	renderMeshes(m_scene.status == Scene::Status::Editing);
	if (iKind != DepthKind::Blended && std::string_view{layer->getTypeKey()} == "RendererPlanet")
		renderPlanets(m_scene.status == Scene::Status::Editing);
	layer->onEndFrame(rendering());
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
	rendering().get3D().setBlendedDepth(false);
	rendering().get3D().setBlendedDepthOnly(false);
	rendering().get3D().setShadowPass(false);
}

void SceneRenderer::recordCompositePolylines(renderer::RenderGraph& ioGraph, const size_t iIndex,
											 const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const auto lines = m_scene.m_registry.view<component::Polyline>();
	if (lines.begin() == lines.end())
		return;
	ioGraph.addPass(
			"composite polylines",
			[iSceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iSceneColor); },
			[this, iIndex](const Graph::PassContext&) -> void {
				const auto& layer = rendering().getRenderStack().getLayers()[iIndex];
				// A mesh layer opens its own camera; another (a planet layer) would draw its planets again.
				const bool meshLayer = std::string_view{layer->getTypeKey()} == "RendererMesh";
				if (meshLayer)
					layer->onBeginFrame(rendering(), *mp_renderCamera);
				else
					rendering().getMesh().beginScene(*mp_renderCamera, {});
				m_currentLayerName = layer->getName();
				m_currentLayerIsFirst = iIndex == 0;
				mp_currentLayer = layer.get();
				renderPolylines(m_scene.status == Scene::Status::Editing);
				if (meshLayer)
					layer->onEndFrame(rendering());
				else
					rendering().getMesh().endScene();
				m_currentLayerName.clear();
				m_currentLayerIsFirst = true;
				mp_currentLayer = nullptr;
			});
}

void SceneRenderer::applyLighting2D(const bool iEditorMode, const Layer2DLighting& iLayer) {
	OWL_PROFILE_FUNCTION()

	auto& lighting = m_lighting2D;
	lighting.lights.clear();
	lighting.occluders.clear();
	lighting.ambient = math::vec3{0.f, 0.f, 0.f};
	lighting.groundPlane = iLayer.groundPlane;
	lighting.inScene3D = iLayer.inScene3D;
	lighting.exposureScale = iLayer.inScene3D && mp_renderCamera != nullptr
									 ? std::exp2(-mp_renderCamera->getPostProcess().exposure)
									 : 1.f;
	// On the ground plane the second axis of the lights is the world z.
	const size_t planeRow = iLayer.groundPlane ? 2 : 1;
	bool anyLight = false;
	bool anyAmbient = false;
	const auto toLinear = [](const math::vec3& iColor, const float iIntensity) -> math::vec3 {
		return math::vec3{renderer::ColorEncoder::srgbToLinear(iColor.x()),
						  renderer::ColorEncoder::srgbToLinear(iColor.y()),
						  renderer::ColorEncoder::srgbToLinear(iColor.z())} *
			   iIntensity;
	};
	bool anyShadow = false;
	for (const auto view = m_scene.m_registry.view<component::Light2D>(); const auto entity: view) {
		const auto& light = view.get<component::Light2D>(entity);
		const Entity ent{entity, &m_scene};
		if (!light.enabled || !m_scene.isEffectivelyVisible(ent, iEditorMode))
			continue;
		anyLight = true;
		if (light.type == component::Light2D::Type::Ambient) {
			anyAmbient = true;
			lighting.ambient += toLinear(light.color, light.intensity);
			continue;
		}
		if (lighting.lights.size() >= renderer::g_maxLights2D)
			continue;
		const math::mat4 world = drawnWorld(ent)();
		math::vec2 direction{world(0, 0), world(planeRow, 0)};
		direction = direction.normSq() > 1e-12f ? direction.normalized() : math::vec2{1.f, 0.f};
		const bool spot = light.type == component::Light2D::Type::Spot;
		lighting.lights.push_back({.position = {world(0, 3), world(planeRow, 3)},
								   .height = light.height,
								   .radius = light.radius,
								   .color = toLinear(light.color, light.intensity),
								   .falloff = light.falloff,
								   .direction = direction,
								   .cosInner = spot ? math::cos(light.innerAngle) : 1.f,
								   .cosOuter = spot ? math::cos(std::max(light.outerAngle, light.innerAngle)) : -2.f,
								   .castShadows = light.castShadows,
								   .shadowSoftness = light.shadowSoftness});
		anyShadow = anyShadow || light.castShadows;
	}
	if (!anyLight && !iLayer.inScene3D) {
		rendering().get2D().clearLighting();
		return;
	}
	if (!anyAmbient)
		lighting.ambient = math::vec3{1.f, 1.f, 1.f};
	if (iLayer.inScene3D) {
		const math::vec3 scene = rendering().get3D().getSurfaceLight(math::vec3{0.f, 1.f, 0.f});
		lighting.ambient = math::vec3{lighting.ambient.x() * scene.x(), lighting.ambient.y() * scene.y(),
									  lighting.ambient.z() * scene.z()};
	}
	if (anyShadow && !iLayer.groundPlane) {
		for (const auto view = m_scene.m_registry.view<component::SpriteRenderer>(); const auto entity: view) {
			const Entity ent{entity, &m_scene};
			if (!view.get<component::SpriteRenderer>(entity).castShadows ||
				!m_scene.isEffectivelyVisible(ent, iEditorMode) || !layerAccepts(ent))
				continue;
			const math::mat4 world = drawnWorld(ent)();
			std::array<math::vec2, 4> corners{};
			constexpr std::array<math::vec2, 4> g_unitCorners{math::vec2{-0.5f, -0.5f}, math::vec2{0.5f, -0.5f},
															  math::vec2{0.5f, 0.5f}, math::vec2{-0.5f, 0.5f}};
			for (size_t corner = 0; corner < corners.size(); ++corner) {
				const auto& unit = g_unitCorners[corner];
				corners[corner] = {world(0, 0) * unit.x() + world(0, 1) * unit.y() + world(0, 3),
								   world(1, 0) * unit.x() + world(1, 1) * unit.y() + world(1, 3)};
			}
			for (size_t corner = 0; corner < corners.size(); ++corner)
				lighting.occluders.push_back({.start = corners[corner], .end = corners[(corner + 1) % corners.size()]});
		}
	}
	rendering().get2D().setLighting(lighting);
}

void SceneRenderer::render() {
	OWL_PROFILE_FUNCTION()

	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const bool raycastLayer =
			mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererRaycast";
	const bool voxelLayer =
			mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererVoxel";
	const bool meshLayer =
			mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererMesh";
	if (mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererParticles") {
		renderParticles(editorMode);
		return;
	}
	if (mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererPlanet") {
		renderPlanets(editorMode);
		return;
	}

	if (m_currentLayerIsFirst && !raycastLayer && !voxelLayer) {
		if (const auto bgView = m_scene.m_registry.view<component::BackgroundTexture>(); !bgView.empty()) {
			if (const auto bgEntity = bgView.front();
				m_scene.isEffectivelyVisible(Entity{bgEntity, &m_scene}, editorMode)) {
				const auto& [mode, type, color, topColor, texture] = bgView.get<component::BackgroundTexture>(bgEntity);
				const int i_mode = mode == component::BackgroundTexture::Mode::Skybox ? 3 : static_cast<int>(type);

				rendering().getBackground().drawBackground({.mode = i_mode,
															.color = color,
															.topColor = topColor,
															.inverseViewRotation = m_inverseViewRotation,
															.texture = texture});
			}
		}
	}

	if (voxelLayer) {
		renderVoxelWorlds(editorMode);
		return;
	}

	if (meshLayer) {
		// The background waits for a 2D batch: an empty one draws it now, behind the meshes of a first mesh layer.
		if (rendering().getBackground().hasPending()) {
			rendering().get2D().beginScene(*mp_renderCamera);
			rendering().get2D().endScene();
		}
		applyAirVeil(editorMode);
		renderMeshes(editorMode);
		return;
	}

	if (raycastLayer) {
		renderRaycastDynamicWalls(editorMode);
		renderRaycastSprites(editorMode);
		return;
	}

	render2D(editorMode);
}

struct SceneRenderer::Render2DContext {
	Scene& scene;
	SceneRenderer& self;
	bool editorMode;
	bool turned;
	bool viewSorted;
	renderer::utils::BillboardFrame facing;

	// Sort key of a 2D primitive: its world z (larger is nearer); equal keys keep the submission order.
	[[nodiscard]] auto sortDepthOf(const Entity& iEntity, const int32_t iWorldIndex) const -> float {
		const math::vec3 position = iWorldIndex >= 0
											? math::vec3{scene.m_worldMatrices[static_cast<size_t>(iWorldIndex)](0, 3),
														 scene.m_worldMatrices[static_cast<size_t>(iWorldIndex)](1, 3),
														 scene.m_worldMatrices[static_cast<size_t>(iWorldIndex)](2, 3)}
											: self.drawnWorld(iEntity).translation();
		return viewSorted ? renderer::utils::viewSortKey(facing, position) : position.z();
	}

	// The world transform of a primitive of a turned layer faces the camera, keeping its size and its own z rotation.
	[[nodiscard]] auto turnedTransform(const Entity& iEntity) const -> math::Transform {
		const math::Transform world = self.drawnWorld(iEntity);
		return math::Transform{renderer::utils::billboardMatrix(
				facing, world.translation(), world.scale(),
				iEntity.getComponent<component::Transform>().transform.rotation().z())};
	}

	// A primitive drawn from the GPU world matrices takes an empty transform; the others give theirs.
	[[nodiscard]] auto drawTransform(const Entity& iEntity, const int32_t iWorldIndex) const -> math::Transform {
		if (turned)
			return turnedTransform(iEntity);
		return iWorldIndex < 0 ? self.drawnWorld(iEntity) : math::Transform{};
	}

	[[nodiscard]] auto worldIndexOf(const Entity& iEntity) const -> int32_t {
		// The GPU world matrices are those of the scene: a far view gives each primitive its own transform.
		return turned || self.m_farView ? -1 : static_cast<int32_t>(scene.getWorldIndex(iEntity));
	}

	[[nodiscard]] auto accepts(const Entity& iEntity) const -> bool {
		return scene.isEffectivelyVisible(iEntity, editorMode) && self.layerAccepts(iEntity);
	}

	void drawSprites() const {
		for (const auto group = scene.m_registry.group<component::Transform>(entt::get<component::SpriteRenderer>);
			 auto entity: group) {
			if (!Scene::isMarkedVisible(scene.m_spriteVisible, entity))
				continue;
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, sprite] = group.get<component::Transform, component::SpriteRenderer>(entity);
			const auto worldIndex = worldIndexOf(ent);

			self.rendering().get2D().drawQuad({.transform = drawTransform(ent, worldIndex),
											   .worldIndex = worldIndex,
											   .color = sprite.color,
											   .texture = sprite.texture,
											   .tilingFactor = sprite.tilingFactor,
											   .entityId = static_cast<int>(entity),
											   .depth = sortDepthOf(ent, worldIndex),
											   .normalMap = sprite.normalMap,
											   .lit = sprite.lit,
											   .shadowCaster = sprite.castShadows});
		}
	}

	void drawAnimatedSprites() const {
		for (const auto view = scene.m_registry.view<component::Transform, component::AnimatedSpriteRenderer>();
			 auto entity: view) {
			if (!Scene::isMarkedVisible(scene.m_spriteVisible, entity))
				continue;
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, anim] = view.get<component::Transform, component::AnimatedSpriteRenderer>(entity);
			const auto worldIndex = worldIndexOf(ent);
			const uint32_t safeCols = std::max(anim.columns, 1u);
			const uint32_t safeRows = std::max(anim.rows, 1u);
			const uint32_t frame = std::clamp(anim.m_currentFrame, anim.firstFrame, anim.lastFrame);
			const uint32_t col = frame % safeCols;
			const uint32_t row = frame / safeCols;
			const float uMin = static_cast<float>(col) / static_cast<float>(safeCols);
			const float uMax = static_cast<float>(col + 1) / static_cast<float>(safeCols);
			const float vMax = 1.0f - static_cast<float>(row) / static_cast<float>(safeRows);
			const float vMin = 1.0f - static_cast<float>(row + 1) / static_cast<float>(safeRows);

			self.rendering().get2D().drawQuad({.transform = drawTransform(ent, worldIndex),
											   .worldIndex = worldIndex,
											   .color = anim.color,
											   .texture = anim.texture,
											   .textureCoords = {math::vec2{uMin, vMin}, math::vec2{uMax, vMin},
																 math::vec2{uMax, vMax}, math::vec2{uMin, vMax}},
											   .entityId = static_cast<int>(entity),
											   .depth = sortDepthOf(ent, worldIndex),
											   .lit = anim.lit});
		}
	}

	void drawCircles() const {
		for (const auto view = scene.m_registry.view<component::Transform, component::CircleRenderer>();
			 auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, circle] = view.get<component::Transform, component::CircleRenderer>(entity);
			const auto worldIndex = worldIndexOf(ent);

			self.rendering().get2D().drawCircle({.transform = drawTransform(ent, worldIndex),
												 .worldIndex = worldIndex,
												 .color = circle.color,
												 .thickness = circle.thickness,
												 .fade = circle.fade,
												 .entityId = static_cast<int>(entity),
												 .depth = sortDepthOf(ent, worldIndex)});
		}
	}

	// drawString always uses the transient buffer (per-glyph local matrices), so worldIndex is left default.
	void drawTexts() const {
		for (const auto view = scene.m_registry.view<component::Transform, component::Text>(); auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, text] = view.get<component::Transform, component::Text>(entity);
			const math::Transform worldTransform = turned ? turnedTransform(ent) : self.drawnWorld(ent);

			self.rendering().get2D().drawString(
					{.transform = uniformTextTransform(worldTransform),
					 .text = text.text,
					 .font = text.font,
					 .color = text.color,
					 .layout = {.kerning = text.kerning, .lineSpacing = text.lineSpacing},
					 .entityId = static_cast<int>(entity),
					 .depth = viewSorted ? renderer::utils::viewSortKey(facing, worldTransform.translation())
										 : worldTransform.translation().z(),
					 .outlineColor = text.outlineColor,
					 .outlineWidth = text.outlineWidth,
					 .backgroundColor = text.backgroundColor,
					 .backgroundPadding = text.backgroundPadding});
		}
	}

	// Polylines are one pixel wide on a 2D layer: their width is a 3D-layer setting.
	void drawPolylines() const {
		for (const auto view = scene.m_registry.view<component::Transform, component::Polyline>(); auto entity: view) {
			const auto& line = view.get<component::Polyline>(entity);
			const auto count =
					static_cast<uint32_t>(std::min<size_t>(line.points.size(), component::Polyline::g_maxPoints));
			if (!line.enabled || count < 2)
				continue;
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			const bool local = line.space == component::Polyline::Space::Local;
			const math::mat4 model = local ? self.drawnWorld(ent)() : math::identity<float, 4>();
			const auto place = [&](const math::vec3d& iPoint) -> math::vec3 {
				if (local) {
					const math::vec4 world =
							model * math::vec4{static_cast<float>(iPoint.x()), static_cast<float>(iPoint.y()),
											   static_cast<float>(iPoint.z()), 1.f};
					return {world.x(), world.y(), world.z()};
				}
				const math::vec3d delta = iPoint - self.getViewOrigin();
				return {static_cast<float>(delta.x()), static_cast<float>(delta.y()), static_cast<float>(delta.z())};
			};
			const float depth = sortDepthOf(ent, -1);
			const math::vec3 first = place(line.points[0]);
			math::vec3 previous = first;
			for (uint32_t index = 1; index < count; ++index) {
				const math::vec3 current = place(line.points[index]);
				self.rendering().get2D().drawLine({.point1 = previous,
												   .point2 = current,
												   .color = line.color,
												   .entityId = static_cast<int>(entity),
												   .depth = depth});
				previous = current;
			}
			if (line.closed && count > 2)
				self.rendering().get2D().drawLine({.point1 = previous,
												   .point2 = first,
												   .color = line.color,
												   .entityId = static_cast<int>(entity),
												   .depth = depth});
		}
	}

	// Pushwall plates override the entity's scale to a 1-cell square, so the cached world matrix doesn't match.
	void drawPushWalls() const {
		for (const auto view = scene.m_registry.view<component::Transform, component::RaycastPushWall>();
			 auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			const auto& push = view.get<component::RaycastPushWall>(entity);
			if (!push.tileset || !push.tileset->texture)
				continue;
			math::Transform worldTransform = self.drawnWorld(ent);
			worldTransform.scale().x() = 1.f;
			worldTransform.scale().y() = 1.f;
			const auto corners = push.tileset->getTileUv(push.tileIndex);
			self.rendering().get2D().drawQuad({.transform = worldTransform,
											   .color = math::vec4{1.f, 1.f, 1.f, 1.f},
											   .texture = push.tileset->texture,
											   .textureCoords = corners,
											   .entityId = static_cast<int>(entity)});
		}
	}

	// Door plates use a non-uniform scale baked in CPU-side, so they keep the transient path.
	void drawDoors() const {
		for (const auto view = scene.m_registry.view<component::Transform, component::RaycastDoor>();
			 auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			const auto& door = view.get<component::RaycastDoor>(entity);
			if (!door.tileset || !door.tileset->texture)
				continue;
			const auto worldTransform = self.drawnWorld(ent);
			const float cx = worldTransform.translation().x();
			const float cy = worldTransform.translation().y();
			const float cz = worldTransform.translation().z();
			using OD = component::RaycastDoor::OpeningDirection;
			const bool slideAlongY = (door.openingDirection == OD::North || door.openingDirection == OD::South);
			constexpr float kPlateSpriteThickness = 0.18f;
			math::Transform plateTr;
			plateTr.translation() = math::vec3{cx, cy, cz};
			plateTr.scale() = math::vec3{slideAlongY ? kPlateSpriteThickness : 1.f,
										 slideAlongY ? 1.f : kPlateSpriteThickness, 1.f};
			const auto corners = door.tileset->getTileUv(door.faceTileIndex);
			self.rendering().get2D().drawQuad({.transform = plateTr,
											   .color = math::vec4{1.f, 1.f, 1.f, 1.f},
											   .texture = door.tileset->texture,
											   .textureCoords = corners,
											   .entityId = static_cast<int>(entity)});
		}
	}
};

void SceneRenderer::render2D(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const auto* const layer2D = dynamic_cast<const renderer::Renderer2DLayer*>(mp_currentLayer);
	const auto billboard = layer2D != nullptr && layer2D->getSpace() == renderer::Renderer2DLayer::Space::World
								   ? layer2D->getBillboard()
								   : renderer::Renderer2DLayer::Billboard::None;
	const bool turned = billboard != renderer::Renderer2DLayer::Billboard::None;
	// A depth-tested or turned layer is a 3D one: its primitives sort by their distance to the camera.
	const bool viewSorted = turned || (layer2D != nullptr && layer2D->isDepthTested());
	const renderer::utils::BillboardFrame facing =
			layer2D != nullptr ? renderer::utils::makeBillboardFrame(billboard, layer2D->getCameraWorld())
							   : renderer::utils::BillboardFrame{};
	applyLighting2D(iEditorMode, {.groundPlane = turned, .inScene3D = viewSorted});
	const Render2DContext context{m_scene, *this, iEditorMode, turned, viewSorted, facing};
	m_scene.m_cullingStats.spritesInFrustum =
			Scene::markVisible(m_scene.m_spriteIndex, getCullingViewProjection(rendering().get2D().getViewProjection()),
							   m_scene.m_spriteVisible);
	// Draw sprites; the first owning group sorts the `Transform` pool, which the world slots follow.
	m_scene.m_worldLayoutDirty = m_scene.m_worldLayoutDirty || !m_scene.m_registry.owned<component::Transform>();
	context.drawSprites();
	context.drawAnimatedSprites();
	context.drawCircles();
	context.drawTexts();
	context.drawPolylines();
	context.drawPushWalls();
	context.drawDoors();
}

void SceneRenderer::prepareTilemapRenderData() {
	OWL_PROFILE_FUNCTION()

	m_scene.resolveAllTilemapAssets();
	rendering().getTilemap().beginPrepare();
	rendering().getIsometric().beginPrepare();
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	for (const auto view = m_scene.m_registry.view<component::Tilemap>(); const auto entity: view) {
		const auto& asset = view.get<component::Tilemap>(entity).asset;
		if (!asset || !asset->tileset || !asset->tileset->texture)
			continue;
		if (!m_scene.isEffectivelyVisible(Entity{entity, &m_scene}, editorMode))
			continue;
		// An isometric tileset is drawn by the isometric layer from its own chunk buffers.
		if (asset->tileset->kind == Tileset::Kind::Isometric)
			rendering().getIsometric().prepareTilemap(*asset);
		else
			rendering().getTilemap().prepareTilemap(*asset);
	}
}

void SceneRenderer::prepareVoxelRenderData() {
	OWL_PROFILE_FUNCTION()

	// Ensure tileset atlases are resolved before meshing (gated/cheap).
	m_scene.resolveAllTilemapAssets();
	if (m_scene.mp_engineContext == nullptr)
		return;
	auto& cache = m_scene.mp_engineContext->getVoxelMeshCache();
	rendering().getVoxel().beginPrepare(cache);
	for (const auto view = m_scene.m_registry.view<component::VoxelWorld>(); const auto entity: view)
		rendering().getVoxel().prepareWorld(cache, view.get<component::VoxelWorld>(entity), static_cast<int>(entity));
}

void SceneRenderer::prepareMeshRenderData() {
	OWL_PROFILE_FUNCTION()

	if (m_scene.mp_engineContext == nullptr)
		return;
	auto& cache = m_scene.mp_engineContext->getMeshCache();
	auto& library = m_scene.mp_engineContext->getMaterialLibrary();
	preparePlanetScatter();
	prepareDebrisFields();
	for (const auto view = m_scene.m_registry.view<component::MeshRenderer>(); const auto entity: view) {
		auto& meshRenderer = view.get<component::MeshRenderer>(entity);
		if (meshRenderer.mesh && meshRenderer.mesh->isStale()) {
			meshRenderer.mesh.reset();
			m_scene.m_spatialDirty = true;
			for (auto& slot: meshRenderer.materials) slot.invalidate();
		}
		if (!meshRenderer.mesh) {
			meshRenderer.mesh = cache.get(meshRenderer.meshPath);
			m_scene.m_spatialDirty = m_scene.m_spatialDirty || meshRenderer.mesh != nullptr;
		}
		if (!meshRenderer.mesh)
			continue;
		const auto& submeshes = meshRenderer.mesh->getSubmeshes();
		if (meshRenderer.materials.size() < submeshes.size())
			meshRenderer.materials.resize(submeshes.size());
		for (size_t index = 0; index < submeshes.size(); ++index) {
			auto& slot = meshRenderer.materials[index];
			if (!slot.resolved || slot.generation != library.getGeneration())
				resolveMaterialSlot(meshRenderer, index, library);
			std::ignore = meshRenderer.mesh->getSubmeshMesh(index, slot.resolved->isBlended());
		}
	}
	prepareMergedAssemblies();
}

void SceneRenderer::resolveMaterialSlot(component::MeshRenderer& ioMeshRenderer, const size_t iSlot,
										renderer::MaterialLibrary& ioLibrary) {
	auto& slot = ioMeshRenderer.materials[iSlot];
	shared<const renderer::Material> base = slot.material.empty() ? nullptr : ioLibrary.get(slot.material);
	if (!base)
		base = ioMeshRenderer.mesh->getFileMaterial(iSlot);
	renderer::MaterialOverrides overrides = slot.overrides;
	if (ioMeshRenderer.transparent && !overrides.has(renderer::MaterialField::AlphaMode)) {
		overrides.values.alphaMode = renderer::AlphaMode::Blend;
		overrides.set(renderer::MaterialField::AlphaMode);
	}
	const bool ownTexture = ioMeshRenderer.texture && !slot.overrides.has(renderer::MaterialField::BaseColorMap);
	slot.generation = ioLibrary.getGeneration();
	const bool ownValues = !slot.graphValues.empty() && base->getGraph() != nullptr;
	// A slot that changes nothing shares its material: the mesh pass instances the entities drawing the same one.
	if (overrides.isEmpty() && !ownTexture && !ownValues) {
		slot.resolved = base;
		return;
	}
	auto material = *base;
	if (ownValues) {
		auto values = base->getGraphValues();
		for (const auto& [name, value]: slot.graphValues) values[name] = value;
		material = material.withGraph(base->getGraph(), base->getProgram(), values);
	}
	if (!overrides.isEmpty())
		material = material.withOverrides(overrides);
	if (ownTexture)
		material = material.withTexture(renderer::MaterialMap::BaseColor, ioMeshRenderer.texture);
	slot.resolved = mkShared<const renderer::Material>(std::move(material));
}

auto SceneRenderer::getScreenSize(const renderer::MeshResource& iMesh, const math::mat4& iModel) const -> float {
	const auto& geometry = iMesh.getGeometry();
	float scale = 0.f;
	for (size_t col = 0; col < 3; ++col)
		scale = std::max(scale, math::vec3{iModel(0, col), iModel(1, col), iModel(2, col)}.norm());
	const float radius = (geometry.boundsMax - geometry.boundsMin).norm() * 0.5f * scale;
	const math::vec3 centre = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
	const math::vec4 world = iModel * math::vec4{centre.x(), centre.y(), centre.z(), 1.f};
	const math::vec4 clip = m_lodViewProjection * world;
	const float rowScale =
			math::vec3{m_lodViewProjection(1, 0), m_lodViewProjection(1, 1), m_lodViewProjection(1, 2)}.norm();
	const float depth = std::max(clip.w(), 1e-4f);
	return radius * rowScale / depth;
}

auto SceneRenderer::isFlatInDepth(const entt::entity iEntity) const -> bool {
	const auto* agent = m_scene.m_registry.try_get<component::WalkAgent>(iEntity);
	if (agent == nullptr) {
		const auto* hierarchy = m_scene.m_registry.try_get<component::Hierarchy>(iEntity);
		if (hierarchy == nullptr || hierarchy->parentId == core::UUID{0})
			return false;
		const Entity parent = m_scene.findEntityByUUID(hierarchy->parentId);
		agent = parent ? m_scene.m_registry.try_get<component::WalkAgent>(static_cast<entt::entity>(parent)) : nullptr;
	}
	if (agent == nullptr)
		return false;
	const Entity area = m_scene.findEntityByUUID(agent->area);
	return area && area.hasComponent<component::WalkArea>() && area.getComponent<component::WalkArea>().depthSort;
}

void SceneRenderer::renderMeshes(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (!rendering().get3D().isShadowPass())
		m_lodViewProjection = rendering().get3D().getViewProjection();
	m_scene.m_cullingStats.meshesInFrustum =
			Scene::markVisible(m_scene.m_meshIndex, getCullingViewProjection(rendering().get3D().getViewProjection()),
							   m_scene.m_meshVisible);
	// The outline mask draws the parts of its subtree one by one, never through their merge.
	const bool merges = drawsMergesOf(m_meshFilterRoot);
	for (const auto view = m_scene.m_registry.view<component::Transform, component::MeshRenderer>();
		 const auto entity: view) {
		// The spatial index knows the place of a part before its bend: the renderer culls it from its drawn box.
		const bool visible = Scene::isMarkedVisible(m_scene.m_meshVisible, entity) || getBentPart(entity) != nullptr;
		if ((merges && isMergedPart(entity)) || !visible)
			continue;
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode) || !layerAccepts(ent))
			continue;
		if (m_meshFilterRoot != entt::null && !m_scene.isInSubtree(entity, m_meshFilterRoot))
			continue;
		if (isLeftOutOfShadowPass(entity))
			continue;
		auto& meshRenderer = view.get<component::MeshRenderer>(entity);
		if (!meshRenderer.mesh)
			continue;
		const math::mat4 model = drawnMeshModel(ent);
		auto& mesh = *meshRenderer.mesh;
		const size_t lod =
				mesh.getLodCount() > 0
						? mesh.selectLod(rendering().getQuality().biasedScreenSize(getScreenSize(mesh, model)))
						: 0;
		const auto* animator = m_scene.m_registry.try_get<component::Animator>(entity);
		const bool skinned =
				mesh.isSkinned() && animator != nullptr && animator->hasPose(mesh.getSkeleton()->getBoneCount());
		const uint32_t firstMatrix = skinned ? rendering().getMesh().pushSkin(animator->skinMatrices) : 0;
		const bool flat = isFlatInDepth(entity);
		const uint32_t partLook = getPartLook(entity);
		const auto submeshCount = std::min(mesh.getSubmeshes().size(), meshRenderer.materials.size());
		if (recordsMotions()) {
			recordMotion(entity, model, std::ranges::any_of(meshRenderer.materials, [](const auto& iSlot) -> bool {
							 return iSlot.resolved && iSlot.resolved->isBlended();
						 }));
		}
		for (size_t index = 0; index < submeshCount; ++index) {
			const auto& slot = meshRenderer.materials[index];
			if (!slot.resolved)
				continue;
			const renderer::MeshDrawParams params{.tint = meshRenderer.color,
												  .entityId = static_cast<int>(entity),
												  .material = slot.resolved.get(),
												  .flatDepth = flat,
												  .partLook = partLook};
			if (skinned)
				rendering().getMesh().drawSkinnedSubmesh(mesh, index, lod, model, firstMatrix, params);
			else
				rendering().getMesh().drawSubmesh(mesh, index, lod, model, params);
		}
	}
	if (merges) {
		renderMergedAssemblies();
		if (!rendering().get3D().isShadowPass())
			renderImpostors();
	}
	// The scattered objects and the debris stay in the kept maps, and are no part of a craft in a flow.
	if (m_shadowCasters == ShadowCasters::Moving || m_flowPass)
		return;
	renderPlanetScatter(iEditorMode);
	renderDebrisFields(iEditorMode);
	renderPolylines(iEditorMode);
}

void SceneRenderer::preparePlanetScatter() {
	++m_scatterFrame;
	m_scatterBudget = g_scatterBuildBudget;
	auto& cache = m_scene.mp_engineContext->getMeshCache();
	std::erase_if(m_planetScatter, [this](const auto& iEntry) -> bool {
		return !m_scene.m_registry.valid(iEntry.first) || !m_scene.m_registry.all_of<component::Planet>(iEntry.first) ||
			   m_scene.m_registry.get<component::Planet>(iEntry.first).settings.scatter.empty();
	});
	for (const auto [handle, planet]: m_scene.m_registry.view<component::Planet>().each()) {
		if (planet.settings.scatter.empty())
			continue;
		auto& state = m_planetScatter[handle];
		if (planet.m_runtime.terrain && planet.m_runtime.terrain->isFar()) {
			for (auto& rule: state.rules)
				if (std::erase_if(rule.cells, [](const auto& iCell) -> bool { return !iCell.second.pending; }) > 0)
					state.surface->getScatterCache().clear();
		}
		const auto& surface = planet.m_runtime.surface;
		if (state.surface != surface) {
			state.surface = surface;
			state.rules.clear();
			++m_scatterRevision;
		}
		state.rules.resize(planet.settings.scatter.size());
		for (size_t index = 0; index < state.rules.size(); ++index) {
			auto& rule = state.rules[index];
			rule.updatedEye.reset();
			const auto authored = planet.settings.scatter[index].clamped();
			if (rule.rule != authored) {
				++m_scatterRevision;
				rule.cells.clear();
				rule.selectedEye.reset();
				if (rule.rule.mesh != authored.mesh)
					rule.mesh.reset();
				rule.rule = authored;
			}
			if (rule.mesh && rule.mesh->isStale())
				rule.mesh.reset();
			if (!rule.mesh && !rule.rule.mesh.empty())
				rule.mesh = cache.get(rule.rule.mesh);
			updateScatterImpostor(rule);
			if (!rule.mesh)
				continue;
			for (size_t submesh = 0; submesh < rule.mesh->getSubmeshes().size(); ++submesh) {
				const auto& material = rule.mesh->getFileMaterial(submesh);
				std::ignore = rule.mesh->getSubmeshMesh(submesh, material && material->isBlended());
			}
		}
	}
	// The map holds the last reference once no rule uses an atlas.
	std::erase_if(m_scatterImpostors, [](const auto& iEntry) -> bool { return iEntry.second.use_count() == 1; });
	m_scene.m_cullingStats.scatterAtlases = static_cast<uint32_t>(m_scatterImpostors.size());
}

void SceneRenderer::updateScatterRule(const entt::entity iPlanet, const shared<const renderer::PlanetSurface>& iSurface,
									  PlanetScatterState::Rule& ioRule, const math::vec3d& iEye) {
	// Every pass of a view shares its eye.
	if (ioRule.updatedEye && *ioRule.updatedEye == iEye)
		return;
	ioRule.updatedEye = iEye;
	collectScatterCells(iPlanet, ioRule, iEye);
	selectRuleCells(*iSurface, ioRule, iEye);
	for (const auto& key: ioRule.selected) {
		auto& cell = ioRule.cells[key.packed()];
		cell.lastUsed = m_scatterFrame;
		if (!cell.placed && !cell.pending && m_scatterBudget > 0) {
			--m_scatterBudget;
			requestScatterCell(iSurface, ioRule, key, cell);
			if (cell.placed)
				noteScatterArrival(iPlanet, ioRule, iEye, *cell.placed);
		}
	}
	// A cell a worker places stays until it comes back.
	std::erase_if(ioRule.cells, [this](const auto& iCell) -> bool {
		return !iCell.second.pending && iCell.second.lastUsed + renderer::PlanetTerrain::g_cacheFrames < m_scatterFrame;
	});
}

void SceneRenderer::drawScatterRule(const entt::entity iPlanet, const PlanetScatterState::Rule& iRule,
									const component::PlanetFrame& iFrame, const math::vec3d& iEye,
									const math::Frustum& iFrustum) {
	const bool shadowPass = rendering().get3D().isShadowPass();
	auto& scatter = rendering().getMesh().getScatter();
	const bool gpu = scatter.isGpu() && renderer::utils::ScatterCullingPass::canDraw(*iRule.mesh);
	if (gpu && shadowPass && rendering().get3D().isBlendedDepthOnly())
		return;
	const auto toFloat = [](const math::vec3d& iVector) -> math::vec3 {
		return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
	};
	const ScatterView view{
			.axisX = toFloat(iFrame.axisX),
			.axisY = toFloat(iFrame.axisY),
			.axisZ = toFloat(iFrame.axisZ),
			.depthRow = {m_lodViewProjection(3, 0), m_lodViewProjection(3, 1), m_lodViewProjection(3, 2),
						 m_lodViewProjection(3, 3)},
			.sizeScale = rendering().getQuality().biasedScreenSize(
					math::vec3{m_lodViewProjection(1, 0), m_lodViewProjection(1, 1), m_lodViewProjection(1, 2)}.norm()),
			.reach = shadowPass ? getScatterShadowReach(iRule) : iRule.rule.distance,
			.fadeReach = iRule.rule.distance,
			.minScale = iRule.rule.minScale,
			.maxScale = iRule.rule.maxScale,
			.mesh = iRule.mesh.get(),
			.impostor = !shadowPass && iRule.impostor && iRule.impostor->isCaptured() ? iRule.impostor.get() : nullptr,
			.impostorDistance = iRule.rule.impostorDistance};
	const auto meshRadius = static_cast<double>(iRule.mesh->getBoundingRadius() * iRule.rule.maxScale);
	m_scatterModels.clear();
	m_scatterCells.clear();
	for (const auto& key: iRule.selected) {
		const auto& placed = iRule.cells.at(key.packed()).placed;
		if (!placed || placed->instances.empty() ||
			(placed->centre - iEye).norm() - placed->extent > static_cast<double>(view.reach))
			continue;
		const math::vec3d centre = iFrame.toWorld(placed->centre) - getViewOrigin();
		if (!renderer::isPlanetChunkInView(iFrustum, centre, placed->extent + meshRadius))
			continue;
		if (gpu)
			m_scatterCells.push_back(
					{.placed = placed, .centre = toFloat(centre), .eye = toFloat(iEye - placed->centre)});
		else
			m_scatterModels.addCell(*placed, toFloat(centre), toFloat(iEye - placed->centre));
	}
	if (gpu) {
		scatter.queue(view, *iRule.mesh, static_cast<int32_t>(iPlanet), m_scatterCells);
		m_scatterCells.clear();
		return;
	}
	m_scatterModels.compute(view, m_scene.mp_taskScheduler);
	const auto& models = m_scatterModels.getModels();
	for (size_t lod = 0; lod < models.size(); ++lod) {
		if (models[lod].empty())
			continue;
		for (size_t submesh = 0; submesh < iRule.mesh->getSubmeshes().size(); ++submesh)
			if (const auto& material = iRule.mesh->getFileMaterial(submesh); material)
				rendering().getMesh().drawSubmeshCopies(
						*iRule.mesh, submesh, lod, models[lod],
						{.entityId = static_cast<int>(iPlanet), .material = material.get()});
	}
	if (const auto& cards = m_scatterModels.getCards(); !cards.models.empty())
		rendering().getMesh().drawSubmeshCopies(
				*iRule.impostor->getCardMesh(), 0, 0, cards.models, cards.tiles,
				{.entityId = static_cast<int>(iPlanet), .material = iRule.impostor->getMaterial().get()});
}

void SceneRenderer::renderPlanetScatter(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (m_planetScatter.empty() || mp_renderCamera == nullptr ||
		(!m_currentLayerName.empty() &&
		 !isFirstMeshLayer(rendering().getRenderStack().getLayers(), m_currentLayerName)))
		return;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eye = getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	const bool shadowPass = rendering().get3D().isShadowPass();
	const auto frustum = math::Frustum::fromViewProjection(rendering().get3D().getViewProjection());
	for (auto& [handle, state]: m_planetScatter) {
		const Entity entity{handle, &m_scene};
		if (state.surface == nullptr || !m_scene.isEffectivelyVisible(entity, iEditorMode))
			continue;
		const auto& planet = m_scene.m_registry.get<component::Planet>(handle);
		const auto frame = component::getPlanetFrame(m_scene, entity);
		if (renderer::placePlanet(planet.settings, frame.centre - eye).scaledSpace)
			continue;
		const math::vec3d localEye = frame.toLocal(eye);
		for (auto& rule: state.rules) {
			if (!rule.mesh || (shadowPass && !rule.rule.castShadows))
				continue;
			updateScatterRule(handle, state.surface, rule, localEye);
			drawScatterRule(handle, rule, frame, localEye, frustum);
		}
	}
}

void SceneRenderer::selectRuleCells(const renderer::PlanetSurface& iSurface, PlanetScatterState::Rule& ioRule,
									const math::vec3d& iEye) {
	// Kept while the eye stays within the margin the cells were selected with.
	const double margin = static_cast<double>(ioRule.rule.distance) * 0.05;
	if (ioRule.selectedEye && (*ioRule.selectedEye - iEye).norm() <= margin)
		return;
	ioRule.selectedEye = iEye;
	renderer::selectScatterCells(iSurface, ioRule.rule, iEye, ioRule.selected, margin);
	const math::vec3d up = iEye.normalized();
	std::ranges::sort(ioRule.selected, std::ranges::greater{}, [&up](const renderer::PlanetChunkKey& iKey) -> double {
		return renderer::getChunkDirection(iKey) * up;
	});
}

void SceneRenderer::noteScatterArrival(const entt::entity iPlanet, const PlanetScatterState::Rule& iRule,
									   const math::vec3d& iEye, const renderer::PlanetScatterCell& iCell) {
	if (!iRule.rule.castShadows || !iRule.mesh || iCell.instances.empty())
		return;
	const float reach = getScatterShadowReach(iRule);
	const double radius = iCell.extent + static_cast<double>(iRule.mesh->getBoundingRadius() * iRule.rule.maxScale);
	if ((iCell.centre - iEye).norm() - radius > static_cast<double>(reach))
		return;
	m_scatterArrivals.push_back({.planet = iPlanet, .centre = iCell.centre, .radius = radius});
	++m_scatterArrivalCount;
	if (m_scatterArrivals.size() > g_maxScatterArrivals)
		m_scatterArrivals.pop_front();
}

void SceneRenderer::collectScatterCells(const entt::entity iPlanet, PlanetScatterState::Rule& ioRule,
										const math::vec3d& iEye) {
	std::vector<std::pair<uint64_t, shared<const renderer::PlanetScatterCell>>> done;
	{
		const std::lock_guard<std::mutex> lock{ioRule.inbox->mutex};
		done.swap(ioRule.inbox->done);
	}
	for (auto& [packed, placed]: done) {
		if (placed)
			noteScatterArrival(iPlanet, ioRule, iEye, *placed);
		auto& cell = ioRule.cells[packed];
		cell.placed = std::move(placed);
		cell.pending = false;
		if (cell.lastUsed == 0)
			cell.lastUsed = m_scatterFrame;
	}
}

void SceneRenderer::requestScatterCell(const shared<const renderer::PlanetSurface>& iSurface,
									   PlanetScatterState::Rule& ioRule, const renderer::PlanetChunkKey& iKey,
									   PlanetScatterState::Cell& ioCell) const {
	auto* scheduler = m_scene.mp_taskScheduler;
	ioCell.placed = scheduler == nullptr ? renderer::getScatterCell(*iSurface, ioRule.rule, iKey)
										 : renderer::findScatterCell(*iSurface, ioRule.rule, iKey);
	if (ioCell.placed)
		return;
	ioCell.pending = true;
	scheduler->pushTask(
			core::task::Task{[surface = iSurface, rule = ioRule.rule, inbox = ioRule.inbox, iKey]() -> void {
				auto placed = renderer::getScatterCell(*surface, rule, iKey);
				const std::lock_guard<std::mutex> lock{inbox->mutex};
				inbox->done.emplace_back(iKey.packed(), std::move(placed));
			}});
}

void SceneRenderer::prepareDebrisFields() {
	auto& cache = m_scene.mp_engineContext->getMeshCache();
	std::erase_if(m_debris, [this](const auto& iEntry) -> bool {
		return !m_scene.m_registry.valid(iEntry.first) ||
			   !m_scene.m_registry.all_of<component::DebrisField>(iEntry.first);
	});
	for (const auto [handle, field]: m_scene.m_registry.view<component::DebrisField>().each()) {
		auto& state = m_debris[handle];
		// The clock moves the rows without placing them again.
		auto authored = field.clamped();
		authored.time = 0.0;
		if (state.field != authored) {
			state.cells.clear();
			if (state.field.mesh != authored.mesh)
				state.mesh.reset();
			state.field = authored;
		}
		if (state.mesh && state.mesh->isStale())
			state.mesh.reset();
		if (!state.mesh && !state.field.mesh.empty())
			state.mesh = cache.get(state.field.mesh);
		if (!state.mesh)
			continue;
		for (size_t submesh = 0; submesh < state.mesh->getSubmeshes().size(); ++submesh) {
			const auto& material = state.mesh->getFileMaterial(submesh);
			std::ignore = state.mesh->getSubmeshMesh(submesh, material && material->isBlended());
		}
	}
}

namespace {

// The gravitational parameter a ring circles: its own, else the one of a gravity source of the entity or its parent.
auto debrisParameter(const Scene& iScene, const Entity& iEntity, const component::DebrisField& iField) -> double {
	if (iField.gravitationalParameter > 0.0)
		return iField.gravitationalParameter;
	const auto parentId = iEntity.getComponent<component::Hierarchy>().parentId;
	const Entity parent = parentId != core::UUID{0} ? iScene.findEntityByUUID(parentId) : Entity{};
	for (const Entity& holder: {iEntity, parent})
		if (holder && holder.hasComponent<component::GravitySource>())
			return holder.getComponent<component::GravitySource>().getGravitationalParameter();
	return 0.0;
}

// A world direction of the field turned by the orbit of its cell about its Y axis.
auto turnedAxis(const component::PlanetFrame& iFrame, const math::vec3d& iLocal, const double iCosine,
				const double iSine) -> math::vec3d {
	return iFrame.toWorldDirection(
			{iLocal.x() * iCosine - iLocal.z() * iSine, iLocal.y(), iLocal.x() * iSine + iLocal.z() * iCosine});
}

// World matrix of an object of the field at a place relative to the view origin, turned by the orbit of its cell.
auto debrisModel(const component::PlanetFrame& iFrame, const component::DebrisObject& iObject,
				 const math::vec3d& iPlace, const double iCosine, const double iSine) -> math::mat4 {
	const auto x = static_cast<double>(iObject.rotation.x());
	const auto y = static_cast<double>(iObject.rotation.y());
	const auto z = static_cast<double>(iObject.rotation.z());
	const auto w = static_cast<double>(iObject.rotation.w());
	const std::array axes{
			turnedAxis(iFrame, {1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y + w * z), 2.0 * (x * z - w * y)}, iCosine,
					   iSine),
			turnedAxis(iFrame, {2.0 * (x * y - w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z + w * x)}, iCosine,
					   iSine),
			turnedAxis(iFrame, {2.0 * (x * z + w * y), 2.0 * (y * z - w * x), 1.0 - 2.0 * (x * x + y * y)}, iCosine,
					   iSine)};
	math::mat4 model = math::identity<float, 4>();
	for (size_t row = 0; row < 3; ++row) {
		for (size_t column = 0; column < 3; ++column)
			model(row, column) = static_cast<float>(axes[column][row]) * iObject.scale;
		model(row, 3) = static_cast<float>(iPlace[row]);
	}
	return model;
}

}// namespace

auto getDrawnRailsTime(const Scene& iScene) -> double {
	const auto alpha = static_cast<double>(physics::PhysicCommand::getInterpolationAlpha(iScene));
	if (alpha >= 1.0 || iScene.status != Scene::Status::Playing)
		return iScene.getRailsTime();
	const double tick = iScene.getSimulationClock().getStepSeconds() * iScene.getRailsFactor();
	return iScene.getRailsTime() - tick * (1.0 - std::max(alpha, 0.0));
}

auto SceneRenderer::getDebrisSeconds(const entt::entity iEntity, DebrisState& ioState) const -> double {
	if (!ioState.field.ownClock)
		return getDrawnRailsTime(m_scene);
	const double time = m_scene.m_registry.get<component::DebrisField>(iEntity).time;
	if (m_scene.status != Scene::Status::Playing) {
		ioState.clock = {};
		return time;
	}
	ioState.clock.update(time, m_scene.getSimulationClock().getTotalTickCount());
	return ioState.clock.at(static_cast<double>(physics::PhysicCommand::getInterpolationAlpha(m_scene)));
}

void SceneRenderer::renderDebrisFields(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (m_debris.empty() || mp_renderCamera == nullptr ||
		(!m_currentLayerName.empty() &&
		 !isFirstMeshLayer(rendering().getRenderStack().getLayers(), m_currentLayerName)))
		return;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eye = getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	++m_debrisFrame;
	for (auto& [handle, state]: m_debris) {
		const Entity entity{handle, &m_scene};
		if (!state.mesh || !m_scene.isEffectivelyVisible(entity, iEditorMode))
			continue;
		const double seconds = getDebrisSeconds(handle, state);
		const auto frame = component::getPlanetFrame(m_scene, entity);
		const double parameter = debrisParameter(m_scene, entity, state.field);
		const math::vec3d localEye = frame.toLocal(eye);
		std::optional<math::vec3d> moon;
		if (state.field.liftEntity != core::UUID{0})
			if (const Entity lifter = m_scene.findEntityByUUID(state.field.liftEntity); lifter)
				moon = frame.toLocal(m_scene.getEntityWorldPosition(lifter));
		component::selectDebrisCells(state.field, localEye, parameter, seconds, m_debrisCells);
		const auto reach = static_cast<double>(state.field.distance);
		for (const auto& key: m_debrisCells) {
			auto& cell = state.cells[key.packed()];
			if (cell.lastUsed == 0)
				cell.objects = component::fillDebrisCell(state.field, key);
			cell.lastUsed = m_debrisFrame;
			const double turn = component::getDebrisTurn(state.field, key, parameter, seconds);
			const double cosine = std::cos(turn);
			const double sine = std::sin(turn);
			for (const auto& object: cell.objects) {
				const math::vec3d& at = object.position;
				math::vec3d local{at.x() * cosine - at.z() * sine, at.y(), at.x() * sine + at.z() * cosine};
				if (moon)
					local.y() += component::getDebrisLift(state.field, local, *moon);
				if ((local - localEye).norm() > reach)
					continue;
				const math::mat4 model =
						debrisModel(frame, object, frame.toWorld(local) - getViewOrigin(), cosine, sine);
				drawScatterMesh(rendering(), *state.mesh, model, static_cast<int>(handle));
			}
		}
		std::erase_if(state.cells, [this](const auto& iCell) -> bool {
			return iCell.second.lastUsed + renderer::PlanetTerrain::g_cacheFrames < m_debrisFrame;
		});
	}
}

void SceneRenderer::renderPolylines(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const auto view = m_scene.m_registry.view<component::Transform, component::Polyline>();
	if (view.begin() == view.end() || rendering().get3D().isShadowPass() || m_polylinesAfterComposite)
		return;
	const float viewportHeight =
			mp_drawnTarget != nullptr && mp_drawnTarget->m_framebuffer
					? static_cast<float>(mp_drawnTarget->m_framebuffer->getSpecification().size.y())
					: static_cast<float>(m_scene.m_viewportSize.y());
	for (const auto entity: view) {
		const auto& line = view.get<component::Polyline>(entity);
		if (!line.enabled || line.points.size() < 2)
			continue;
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode) || !layerAccepts(ent))
			continue;
		if (m_meshFilterRoot != entt::null && !m_scene.isInSubtree(entity, m_meshFilterRoot))
			continue;
		renderer::PolylineDrawSettings settings{.color = line.color,
												.width = line.width,
												.screenWidth = line.screenWidth,
												.viewportHeight = viewportHeight,
												.dashLength = line.dashLength,
												.gapLength = line.gapLength,
												.emissive = line.emissive,
												.closed = line.closed,
												.model = std::nullopt,
												.origin = getViewOrigin(),
												.entityId = static_cast<int32_t>(entity)};
		if (line.space == component::Polyline::Space::Local) {
			settings.model = drawnWorld(ent)();
			recordMotion(entity, *settings.model, true);
		}
		rendering().getMesh().drawPolyline(line.points, settings);
	}
}

void SceneRenderer::renderVoxelWorlds(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (m_scene.mp_engineContext == nullptr)
		return;
	for (const auto view = m_scene.m_registry.view<component::Transform, component::VoxelWorld>();
		 const auto entity: view) {
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		auto& voxelWorld = view.get<component::VoxelWorld>(entity);
		const math::Transform worldTransform = drawnWorld(ent);
		recordMotion(entity, worldTransform(), false);
		rendering().getVoxel().drawVoxelWorld(m_scene.mp_engineContext->getVoxelMeshCache(), voxelWorld, worldTransform,
											  static_cast<int>(entity));
	}
}

void SceneRenderer::renderOverlays(const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	const bool navigationDebug = m_scene.m_navigation != nullptr && m_scene.m_navigation->isDebugVisible();
	if (navigationDebug) {
		// The graph lies on the ground of the isometric view: the lines go through the camera the isometric layer draws with.
		std::optional<renderer::IsometricCamera> isometricCamera;
		for (const auto& layer: rendering().getRenderStack().getLayers()) {
			if (const auto* isometric = dynamic_cast<const renderer::RendererIsometricLayer*>(layer.get());
				isometric != nullptr) {
				isometricCamera = isometric->makeCamera(iCamera);
				break;
			}
		}
		rendering().get2D().beginScene(isometricCamera.has_value() ? *isometricCamera : iCamera);
		nav::drawNavigationGraph(m_scene);
		nav::drawNavigationRoutes(m_scene);
		nav::drawWalkAreas(m_scene);
		nav::drawNavMeshes(m_scene);
		rendering().get2D().endScene();
	}
	if (!m_scene.m_hasVoxelHighlight && !m_scene.m_showCrosshair && !m_scene.m_interactionHighlight)
		return;
	const math::vec4 cameraPos4 = inverse(iCamera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 cameraPos{cameraPos4.x(), cameraPos4.y(), cameraPos4.z()};
	rendering().get2D().beginScene(iCamera);

	if (m_scene.m_hasVoxelHighlight) {
		constexpr float pad = 0.004f;
		const float lx = static_cast<float>(m_scene.m_voxelHighlightBlock.x()) - pad;
		const float ly = static_cast<float>(m_scene.m_voxelHighlightBlock.y()) - pad;
		const float lz = static_cast<float>(m_scene.m_voxelHighlightBlock.z()) - pad;
		const float hx = lx + 1.f + 2.f * pad;
		const float hy = ly + 1.f + 2.f * pad;
		const float hz = lz + 1.f + 2.f * pad;
		const std::array<math::vec3, 8> c{math::vec3{lx, ly, lz}, math::vec3{hx, ly, lz}, math::vec3{hx, hy, lz},
										  math::vec3{lx, hy, lz}, math::vec3{lx, ly, hz}, math::vec3{hx, ly, hz},
										  math::vec3{hx, hy, hz}, math::vec3{lx, hy, hz}};
		struct Face {
			math::vec3i normal;
			std::array<int, 4> corners;
		};
		constexpr std::array<Face, 6> faces{Face{{0, 0, -1}, {0, 1, 2, 3}}, Face{{0, 0, 1}, {4, 5, 6, 7}},
											Face{{0, -1, 0}, {0, 1, 5, 4}}, Face{{0, 1, 0}, {3, 2, 6, 7}},
											Face{{-1, 0, 0}, {0, 3, 7, 4}}, Face{{1, 0, 0}, {1, 2, 6, 5}}};
		const math::vec4 color{0.96f, 0.96f, 1.f, 0.9f};
		// Outline only the face the ray hit (its outward normal matches the recorded hit normal).
		for (const auto& face: faces) {
			if (face.normal != m_scene.m_voxelHighlightNormal)
				continue;
			for (size_t e = 0; e < 4; ++e)
				rendering().get2D().drawLine({.point1 = c[static_cast<size_t>(face.corners[e])],
											  .point2 = c[static_cast<size_t>(face.corners[(e + 1) % 4])],
											  .color = color});
		}
	}

	if (m_scene.m_interactionHighlight) {
		constexpr float pad = 0.01f;
		const math::vec3 low = m_scene.m_interactionHighlight->min() - math::vec3{pad, pad, pad};
		const math::vec3 high = m_scene.m_interactionHighlight->max() + math::vec3{pad, pad, pad};
		const std::array<math::vec3, 8> corner{
				math::vec3{low.x(), low.y(), low.z()},    math::vec3{high.x(), low.y(), low.z()},
				math::vec3{high.x(), high.y(), low.z()},  math::vec3{low.x(), high.y(), low.z()},
				math::vec3{low.x(), low.y(), high.z()},   math::vec3{high.x(), low.y(), high.z()},
				math::vec3{high.x(), high.y(), high.z()}, math::vec3{low.x(), high.y(), high.z()}};
		constexpr std::array<std::pair<size_t, size_t>, 12> edges{
				{{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}}};
		const math::vec4 color{1.f, 0.82f, 0.4f, 0.95f};
		for (const auto& [from, to]: edges)
			rendering().get2D().drawLine({.point1 = corner[from], .point2 = corner[to], .color = color});
	}

	if (m_scene.m_showCrosshair) {
		const math::mat4 invView = inverse(iCamera.getView());
		const auto toWorldDir = [&](const float iX, const float iY, const float iZ) -> math::vec3 {
			const math::vec4 v = invView * math::vec4{iX, iY, iZ, 0.f};
			return math::vec3{v.x(), v.y(), v.z()}.normalized();
		};
		const math::vec3 right = toWorldDir(1.f, 0.f, 0.f);
		const math::vec3 up = toWorldDir(0.f, 1.f, 0.f);
		const math::vec3 forward = toWorldDir(0.f, 0.f, -1.f);
		// Size the cross from the vertical FOV so it keeps a constant on-screen size at the fixed placement distance.
		const float proj11 = iCamera.getProjection()(1, 1);
		constexpr float distance = 1.f;
		const float halfHeight = proj11 > 0.001f ? distance / proj11 : distance * 0.4f;
		const float arm = halfHeight * 0.03f;
		const float gap = arm * 0.35f;
		const math::vec3 center = cameraPos + forward * distance;
		const math::vec4 color{1.f, 1.f, 1.f, 0.9f};
		rendering().get2D().drawLine({.point1 = center - right * arm, .point2 = center - right * gap, .color = color});
		rendering().get2D().drawLine({.point1 = center + right * gap, .point2 = center + right * arm, .color = color});
		rendering().get2D().drawLine({.point1 = center - up * arm, .point2 = center - up * gap, .color = color});
		rendering().get2D().drawLine({.point1 = center + up * gap, .point2 = center + up * arm, .color = color});
	}

	rendering().get2D().endScene();
}

void SceneRenderer::renderToast() {
	OWL_PROFILE_FUNCTION()

	if (m_scene.m_toastTimer <= 0.f || m_scene.m_toastMessage.empty() || m_scene.m_viewportSize.x() == 0 ||
		m_scene.m_viewportSize.y() == 0)
		return;
	const auto vpW = static_cast<float>(m_scene.m_viewportSize.x());
	const auto vpH = static_cast<float>(m_scene.m_viewportSize.y());
	const renderer::CameraOrtho overlay{0.f, vpW, 0.f, vpH};
	constexpr float kTextHeight = 28.f;
	math::Transform textTransform;
	textTransform.translation() = math::vec3{vpW * 0.5f, vpH - kTextHeight * 1.5f, 0.f};
	textTransform.scale() = math::vec3{kTextHeight, kTextHeight, 1.f};
	const auto font = app::Application::get().getFontLibrary().getDefaultFont();
	rendering().get2D().beginScene(overlay);
	rendering().get2D().drawString({.transform = textTransform,
									.text = m_scene.m_toastMessage,
									.font = font,
									.color = math::vec4{1.f, 1.f, 0.6f, 1.f},
									.entityId = 0});
	rendering().get2D().endScene();
}

void SceneRenderer::renderRaycastSprites(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const auto resolveSize = [](const math::vec2& iOverride, const math::vec3& iScale) -> math::vec2 {
		if (iOverride.x() > 0.f && iOverride.y() > 0.f)
			return iOverride;
		return {iScale.x(), iScale.y()};
	};
	thread_local std::vector<renderer::RaycastSpriteData> raycastSprites;
	raycastSprites.clear();
	for (const auto view = m_scene.m_registry.view<component::Transform, component::SpriteRenderer>();
		 const auto entity: view) {
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& sprite = view.get<component::SpriteRenderer>(entity);
		if (!sprite.texture)
			continue;
		const math::Transform worldTransform = drawnWorld(ent);
		raycastSprites.push_back({.worldPosition = {worldTransform.translation().x(), worldTransform.translation().y()},
								  .worldZOffset = worldTransform.translation().z() + sprite.raycastZOffset,
								  .worldSize = resolveSize(sprite.raycastSize, worldTransform.scale()),
								  .tint = sprite.color,
								  .texture = sprite.texture,
								  .entityId = static_cast<int>(entity)});
	}
	for (const auto view = m_scene.m_registry.view<component::Transform, component::AnimatedSpriteRenderer>();
		 const auto entity: view) {
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& anim = view.get<component::AnimatedSpriteRenderer>(entity);
		if (!anim.texture)
			continue;
		const math::Transform worldTransform = drawnWorld(ent);
		const uint32_t safeCols = std::max(anim.columns, 1u);
		const uint32_t safeRows = std::max(anim.rows, 1u);
		const uint32_t frame = std::clamp(anim.m_currentFrame, anim.firstFrame, anim.lastFrame);
		const uint32_t cellCol = frame % safeCols;
		const uint32_t cellRow = frame / safeCols;
		const float uMin = static_cast<float>(cellCol) / static_cast<float>(safeCols);
		const float uMax = static_cast<float>(cellCol + 1) / static_cast<float>(safeCols);
		const float vMax = 1.0f - static_cast<float>(cellRow) / static_cast<float>(safeRows);
		const float vMin = 1.0f - static_cast<float>(cellRow + 1) / static_cast<float>(safeRows);
		raycastSprites.push_back({.worldPosition = {worldTransform.translation().x(), worldTransform.translation().y()},
								  .worldZOffset = worldTransform.translation().z() + anim.raycastZOffset,
								  .worldSize = resolveSize(anim.raycastSize, worldTransform.scale()),
								  .tint = anim.color,
								  .texture = anim.texture,
								  .textureCoords = {math::vec2{uMin, vMin}, math::vec2{uMax, vMin},
													math::vec2{uMax, vMax}, math::vec2{uMin, vMax}},
								  .entityId = static_cast<int>(entity)});
	}
	rendering().getRaycast().drawSprites(raycastSprites);
	// The thread-local scratch must not keep textures alive past the frame (they would outlive the device).
	raycastSprites.clear();
}

namespace {
auto tileUvRectFromTileset(const Tileset& iTileset, const uint32_t iTileIndex) -> math::vec4 {
	const auto corners = iTileset.getTileUv(iTileIndex);
	return math::vec4{corners[0].x(), corners[0].y(), corners[2].x(), corners[2].y()};
}
}// namespace

void SceneRenderer::renderRaycastDynamicWalls(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	thread_local std::vector<renderer::RaycastDynamicWallData> walls;
	walls.clear();
	for (const auto view = m_scene.m_registry.view<component::Transform, component::RaycastPushWall>();
		 const auto entity: view) {
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& push = view.get<component::RaycastPushWall>(entity);
		if (!push.tileset || !push.tileset->texture)
			continue;
		const math::Transform worldTransform = drawnWorld(ent);
		walls.push_back({.worldCenter = {worldTransform.translation().x(), worldTransform.translation().y()},
						 .halfExtent = {std::max(1e-3f, worldTransform.scale().x() * 0.5f),
										std::max(1e-3f, worldTransform.scale().y() * 0.5f)},
						 .texture = push.tileset->texture,
						 .uvRect = tileUvRectFromTileset(*push.tileset, push.tileIndex),
						 .tint = math::vec4{1.f, 1.f, 1.f, 1.f},
						 .wallHeight = 1.f,
						 .entityId = static_cast<int>(entity)});
	}
	rendering().getRaycast().drawDynamicWalls(walls);
	walls.clear();

	// Doors — 2 static laterals + 1 moving plate per door cell, route to drawDoors.
	thread_local std::vector<renderer::RaycastDoorData> doors;
	doors.clear();
	for (const auto view = m_scene.m_registry.view<component::Transform, component::RaycastDoor>();
		 const auto entity: view) {
		const Entity ent{entity, &m_scene};
		if (!m_scene.isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& door = view.get<component::RaycastDoor>(entity);
		if (!door.tileset || !door.tileset->texture)
			continue;
		const math::Transform worldTransform = drawnWorld(ent);
		doors.push_back({.openingDirection = static_cast<uint8_t>(door.openingDirection),
						 .cellCenter = {worldTransform.translation().x(), worldTransform.translation().y()},
						 .plateOffset = door.currentOffset,
						 .faceTexture = door.tileset->texture,
						 .faceUvRect = tileUvRectFromTileset(*door.tileset, door.faceTileIndex),
						 .lateralTexture = door.tileset->texture,
						 .lateralUvRect = tileUvRectFromTileset(*door.tileset, door.lateralTileIndex),
						 .tint = math::vec4{1.f, 1.f, 1.f, 1.f},
						 .wallHeight = 1.f,
						 .entityId = static_cast<int>(entity)});
	}
	rendering().getRaycast().drawDoors(doors);
	doors.clear();
}

}// namespace owl::scene::render
