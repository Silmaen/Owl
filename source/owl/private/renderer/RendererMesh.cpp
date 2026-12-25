/**
 * @file RendererMesh.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/ClipSpace.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/VolumePass.h"
#include "renderer/gpu/RenderDevice.h"

#include "math/Frustum.h"
#include "renderer/Material.h"
#include "renderer/utils/MeshCullingPass.h"
#include "renderer/utils/PolylinePass.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <numeric>
#include <span>
#include <vector>

namespace owl::renderer {

inline namespace detail_renderermesh {

constexpr uint32_t g_instanceBinding = 5;

struct QueuedMesh {
	Renderer3D::MeshHandle mesh;
	math::mat4 model;
	shared<gpu::Texture2D> texture;
	MeshDrawParams params;
	float distanceSq = 0.f;
	// First matrix of the palette of a skinned draw, -1 for a static one.
	int32_t firstMatrix = -1;
};

// An opaque skinned draw, drawn on its own after the instanced ones.
struct SkinnedDraw {
	Renderer3D::MeshHandle mesh;
	math::mat4 model;
	MeshDrawParams params;
	uint32_t firstMatrix = 0;
};

// An opaque draw waiting for the instanced flush of `endScene`.
struct OpaqueDraw {
	Renderer3D::MeshHandle mesh;
	const Material* material = nullptr;
	shared<gpu::Texture2D> texture;
	MeshInstance instance;
	math::box3f box;
};

struct FrameData {
	// The renderer owning this state, and its device.
	RendererMesh* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	math::vec3 cameraPosition{0.f, 0.f, 0.f};
	std::vector<QueuedMesh> transparent;
	std::vector<OpaqueDraw> opaque;
	std::vector<uint32_t> order;
	std::vector<MeshInstance> instances;
	std::vector<utils::MeshCullingPass::Item> items;
	std::vector<utils::MeshCullingPass::Group> groups;
	std::vector<utils::MeshCullingPass::DrawCommand> commands;
	// First opaque draw (in `order`) of each group.
	std::vector<uint32_t> groupLeaders;
	shared<gpu::StorageBuffer> instanceBuffer;
	uint32_t instanceCapacity = 0;
	std::vector<math::mat4> skinMatrices;
	std::vector<SkinnedDraw> skinned;
	shared<gpu::StorageBuffer> skinBuffer;
	uint32_t skinCapacity = 0;
	utils::MeshCullingPass culling;
	utils::PolylinePass polylines;
	RendererMesh::Statistics stats;
};


static void draw(FrameData& ioData, const Renderer3D::MeshHandle& iMesh, const math::mat4& iModel,
				 const shared<gpu::Texture2D>& iTexture, const MeshDrawParams& iParams) {
	if (iParams.material != nullptr) {
		(*ioData.renderer).get3D().drawMesh(iMesh, iModel, {}, iParams);
		return;
	}
	const std::array<shared<gpu::Texture2D>, 1> textures{iTexture ? iTexture
																  : (*ioData.renderer).get3D().getWhiteTexture()};
	(*ioData.renderer).get3D().drawMesh(iMesh, iModel, textures, iParams);
}

static auto sameGroup(const OpaqueDraw& iA, const OpaqueDraw& iB) -> bool {
	return iA.mesh == iB.mesh && iA.material == iB.material && iA.texture == iB.texture;
}

static auto worldBox(const MeshResource& iMesh, const math::mat4& iModel) -> math::box3f {
	const auto& geometry = iMesh.getGeometry();
	return math::transformBox(iModel, math::box3f{geometry.boundsMin, geometry.boundsMax});
}

static void queueOpaque(FrameData& ioData, const Renderer3D::MeshHandle& iMesh, const MeshResource& iResource,
						const math::mat4& iModel, const shared<gpu::Texture2D>& iTexture,
						const MeshDrawParams& iParams) {
	auto& data = ioData;
	data.opaque.push_back(OpaqueDraw{.mesh = iMesh,
									 .material = iParams.material,
									 .texture = iParams.material == nullptr ? iTexture : nullptr,
									 .instance = {.model = iModel,
												  .tint = iParams.tint,
												  .ids = {iParams.entityId, iParams.flatDepth ? 1 : 0, 0, 0}},
									 .box = worldBox(iResource, iModel)});
}

// Groups the queued opaque draws by mesh, material and texture, culls them and draws one instanced call per group.
static void flushOpaque(FrameData& ioData) {
	OWL_PROFILE_FUNCTION()

	auto& data = ioData;
	if (data.opaque.empty())
		return;
	const auto count = static_cast<uint32_t>(data.opaque.size());
	data.order.resize(count);
	std::iota(data.order.begin(), data.order.end(), 0u);
	std::ranges::sort(data.order, [&data](const uint32_t iA, const uint32_t iB) -> bool {
		const auto& a = data.opaque[iA];
		const auto& b = data.opaque[iB];
		if (a.mesh != b.mesh)
			return a.mesh.get() < b.mesh.get();
		if (a.material != b.material)
			return a.material < b.material;
		return a.texture.get() < b.texture.get();
	});
	data.instances.clear();
	data.items.clear();
	data.groups.clear();
	data.commands.clear();
	data.groupLeaders.clear();
	for (uint32_t rank = 0; rank < count; ++rank) {
		const auto& draw = data.opaque[data.order[rank]];
		if (data.groupLeaders.empty() || !sameGroup(draw, data.opaque[data.groupLeaders.back()])) {
			data.groupLeaders.push_back(data.order[rank]);
			data.groups.push_back({.visibleBase = rank, .pad = {}});
			data.commands.push_back({.indexCount = draw.mesh->getIndexCount(),
									 .instanceCount = 0,
									 .firstIndex = 0,
									 .baseVertex = 0,
									 .baseInstance = 0});
		}
		data.instances.push_back(draw.instance);
		const auto& mn = draw.box.min();
		const auto& mx = draw.box.max();
		data.items.push_back({.boxMin = math::vec4{mn.x(), mn.y(), mn.z(), 0.f},
							  .boxMax = math::vec4{mx.x(), mx.y(), mx.z(), 0.f},
							  .group = static_cast<uint32_t>(data.groups.size() - 1),
							  .pad = {}});
	}
	if (count > data.instanceCapacity || !data.instanceBuffer) {
		data.instanceCapacity = std::max(count, data.instanceCapacity * 2);
		data.instanceBuffer = gpu::StorageBuffer::create(
				*ioData.device, data.instanceCapacity * static_cast<uint32_t>(sizeof(MeshInstance)), g_instanceBinding,
				"Renderer3D");
	}
	if (!data.instanceBuffer)
		return;
	data.instanceBuffer->setData(data.instances.data(), count * static_cast<uint32_t>(sizeof(MeshInstance)), 0);
	const math::mat4 viewProjection = (*ioData.renderer).get3D().getViewProjection();
	const bool occlusion = !(*ioData.renderer).get3D().isShadowPass() && data.culling.hasPyramid(viewProjection);
	data.culling.cull(data.items, data.groups, data.commands, math::Frustum::fromViewProjection(viewProjection),
					  occlusion);
	if (occlusion)
		data.stats.occlusionLevelCount = data.culling.getPyramidLevelCount();
	if (!data.culling.getVisibleBuffer() || !data.culling.getCommandBuffer())
		return;
	const auto cpuCounts = data.culling.getCpuCounts();
	for (size_t group = 0; group < data.groups.size(); ++group) {
		const auto& leader = data.opaque[data.groupLeaders[group]];
		const MeshInstanceBuffers buffers{.instances = data.instanceBuffer,
										  .visible = data.culling.getVisibleBuffer(),
										  .visibleBase = data.groups[group].visibleBase};
		const MeshDrawParams params{.material = leader.material};
		const std::array<shared<gpu::Texture2D>, 1> textures{
				leader.texture ? leader.texture : (*ioData.renderer).get3D().getWhiteTexture()};
		const std::span<const shared<gpu::Texture2D>> drawTextures =
				leader.material == nullptr ? std::span<const shared<gpu::Texture2D>>{textures}
										   : std::span<const shared<gpu::Texture2D>>{};
		if (data.culling.isGpu()) {
			(*ioData.renderer)
					.get3D()
					.drawMeshIndirect(leader.mesh, buffers, data.culling.getCommandBuffer(),
									  static_cast<uint32_t>(group), drawTextures, params);
		} else if (cpuCounts[group] > 0) {
			(*ioData.renderer).get3D().drawMeshInstanced(leader.mesh, buffers, cpuCounts[group], drawTextures, params);
			data.stats.visibleInstanceCount += cpuCounts[group];
		}
	}
	data.stats.instancedBatchCount += static_cast<uint32_t>(data.groups.size());
	data.opaque.clear();
}

// Uploads the palettes of the pass in one buffer; false when there is none.
static auto uploadSkin(FrameData& ioData) -> bool {
	auto& data = ioData;
	if (data.skinMatrices.empty())
		return false;
	const auto count = static_cast<uint32_t>(data.skinMatrices.size());
	if (count > data.skinCapacity || !data.skinBuffer) {
		data.skinCapacity = std::max(count, data.skinCapacity * 2);
		data.skinBuffer = gpu::StorageBuffer::create(*ioData.device,
													 data.skinCapacity * static_cast<uint32_t>(sizeof(math::mat4)),
													 Renderer3D::g_skinBinding, "Renderer3D");
	}
	if (!data.skinBuffer)
		return false;
	data.skinBuffer->setData(data.skinMatrices.data(), count * static_cast<uint32_t>(sizeof(math::mat4)), 0);
	return true;
}

static void flushSkinned(FrameData& ioData) {
	OWL_PROFILE_FUNCTION()

	auto& data = ioData;
	for (const auto& draw: data.skinned)
		(*ioData.renderer)
				.get3D()
				.drawSkinnedMesh(draw.mesh, draw.model, data.skinBuffer, draw.firstMatrix, {}, draw.params);
	data.stats.skinnedDrawCount += static_cast<uint32_t>(data.skinned.size());
	data.skinned.clear();
}

static auto distanceSqTo(FrameData& ioData, const MeshResource& iMesh, const math::mat4& iModel) -> float {
	const auto& geometry = iMesh.getGeometry();
	const math::vec3 centre = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
	const math::vec4 world = iModel * math::vec4{centre.x(), centre.y(), centre.z(), 1.f};
	const math::vec3 delta = math::vec3{world.x(), world.y(), world.z()} - ioData.cameraPosition;
	return delta.normSq();
}

}// namespace detail_renderermesh

struct RendererMesh::Data : FrameData {};

RendererMesh::RendererMesh(Renderer& ioRenderer) : m_renderer{ioRenderer}, mp_data{mkUniq<Data>()} {
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
}

RendererMesh::~RendererMesh() = default;

void RendererMesh::init() {
	mp_data->culling.init(m_renderer.getDevice());
	mp_data->polylines.init(m_renderer.getDevice());
}

void RendererMesh::shutdown() {
	auto& data = *mp_data;
	data.culling.shutdown();
	data.polylines.shutdown();
	data.instanceBuffer.reset();
	data.instanceCapacity = 0;
	data.skinBuffer.reset();
	data.skinCapacity = 0;
	data.skinMatrices.clear();
	data.skinned.clear();
	data.opaque.clear();
	data.transparent.clear();
}

void RendererMesh::beginScene(const Camera& iCamera, const MeshLayerConfig& iConfig) {
	OWL_PROFILE_FUNCTION()

	m_renderer.get3D().beginScene(iCamera);
	m_renderer.get3D().setLighting(iConfig.sunDirection, iConfig.sunIlluminance,
								   iConfig.ambient * iConfig.ambientLuminance);
	const math::vec4 worldPos = inverse(iCamera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	auto& data = *mp_data;
	data.cameraPosition = math::vec3{worldPos.x(), worldPos.y(), worldPos.z()};
	data.transparent.clear();
	data.opaque.clear();
	data.skinned.clear();
	data.skinMatrices.clear();
	data.polylines.begin(iCamera.getProjection(), iCamera.getView(),
						 iCamera.isCubeFace() ? ClipSpace::OpenGl : getClipSpace(m_renderer.getDevice()));
	data.stats = {};
}

void RendererMesh::endScene() {
	OWL_PROFILE_FUNCTION()

	flushOpaque(*mp_data);
	auto& data = *mp_data;
	const bool skin = uploadSkin(*mp_data);
	if (skin)
		flushSkinned(*mp_data);
	data.polylines.flush(m_renderer.get3D().getExposure());
	if (!m_renderer.get3D().isShadowPass())
		m_renderer.getVolume().flush();
	std::ranges::sort(data.transparent,
					  [](const QueuedMesh& iA, const QueuedMesh& iB) -> bool { return iA.distanceSq > iB.distanceSq; });
	for (const auto& queued: data.transparent) {
		if (queued.firstMatrix < 0)
			draw(*mp_data, queued.mesh, queued.model, queued.texture, queued.params);
		else if (skin)
			m_renderer.get3D().drawSkinnedMesh(queued.mesh, queued.model, data.skinBuffer,
											   static_cast<uint32_t>(queued.firstMatrix), {}, queued.params);
	}
	data.skinned.clear();
	data.skinMatrices.clear();
	data.stats.transparentDrawCount = static_cast<uint32_t>(data.transparent.size());
	data.transparent.clear();
	m_renderer.get3D().endScene();
}

void RendererMesh::drawMesh(MeshResource& ioMesh, const math::mat4& iModel, const shared<gpu::Texture2D>& iTexture,
							const MeshDrawParams& iParams, const bool iTransparent) {
	MeshDrawParams params = iParams;
	if (m_renderer.get3D().isShadowPass() &&
		(iTransparent ? !m_renderer.get3D().isBlendedDepth() : m_renderer.get3D().isBlendedDepthOnly()))
		return;
	// A shadow pass of blended depth draws them as opaque meshes.
	const bool blended = iTransparent && !m_renderer.get3D().isShadowPass();
	params.blended = blended;
	const auto& mesh = ioMesh.getMesh(blended);
	if (!mesh)
		return;
	auto& data = *mp_data;
	if (!blended) {
		queueOpaque(*mp_data, mesh, ioMesh, iModel, iTexture, params);
		++data.stats.opaqueDrawCount;
		return;
	}
	const auto& geometry = ioMesh.getGeometry();
	const math::vec3 centre = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
	const math::vec4 world = iModel * math::vec4{centre.x(), centre.y(), centre.z(), 1.f};
	const math::vec3 delta = math::vec3{world.x(), world.y(), world.z()} - data.cameraPosition;
	data.transparent.push_back(QueuedMesh{.mesh = mesh,
										  .model = iModel,
										  .texture = iTexture,
										  .params = params,
										  .distanceSq = delta.normSq(),
										  .firstMatrix = -1});
}

void RendererMesh::drawPolyline(const std::span<const math::vec3d> iPoints, const PolylineDrawSettings& iSettings) {
	if (m_renderer.get3D().isShadowPass())
		return;
	if (mp_data->polylines.push(iPoints, iSettings))
		++mp_data->stats.polylineCount;
}

void RendererMesh::drawSubmesh(MeshResource& ioMesh, const size_t iSubmesh, const math::mat4& iModel,
							   const MeshDrawParams& iParams) {
	drawSubmesh(ioMesh, iSubmesh, 0, iModel, iParams);
}

auto RendererMesh::pushSkin(const std::span<const math::mat4> iMatrices) -> uint32_t {
	auto& matrices = mp_data->skinMatrices;
	const auto first = static_cast<uint32_t>(matrices.size());
	matrices.insert(matrices.end(), iMatrices.begin(), iMatrices.end());
	return first;
}

void RendererMesh::drawSkinnedSubmesh(MeshResource& ioMesh, const size_t iSubmesh, const size_t iLod,
									  const math::mat4& iModel, const uint32_t iFirstMatrix,
									  const MeshDrawParams& iParams) {
	const bool isBlendedMaterial = iParams.material != nullptr && iParams.material->isBlended();
	if (m_renderer.get3D().isShadowPass() &&
		(isBlendedMaterial ? !m_renderer.get3D().isBlendedDepth() : m_renderer.get3D().isBlendedDepthOnly()))
		return;
	// A shadow pass of blended depth draws them as opaque meshes.
	const bool blended = isBlendedMaterial && !m_renderer.get3D().isShadowPass();
	const auto& mesh = ioMesh.getSubmeshMesh(iSubmesh, blended, iLod, true);
	if (!mesh)
		return;
	auto& data = *mp_data;
	if (iLod > 0)
		++data.stats.lodDrawCount;
	if (iParams.flatDepth && !m_renderer.get3D().isShadowPass())
		++data.stats.flatDrawCount;
	if (!blended) {
		data.skinned.push_back({.mesh = mesh, .model = iModel, .params = iParams, .firstMatrix = iFirstMatrix});
		return;
	}
	data.transparent.push_back(QueuedMesh{.mesh = mesh,
										  .model = iModel,
										  .texture = {},
										  .params = iParams,
										  .distanceSq = distanceSqTo(*mp_data, ioMesh, iModel),
										  .firstMatrix = static_cast<int32_t>(iFirstMatrix)});
}

void RendererMesh::drawSubmesh(MeshResource& ioMesh, const size_t iSubmesh, const size_t iLod, const math::mat4& iModel,
							   const MeshDrawParams& iParams) {
	const bool isBlendedMaterial = iParams.material != nullptr && iParams.material->isBlended();
	if (m_renderer.get3D().isShadowPass() &&
		(isBlendedMaterial ? !m_renderer.get3D().isBlendedDepth() : m_renderer.get3D().isBlendedDepthOnly()))
		return;
	// A shadow pass of blended depth draws them as opaque meshes.
	const bool blended = isBlendedMaterial && !m_renderer.get3D().isShadowPass();
	const auto& mesh = ioMesh.getSubmeshMesh(iSubmesh, blended, iLod, false);
	if (!mesh)
		return;
	auto& data = *mp_data;
	if (iLod > 0 && !m_renderer.get3D().isShadowPass())
		++data.stats.lodDrawCount;
	if (iParams.flatDepth && !m_renderer.get3D().isShadowPass())
		++data.stats.flatDrawCount;
	if (!blended) {
		queueOpaque(*mp_data, mesh, ioMesh, iModel, nullptr, iParams);
		if (!m_renderer.get3D().isShadowPass())
			++data.stats.opaqueDrawCount;
		return;
	}
	data.transparent.push_back(QueuedMesh{.mesh = mesh,
										  .model = iModel,
										  .texture = {},
										  .params = iParams,
										  .distanceSq = distanceSqTo(*mp_data, ioMesh, iModel),
										  .firstMatrix = -1});
}

void RendererMesh::buildOcclusion(const shared<gpu::Texture2D>& iDepth, const math::vec2ui& iSize,
								  const math::mat4& iViewProjection) {
	mp_data->culling.buildPyramid(iDepth, iSize, iViewProjection);
}

void RendererMesh::clearOcclusion() { mp_data->culling.clearPyramid(); }

auto RendererMesh::getStatistics() -> Statistics { return mp_data->stats; }

}// namespace owl::renderer
