/**
 * @file RendererParticles.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/RendererParticles.h"

#include "renderer/ClipSpace.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer3D.h"
#include "renderer/gpu/ComputeShader.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace owl::renderer {

struct ParticleGpuState {
	// Particle slots, written by the simulation only.
	shared<gpu::StorageBuffer> particles;
	// Trail points, written by the simulation only.
	shared<gpu::StorageBuffer> trails;
	// Sort items of an alpha-blended emitter.
	shared<gpu::StorageBuffer> order;
	// The step of the frame.
	shared<gpu::StorageBuffer> step;
	// The camera of the sort.
	shared<gpu::StorageBuffer> sortParams;
	// Capacity the buffers were made for.
	uint32_t capacity = 0;
	// Trail length the buffers were made for.
	uint32_t trailLength = 0;
};

inline namespace detail_rendererparticles {

constexpr auto g_rendererKey = "particles";
constexpr uint32_t g_sortSize = g_maxSortedParticles;
constexpr uint32_t g_groupSize = 64;

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct DrawUbo {
	math::mat4 viewProjection = math::identity<float, 4>();
	math::vec4 right{1.f, 0.f, 0.f, 0.f};
	math::vec4 up{0.f, 1.f, 0.f, 0.f};
	math::vec4 eye{0.f, 0.f, 0.f, 0.f};
	math::vec4 forward{0.f, 0.f, -1.f, 0.f};
	std::array<math::vec4, 4> emitter{};
	std::array<math::vec4, g_particleTableSize> colors{};
	std::array<math::vec4, g_particleTableSize / 4> sizes{};
	std::array<uint32_t, 4> config{0, 0, 0, 0};
	std::array<uint32_t, 4> trail{0, 0, 0, 0};
	math::vec4 trailParams{0.f, 0.f, 0.f, 0.f};
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	math::vec4 soft{0.f, 0.f, 1.f, 1.f};
	// rgb ambient light factor, w 1 when lit.
	math::vec4 light{1.f, 1.f, 1.f, 0.f};
	// rgb pre-exposed sun, w 1 in the shadow pass.
	math::vec4 sun{0.f, 0.f, 0.f, 0.f};
	// xyz direction the sun light travels.
	math::vec4 sunTravel{0.f, -1.f, 0.f, 0.f};
};

struct SortParams {
	math::vec4 eye{0.f, 0.f, 0.f, 0.f};
	math::vec4 forward{0.f, 0.f, -1.f, 0.f};
	std::array<math::vec4, 4> emitter{};
	std::array<uint32_t, 4> config{0, 0, 0, 0};
};

struct SortItem {
	float key = 0.f;
	uint32_t value = 0;
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	RendererParticles* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	shared<gpu::UniformBuffer> uniforms;
	std::array<shared<gpu::DrawData>, 2> particleDraws;
	std::array<shared<gpu::DrawData>, 2> trailDraws;
	shared<gpu::DrawData> shadowDraw;
	shared<gpu::ComputeShader> simulate;
	shared<gpu::ComputeShader> sortKeys;
	shared<gpu::ComputeShader> sort;
	shared<gpu::StorageBuffer> dummyParticles;
	shared<gpu::StorageBuffer> dummyOrder;
	shared<gpu::StorageBuffer> entityTrail;
	shared<gpu::Texture2D> white;
	shared<gpu::Texture2D> sceneDepth;
	DrawUbo ubo;
	RendererParticles::Stats stats;
	bool sceneOpen = false;
};


static auto columnsOf(const math::mat4& iMatrix) -> std::array<math::vec4, 4> {
	std::array<math::vec4, 4> columns{};
	for (size_t col = 0; col < 4; ++col)
		columns[col] = math::vec4{iMatrix(0, col), iMatrix(1, col), iMatrix(2, col), iMatrix(3, col)};
	return columns;
}

static auto drawIndexOf(const ParticleBlend iBlend) -> size_t { return iBlend == ParticleBlend::Alpha ? 1 : 0; }

static auto stateOf(const ParticleBlend iBlend) -> gpu::PipelineState {
	return {.blendMode = iBlend == ParticleBlend::Alpha ? gpu::BlendMode::Alpha : gpu::BlendMode::Additive,
			.depthTest = true,
			.depthWrite = false};
}

static void fillTables(DrawUbo& ioUbo, const ParticleTables& iTables) {
	ioUbo.colors = iTables.color;
	for (uint32_t index = 0; index < g_particleTableSize; ++index)
		ioUbo.sizes[index / 4][index % 4] = iTables.size[index];
}

static auto ensureGpuState(InternalData& ioData, ParticleSystem& ioSystem) -> ParticleGpuState* {
	const uint32_t capacity = ioSystem.getCapacity();
	const uint32_t trail = ioSystem.getTrailLength();
	if (capacity == 0)
		return nullptr;
	if (const auto& state = ioSystem.getGpuState(); state && state->capacity == capacity && state->trailLength == trail)
		return state.get();
	auto state = mkShared<ParticleGpuState>();
	state->capacity = capacity;
	state->trailLength = trail;
	state->particles = gpu::StorageBuffer::create(*ioData.device, capacity * static_cast<uint32_t>(sizeof(GpuParticle)),
												  1, g_rendererKey);
	state->trails = gpu::StorageBuffer::create(
			*ioData.device, std::max(capacity * trail, 1u) * static_cast<uint32_t>(sizeof(math::vec4)), 2,
			g_rendererKey);
	state->order = gpu::StorageBuffer::create(*ioData.device, g_sortSize * static_cast<uint32_t>(sizeof(SortItem)), 2,
											  g_rendererKey);
	state->step = gpu::StorageBuffer::create(*ioData.device, static_cast<uint32_t>(sizeof(ParticleStepParams)), 0,
											 g_rendererKey);
	state->sortParams =
			gpu::StorageBuffer::create(*ioData.device, static_cast<uint32_t>(sizeof(SortParams)), 0, g_rendererKey);
	if (!state->particles || !state->trails || !state->order || !state->step || !state->sortParams) {
		OWL_CORE_ERROR("RendererParticles: Failed to create the buffers of a system of {} particles.", capacity)
		return nullptr;
	}
	ioSystem.setGpuState(state);
	return state.get();
}

static auto makeDraw(InternalData& ioData, const char* iShader, const std::vector<int32_t>& iVertices,
					 std::vector<uint32_t> iIndices, const gpu::PipelineState& iState) -> shared<gpu::DrawData> {
	auto draw = gpu::DrawData::create(*ioData.device);
	draw->init({{"i_Index", gpu::ShaderDataType::Int}}, g_rendererKey, iIndices, iShader, iState);
	draw->setVertexData(iVertices.data(), static_cast<uint32_t>(iVertices.size() * sizeof(int32_t)));
	return draw;
}

}// namespace detail_rendererparticles

struct RendererParticles::Data : InternalData {};

RendererParticles::RendererParticles(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

RendererParticles::~RendererParticles() = default;

void RendererParticles::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data)
		shutdown();
	if (m_renderer.getDevice().getApi() == gpu::RenderAPI::Type::Null)
		return;
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 5> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = 2,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 2,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = 3,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
			gpu::BindingDecl{.binding = 4,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Vertex},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->uniforms = gpu::UniformBuffer::create(m_renderer.getDevice(), static_cast<uint32_t>(sizeof(DrawUbo)), 0,
												   g_rendererKey);
	const std::vector<int32_t> corners{0, 1, 2, 3};
	std::vector<int32_t> ribbon(size_t{2} * (g_maxTrailPoints + 1));
	for (size_t index = 0; index < ribbon.size(); ++index) ribbon[index] = static_cast<int32_t>(index);
	std::vector<uint32_t> ribbonIndices;
	ribbonIndices.reserve(size_t{6} * g_maxTrailPoints);
	for (uint32_t segment = 0; segment < g_maxTrailPoints; ++segment) {
		const uint32_t first = 2 * segment;
		for (const uint32_t offset: {0u, 1u, 2u, 2u, 1u, 3u}) ribbonIndices.push_back(first + offset);
	}
	for (const auto blend: {ParticleBlend::Additive, ParticleBlend::Alpha}) {
		mp_data->particleDraws[drawIndexOf(blend)] =
				makeDraw(*mp_data, "particle", corners, {0, 1, 2, 2, 3, 0}, stateOf(blend));
		mp_data->trailDraws[drawIndexOf(blend)] =
				makeDraw(*mp_data, "particle_trail", ribbon, ribbonIndices, stateOf(blend));
	}
	mp_data->shadowDraw = makeDraw(*mp_data, "particle", corners, {0, 1, 2, 2, 3, 0},
								   {.blendMode = gpu::BlendMode::Opaque, .depthTest = true, .depthWrite = true});
	mp_data->dummyParticles = gpu::StorageBuffer::create(m_renderer.getDevice(),
														 static_cast<uint32_t>(sizeof(GpuParticle)), 2, g_rendererKey);
	mp_data->dummyOrder = gpu::StorageBuffer::create(m_renderer.getDevice(), static_cast<uint32_t>(sizeof(SortItem)), 3,
													 g_rendererKey);
	mp_data->entityTrail = gpu::StorageBuffer::create(
			m_renderer.getDevice(), g_maxTrailPoints * static_cast<uint32_t>(sizeof(math::vec4)), 4, g_rendererKey);
	mp_data->white = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	uint32_t whiteData = 0xffffffff;
	mp_data->white->setData(&whiteData, sizeof(uint32_t));
	mp_data->simulate = gpu::ComputeShader::create(m_renderer.getDevice(), "particle_simulate", g_rendererKey);
	mp_data->sortKeys = gpu::ComputeShader::create(m_renderer.getDevice(), "particle_sort_keys", g_rendererKey);
	mp_data->sort = gpu::ComputeShader::create(m_renderer.getDevice(), "bitonic_sort", "bitonic_sort");
	if (!mp_data->simulate || !mp_data->sortKeys || !mp_data->sort)
		OWL_CORE_WARN("RendererParticles: Failed to create the compute shaders, the particles are not simulated.")
}

void RendererParticles::shutdown() {
	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

auto RendererParticles::isReady() -> bool { return mp_data != nullptr; }

auto RendererParticles::createSystem() -> shared<ParticleSystem> {
	return mkShared<ParticleSystem>(mp_data && mp_data->simulate ? ParticleSystem::Path::Gpu
																 : ParticleSystem::Path::Cpu);
}

void RendererParticles::prepare(ParticleSystem& ioSystem, const ParticleEmitterSettings& iSettings,
								const Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->simulate || ioSystem.getPath() != ParticleSystem::Path::Gpu)
		return;
	auto* const state = ensureGpuState(*mp_data, ioSystem);
	if (state == nullptr)
		return;
	if (ioSystem.hasPendingStep()) {
		const auto& step = ioSystem.takeStep();
		state->step->setData(&step, static_cast<uint32_t>(sizeof(ParticleStepParams)), 0);
		mp_data->simulate->bindStorageBuffer(0, state->step);
		mp_data->simulate->bindStorageBuffer(1, state->particles);
		mp_data->simulate->bindStorageBuffer(2, state->trails);
		mp_data->simulate->dispatch((state->capacity + g_groupSize - 1) / g_groupSize, 1, 1);
		m_renderer.getDevice().storageBufferMemoryBarrier();
		++mp_data->stats.steps;
	}
	if (ioSystem.isIdle() || iSettings.blend != ParticleBlend::Alpha || !mp_data->sortKeys || !mp_data->sort)
		return;
	const math::mat4 toWorld = inverse(iCamera.getView());
	SortParams params{.eye = math::vec4{toWorld(0, 3), toWorld(1, 3), toWorld(2, 3), 1.f},
					  .forward = math::vec4{-toWorld(0, 2), -toWorld(1, 2), -toWorld(2, 2), 0.f},
					  .emitter = columnsOf(ioSystem.getEmitterMatrix()),
					  .config = {state->capacity, iSettings.space == ParticleSpace::Local ? 1u : 0u, 0, 0}};
	state->sortParams->setData(&params, static_cast<uint32_t>(sizeof(SortParams)), 0);
	mp_data->sortKeys->bindStorageBuffer(0, state->sortParams);
	mp_data->sortKeys->bindStorageBuffer(1, state->particles);
	mp_data->sortKeys->bindStorageBuffer(2, state->order);
	mp_data->sortKeys->dispatch(g_sortSize / g_groupSize, 1, 1);
	m_renderer.getDevice().storageBufferMemoryBarrier();
	mp_data->sort->bindStorageBuffer(0, state->order);
	mp_data->sort->dispatch(1, 1, 1);
	m_renderer.getDevice().storageBufferMemoryBarrier();
}

void RendererParticles::beginScene(const Camera& iCamera) {
	if (!mp_data)
		return;
	auto& ubo = mp_data->ubo;
	const math::mat4 toWorld = inverse(iCamera.getView());
	const bool perspective = std::abs(iCamera.getProjection()(3, 2)) > 1e-6f;
	ubo.viewProjection = toDeviceClipSpace(m_renderer.getDevice(), iCamera, iCamera.getViewProjection());
	ubo.right = math::vec4{toWorld(0, 0), toWorld(1, 0), toWorld(2, 0),
						   gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f};
	ubo.up = math::vec4{toWorld(0, 1), toWorld(1, 1), toWorld(2, 1), 0.f};
	ubo.eye = math::vec4{toWorld(0, 3), toWorld(1, 3), toWorld(2, 3), perspective ? 1.f : 0.f};
	ubo.forward = math::vec4{-toWorld(0, 2), -toWorld(1, 2), -toWorld(2, 2), 0.f};
	ubo.inverseViewProjection = inverse(ubo.viewProjection);
	mp_data->sceneOpen = true;
}

void RendererParticles::setSceneDepth(const shared<gpu::Texture2D>& iDepth) {
	if (mp_data)
		mp_data->sceneDepth = iDepth;
}

inline namespace detail_rendererparticles {

static void setSoftParams(InternalData& ioData, const float iDistance) {
	const bool active = iDistance > 0.f && ioData.sceneDepth;
	const auto size = active ? ioData.sceneDepth->getSize() : math::vec2ui{1, 1};
	ioData.ubo.soft = math::vec4{active ? iDistance : 0.f, 0.f, static_cast<float>(std::max(size.x(), 1u)),
								 static_cast<float>(std::max(size.y(), 1u))};
}

static void submit(InternalData& ioData, const shared<gpu::DrawData>& iDraw, const uint32_t iIndexCount,
				   const uint32_t iInstances, const shared<gpu::StorageBuffer>& iParticles,
				   const shared<gpu::StorageBuffer>& iOrder, const shared<gpu::StorageBuffer>& iTrails,
				   const shared<gpu::Texture2D>& iTexture) {
	const gpu::RendererDescriptors::ScopedActive scoped{(*ioData.device), blockId()};
	ioData.uniforms->setData(&ioData.ubo, static_cast<uint32_t>(sizeof(DrawUbo)), 0);
	ioData.uniforms->bind();
	iParticles->bind(2u);
	iOrder->bind(3u);
	iTrails->bind(4u);
	gpu::beginRenderPass((*ioData.device));
	const std::array textures{iTexture,
							  ioData.sceneDepth && ioData.ubo.soft.x() > 0.f ? ioData.sceneDepth : ioData.white};
	(*ioData.device).bindTextures(textures);
	(*ioData.device).drawDataInstanced(iDraw, iIndexCount, iInstances);
}

}// namespace detail_rendererparticles

void RendererParticles::drawSystem(const ParticleSystem& iSystem, const ParticleEmitterSettings& iSettings,
								   const int32_t iEntityId) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->sceneOpen || iSystem.isIdle())
		return;
	const auto& state = iSystem.getGpuState();
	if (!state || state->capacity == 0)
		return;
	const bool sorted = iSettings.blend == ParticleBlend::Alpha;
	const bool shadowPass = m_renderer.get3D().isShadowPass();
	if (shadowPass && (!sorted || !iSettings.castShadows))
		return;
	auto& ubo = mp_data->ubo;
	fillTables(ubo, ParticleTables::bake(iSettings));
	ubo.sun.w() = shadowPass ? 1.f : 0.f;
	ubo.light = math::vec4{1.f, 1.f, 1.f, 0.f};
	if (sorted && iSettings.lit && !shadowPass) {
		const auto medium = m_renderer.get3D().getMediumLight();
		ubo.light = math::vec4{medium.ambient.x(), medium.ambient.y(), medium.ambient.z(), 1.f};
		ubo.sun = math::vec4{medium.sun.x(), medium.sun.y(), medium.sun.z(), 0.f};
		ubo.sunTravel = math::vec4{medium.sunTravel.x(), medium.sunTravel.y(), medium.sunTravel.z(), 0.f};
	}
	const bool local = iSettings.space == ParticleSpace::Local;
	ubo.up.w() = std::max(iSettings.emissive, 0.f) * m_renderer.get3D().getExposure();
	ubo.emitter = columnsOf(iSystem.getEmitterMatrix());
	const auto particleTexture =
			iSettings.texture ? iSettings.texture : m_renderer.getTexture(iSettings.textureReference);
	ubo.config = {state->capacity, sorted ? 1u : 0u, particleTexture ? 1u : 0u, local ? 1u : 0u};
	ubo.trail = {state->trailLength, 0, 0, static_cast<uint32_t>(iEntityId)};
	ubo.trailParams = math::vec4{std::max(iSettings.trailWidth, 0.f), 0.f, 0.f, 0.f};
	setSoftParams(*mp_data, shadowPass ? 0.f : iSettings.softDistance);
	const auto& texture = particleTexture ? particleTexture : mp_data->white;
	const auto& order = sorted ? state->order : mp_data->dummyOrder;
	if (shadowPass) {
		submit(*mp_data, mp_data->shadowDraw, 6, state->capacity, state->particles, order, state->trails, texture);
		ubo.sun.w() = 0.f;
		++mp_data->stats.shadowSystems;
		return;
	}
	const size_t blend = drawIndexOf(iSettings.blend);
	if (state->trailLength > 0)
		submit(*mp_data, mp_data->trailDraws[blend], state->trailLength * 6, state->capacity, state->particles, order,
			   state->trails, texture);
	submit(*mp_data, mp_data->particleDraws[blend], 6, state->capacity, state->particles, order, state->trails,
		   texture);
	++mp_data->stats.systems;
	mp_data->stats.particles += state->capacity;
}

void RendererParticles::drawTrail(const std::span<const math::vec4> iPoints, const TrailDrawSettings& iSettings,
								  const int32_t iEntityId) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !mp_data->sceneOpen || iPoints.size() < 2 || iSettings.tables == nullptr)
		return;
	const auto count = static_cast<uint32_t>(std::min<size_t>(iPoints.size(), g_maxTrailPoints));
	auto& ubo = mp_data->ubo;
	fillTables(ubo, *iSettings.tables);
	ubo.up.w() = std::max(iSettings.emissive, 0.f) * m_renderer.get3D().getExposure();
	ubo.config = {0, 0, 0, 0};
	ubo.light = math::vec4{1.f, 1.f, 1.f, 0.f};
	ubo.sun.w() = 0.f;
	setSoftParams(*mp_data, 0.f);
	ubo.trail = {0, 1, count, static_cast<uint32_t>(iEntityId)};
	ubo.trailParams = math::vec4{std::max(iSettings.width, 0.f), 0.f, 0.f, 0.f};
	mp_data->entityTrail->setData(iPoints.data(), count * static_cast<uint32_t>(sizeof(math::vec4)), 0);
	submit(*mp_data, mp_data->trailDraws[drawIndexOf(iSettings.blend)], (count - 1) * 6, 1, mp_data->dummyParticles,
		   mp_data->dummyOrder, mp_data->entityTrail, mp_data->white);
	++mp_data->stats.trails;
}

void RendererParticles::endScene() {
	if (mp_data)
		mp_data->sceneOpen = false;
}

auto RendererParticles::getStats() -> Stats { return mp_data ? mp_data->stats : Stats{}; }

void RendererParticles::resetStats() {
	if (mp_data)
		mp_data->stats = {};
}

}// namespace owl::renderer
