/**
 * @file VolumePass.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/VolumePass.h"

#include "math/linAlgebra.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer3D.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace owl::renderer {

// ------------------------------------------------------------------------------------------------ VolumeGrid

VolumeGrid::VolumeGrid(const uint32_t iResolution)
	: m_resolution{std::clamp(iResolution, 2u, g_maxVolumeGridResolution)},
	  m_cells(static_cast<size_t>(m_resolution) * m_resolution * m_resolution, 0.f), m_scratch(m_cells.size(), 0.f) {}

void VolumeGrid::inject(const math::vec3& iCentre, const float iRadius, const float iAmount) {
	if (iRadius <= 0.f || iAmount <= 0.f)
		return;
	const auto res = static_cast<float>(m_resolution);
	const float radius = iRadius * res;
	const math::vec3 centre = iCentre * res - math::vec3{0.5f, 0.5f, 0.5f};
	const auto low = [&](const float iValue) -> uint32_t {
		return static_cast<uint32_t>(std::clamp(std::floor(iValue - radius), 0.f, res - 1.f));
	};
	const auto high = [&](const float iValue) -> uint32_t {
		return static_cast<uint32_t>(std::clamp(std::ceil(iValue + radius), 0.f, res - 1.f));
	};
	bool touched = false;
	for (uint32_t z = low(centre.z()); z <= high(centre.z()); ++z) {
		for (uint32_t y = low(centre.y()); y <= high(centre.y()); ++y) {
			for (uint32_t x = low(centre.x()); x <= high(centre.x()); ++x) {
				const math::vec3 offset =
						math::vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} - centre;
				const float share = 1.f - offset.norm() / radius;
				if (share <= 0.f)
					continue;
				m_cells[indexOf(x, y, z)] += iAmount * share * share;
				touched = true;
			}
		}
	}
	if (touched) {
		m_empty = false;
		++m_generation;
	}
}

void VolumeGrid::step(const math::vec3& iVelocity, const float iHalfLife, const float iSeconds) {
	if (m_empty || iSeconds <= 0.f)
		return;
	const auto res = static_cast<float>(m_resolution);
	const math::vec3 shift = iVelocity * (iSeconds * res);
	const float keep = iHalfLife > 0.f ? std::exp2(-iSeconds / iHalfLife) : 1.f;
	const bool moves = shift.normSq() > 1e-12f;
	if (!moves && keep >= 1.f)
		return;
	if (moves) {
		for (uint32_t z = 0; z < m_resolution; ++z)
			for (uint32_t y = 0; y < m_resolution; ++y)
				for (uint32_t x = 0; x < m_resolution; ++x) {
					const math::vec3 from =
							(math::vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} +
							 math::vec3{0.5f, 0.5f, 0.5f} - shift) /
							res;
					m_scratch[indexOf(x, y, z)] = sample(from) * keep;
				}
		std::swap(m_cells, m_scratch);
	} else {
		for (auto& cell: m_cells) cell *= keep;
	}
	m_empty = std::ranges::all_of(m_cells, [](const float iCell) -> bool { return iCell < 1e-4f; });
	if (m_empty)
		std::ranges::fill(m_cells, 0.f);
	++m_generation;
}

void VolumeGrid::clear() {
	std::ranges::fill(m_cells, 0.f);
	m_empty = true;
	++m_generation;
}

auto VolumeGrid::sample(const math::vec3& iPoint) const -> float {
	const auto res = static_cast<float>(m_resolution);
	const math::vec3 cell = iPoint * res - math::vec3{0.5f, 0.5f, 0.5f};
	const float fx = std::floor(cell.x());
	const float fy = std::floor(cell.y());
	const float fz = std::floor(cell.z());
	const math::vec3 frac{cell.x() - fx, cell.y() - fy, cell.z() - fz};
	const auto at = [this, res](const float iX, const float iY, const float iZ) -> float {
		if (iX < 0.f || iY < 0.f || iZ < 0.f || iX >= res || iY >= res || iZ >= res)
			return 0.f;
		return m_cells[indexOf(static_cast<uint32_t>(iX), static_cast<uint32_t>(iY), static_cast<uint32_t>(iZ))];
	};
	const auto lerp = [](const float iA, const float iB, const float iT) -> float { return iA + (iB - iA) * iT; };
	const float x00 = lerp(at(fx, fy, fz), at(fx + 1.f, fy, fz), frac.x());
	const float x10 = lerp(at(fx, fy + 1.f, fz), at(fx + 1.f, fy + 1.f, fz), frac.x());
	const float x01 = lerp(at(fx, fy, fz + 1.f), at(fx + 1.f, fy, fz + 1.f), frac.x());
	const float x11 = lerp(at(fx, fy + 1.f, fz + 1.f), at(fx + 1.f, fy + 1.f, fz + 1.f), frac.x());
	return lerp(lerp(x00, x10, frac.y()), lerp(x01, x11, frac.y()), frac.z());
}

auto VolumeGrid::getTotal() const -> float {
	float total = 0.f;
	for (const float cell: m_cells) total += cell;
	return total;
}

// ------------------------------------------------------------------------------------------------ VolumePass

inline namespace detail_volume {

constexpr auto g_rendererKey = "volume";
// Grids uploaded at once; a frame with more draws the extra grid volumes empty.
constexpr size_t g_gridSlots = 8;
// Volumes drawn in a frame at most.
constexpr size_t g_maxQueued = 64;
// Steps of the march towards the sun.
constexpr float g_lightSteps = 6.f;

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct VolumeUbo {
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	math::mat4 toLocal = math::identity<float, 4>();
	math::mat4 toWorld = math::identity<float, 4>();
	// xyz eye, w steps.
	math::vec4 eye{0.f, 0.f, 0.f, 48.f};
	// xy frame size, z 1 on a linear target, w 1 with a scene depth.
	math::vec4 frame{1.f, 1.f, 0.f, 0.f};
	// x extinction, y anisotropy, z coverage, w edge fade.
	math::vec4 medium{1.f, 0.f, 0.5f, 0.2f};
	// rgb albedo (sRGB as authored), w noise scale.
	math::vec4 albedo{0.9f, 0.9f, 0.9f, 4.f};
	// xyz noise offset, w shape (0 box, 1 sphere).
	math::vec4 noise{0.f, 0.f, 0.f, 0.f};
	// rgb pre-exposed sun, w steps towards it.
	math::vec4 sun{0.f, 0.f, 0.f, g_lightSteps};
	// xyz direction the sun light travels.
	math::vec4 sunTravel{0.f, -1.f, 0.f, 0.f};
	// rgb ambient.
	math::vec4 ambient{0.f, 0.f, 0.f, 0.f};
	// x columns of the slices, y slices, zw texel size of the 3D texture.
	math::vec4 atlas{1.f, 1.f, 1.f, 1.f};
	// x entity id, y source (0 noise, 1 texture, 2 grid), z grid resolution.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

struct GridSlot {
	const VolumeGrid* grid = nullptr;
	uint64_t generation = 0;
	uint32_t resolution = 0;
	shared<gpu::StorageBuffer> buffer;
};

}// namespace detail_volume

struct VolumePass::Data {
	gpu::RenderDevice* device = nullptr;
	shared<gpu::DrawData> drawData;
	shared<gpu::DrawData> shadowDraw;
	shared<gpu::UniformBuffer> uniformBuffer;
	shared<gpu::Texture2D> white;
	shared<gpu::Texture2D> black;
	shared<gpu::StorageBuffer> emptyGrid;
	std::array<GridSlot, g_gridSlots> grids{};
	std::vector<Item> queue;
	shared<gpu::Texture2D> sceneDepth;
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	math::vec3 eye{0.f, 0.f, 0.f};
	math::vec2ui frameSize{1, 1};
};

VolumePass::VolumePass(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

VolumePass::~VolumePass() = default;

void VolumePass::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data)
		shutdown();
	if (m_renderer.getDevice().getApi() == gpu::RenderAPI::Type::Null)
		return;
	mp_data = mkUniq<Data>();
	auto& data = *mp_data;
	data.device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 3> bindings{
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
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(*data.device, g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{*data.device, blockId()};
	std::vector<uint32_t> indices{0, 1, 2, 2, 3, 0};
	data.drawData = gpu::DrawData::create(*data.device);
	data.drawData->init({{"i_Position", gpu::ShaderDataType::Float2}}, g_rendererKey, indices, g_rendererKey,
						{.blendMode = gpu::BlendMode::Alpha, .depthTest = false, .depthWrite = false});
	constexpr std::array<float, 8> corners{-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
	data.shadowDraw = gpu::DrawData::create(*data.device);
	data.shadowDraw->init({{"i_Position", gpu::ShaderDataType::Float2}}, g_rendererKey, indices, g_rendererKey,
						  {.blendMode = gpu::BlendMode::Opaque, .depthTest = true, .depthWrite = true});
	data.shadowDraw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	data.drawData->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(float)));
	data.uniformBuffer = gpu::UniformBuffer::create(*data.device, sizeof(VolumeUbo), 0, g_rendererKey);
	const auto plain = [&data](uint32_t iTexel) -> shared<gpu::Texture2D> {
		auto texture = gpu::Texture2D::create(
				*data.device, gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
		texture->setData(&iTexel, sizeof(uint32_t));
		return texture;
	};
	data.white = plain(0xffffffff);
	data.black = plain(0xff000000);
	data.emptyGrid = gpu::StorageBuffer::create(*data.device, sizeof(float) * 4, 2, g_rendererKey);
	constexpr std::array<float, 4> zeros{0.f, 0.f, 0.f, 0.f};
	data.emptyGrid->setData(zeros.data(), sizeof(zeros), 0);
	data.queue.reserve(g_maxQueued);
}

void VolumePass::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

void VolumePass::begin(const shared<gpu::Texture2D>& iSceneDepth, const math::mat4& iInverseViewProjection,
					   const math::vec3& iEye, const math::vec2ui& iFrameSize) {
	if (!mp_data)
		return;
	mp_data->sceneDepth = iSceneDepth;
	mp_data->inverseViewProjection = iInverseViewProjection;
	mp_data->eye = iEye;
	mp_data->frameSize = {std::max(iFrameSize.x(), 1u), std::max(iFrameSize.y(), 1u)};
	mp_data->queue.clear();
}

void VolumePass::queue(const Item& iItem) {
	if (!mp_data || iItem.look == nullptr || mp_data->queue.size() >= g_maxQueued)
		return;
	mp_data->queue.push_back(iItem);
}

auto VolumePass::hasQueued() const -> bool { return mp_data && !mp_data->queue.empty(); }

void VolumePass::setSteps(const uint32_t iSteps) { m_steps = std::clamp(iSteps, 4u, 512u); }

inline namespace detail_volume {

static auto gridBuffer(VolumePass::Stats& ioStats, std::array<GridSlot, g_gridSlots>& ioSlots,
					   gpu::RenderDevice& ioDevice, const VolumeGrid& iGrid) -> shared<gpu::StorageBuffer> {
	GridSlot* slot = nullptr;
	for (auto& candidate: ioSlots) {
		if (candidate.grid == &iGrid) {
			slot = &candidate;
			break;
		}
		if (slot == nullptr && candidate.grid == nullptr)
			slot = &candidate;
	}
	if (slot == nullptr)
		return nullptr;
	const uint32_t resolution = iGrid.getResolution();
	if (slot->grid != &iGrid || slot->resolution != resolution || !slot->buffer) {
		slot->buffer = gpu::StorageBuffer::create(
				ioDevice, resolution * resolution * resolution * static_cast<uint32_t>(sizeof(float)), 2,
				g_rendererKey);
		slot->grid = &iGrid;
		slot->resolution = resolution;
		slot->generation = iGrid.getGeneration() + 1;
	}
	if (slot->generation != iGrid.getGeneration() && slot->buffer) {
		const auto cells = iGrid.getCells();
		slot->buffer->setData(cells.data(), static_cast<uint32_t>(cells.size_bytes()), 0);
		slot->generation = iGrid.getGeneration();
		++ioStats.uploads;
	}
	return slot->buffer;
}

static auto translationOf(const math::mat4& iModel) -> math::vec3 {
	return math::vec3{iModel(0, 3), iModel(1, 3), iModel(2, 3)};
}

}// namespace detail_volume

void VolumePass::flush() { draw(false); }

void VolumePass::flushShadows() { draw(true); }

void VolumePass::draw(const bool iShadow) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || mp_data->queue.empty())
		return;
	auto& data = *mp_data;
	const math::vec3 eye = data.eye;
	std::ranges::sort(data.queue, [&eye](const Item& iA, const Item& iB) -> bool {
		return (translationOf(iA.model) - eye).normSq() > (translationOf(iB.model) - eye).normSq();
	});
	for (auto& slot: data.grids) {
		const bool used = std::ranges::any_of(data.queue, [&slot](const Item& iItem) -> bool {
			return slot.grid != nullptr && iItem.grid == slot.grid;
		});
		if (!used)
			slot = {};
	}
	const auto medium = m_renderer.get3D().getMediumLight();
	const gpu::RendererDescriptors::ScopedActive scoped{*data.device, blockId()};
	VolumeUbo params;
	params.inverseViewProjection = data.inverseViewProjection;
	params.eye = math::vec4{eye.x(), eye.y(), eye.z(), static_cast<float>(m_steps)};
	params.frame = {static_cast<float>(data.frameSize.x()), static_cast<float>(data.frameSize.y()),
					gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f, data.sceneDepth ? 1.f : 0.f};
	params.sun = math::vec4{medium.sun.x(), medium.sun.y(), medium.sun.z(), g_lightSteps};
	params.sunTravel = math::vec4{medium.sunTravel.x(), medium.sunTravel.y(), medium.sunTravel.z(), 0.f};
	params.ambient = math::vec4{medium.ambient.x(), medium.ambient.y(), medium.ambient.z(), 0.f};
	gpu::beginRenderPass(*data.device);
	for (const auto& item: data.queue) {
		const auto& look = *item.look;
		shared<gpu::StorageBuffer> grid = data.emptyGrid;
		int32_t source = 0;
		if (look.source == VolumeSource::Grid) {
			if (item.grid == nullptr || item.grid->isEmpty())
				continue;
			grid = gridBuffer(m_stats, data.grids, *data.device, *item.grid);
			if (!grid)
				continue;
			source = 2;
		} else if (look.source == VolumeSource::Texture && item.texture) {
			source = 1;
		}
		params.toWorld = item.model;
		params.toLocal = inverse(item.model);
		params.medium = math::vec4{std::max(look.extinction, 0.f) * std::max(look.density, 0.f),
								   std::clamp(look.anisotropy, -0.9f, 0.9f), std::clamp(look.coverage, 0.f, 1.f),
								   std::clamp(look.edgeFade, 0.f, 1.f)};
		params.albedo = math::vec4{look.albedo.x(), look.albedo.y(), look.albedo.z(), std::max(look.noiseScale, 1e-3f)};
		params.noise = math::vec4{item.noiseOffset.x(), item.noiseOffset.y(), item.noiseOffset.z(),
								  look.shape == VolumeShape::Sphere ? 1.f : 0.f};
		const uint32_t slices = std::max(look.textureSlices, 1u);
		const auto columns = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<float>(slices))));
		const math::vec2ui size = source == 1 ? item.texture->getSize() : math::vec2ui{1, 1};
		params.atlas = math::vec4{static_cast<float>(columns), static_cast<float>(slices),
								  1.f / static_cast<float>(std::max(size.x(), 1u)),
								  1.f / static_cast<float>(std::max(size.y(), 1u))};
		params.ids = {item.entityId, source,
					  static_cast<int32_t>(item.grid != nullptr ? item.grid->getResolution() : 0), iShadow ? 1 : 0};
		data.uniformBuffer->setData(&params, sizeof(VolumeUbo), 0);
		data.uniformBuffer->bind();
		grid->bind(2u);
		const std::array textures{source == 1 ? item.texture : data.white,
								  data.sceneDepth ? data.sceneDepth : data.black};
		data.device->bindTextures(textures);
		data.device->drawData(iShadow ? data.shadowDraw : data.drawData, 6);
		++(iShadow ? m_stats.shadows : m_stats.volumes);
	}
	data.queue.clear();
}

}// namespace owl::renderer
