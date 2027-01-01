/**
 * @file RendererMesh.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/ClipSpace.h"
#include "renderer/PlasmaPass.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/VolumePass.h"
#include "renderer/gpu/RenderDevice.h"

#include "math/Frustum.h"
#include "renderer/Material.h"
#include "renderer/utils/MeshCullingPass.h"
#include "renderer/utils/PolylinePass.h"
#include "renderer/utils/ScatterCullingPass.h"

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
	gpu::StorageBuffer* partLooks = nullptr;
	gpu::StorageBuffer* partBends = nullptr;
	MeshInstance instance;
	math::box3f box;
};

// What the instances of one draw share.
struct DrawGroup {
	Renderer3D::MeshHandle mesh;
	const Material* material = nullptr;
	shared<gpu::Texture2D> texture;
	gpu::StorageBuffer* partLooks = nullptr;
	gpu::StorageBuffer* partBends = nullptr;
};

// Copies queued together, the range of their instances in `copies` and `copyBoxes`.
struct CopiesDraw {
	DrawGroup group;
	uint32_t first = 0;
	uint32_t count = 0;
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
	std::vector<DrawGroup> drawGroups;
	std::vector<CopiesDraw> copiesDraws;
	std::vector<MeshInstance> copies;
	std::vector<math::box3f> copyBoxes;
	shared<gpu::StorageBuffer> instanceBuffer;
	uint32_t instanceCapacity = 0;
	std::vector<math::mat4> skinMatrices;
	std::vector<SkinnedDraw> skinned;
	shared<gpu::StorageBuffer> skinBuffer;
	uint32_t skinCapacity = 0;
	utils::MeshCullingPass culling;
	utils::ScatterCullingPass scatter;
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

static auto sameGroup(const OpaqueDraw& iA, const DrawGroup& iB) -> bool {
	return iA.mesh == iB.mesh && iA.material == iB.material && iA.texture == iB.texture &&
		   iA.partLooks == iB.partLooks && iA.partBends == iB.partBends;
}

// The `MeshInstance::ids` of a draw.
static auto instanceIds(const MeshDrawParams& iParams) -> std::array<int32_t, 4> {
	const uint32_t flatAndLook = (iParams.partLook << 1U) | (iParams.flatDepth ? 1U : 0U);
	int32_t vertexData = iParams.vertexEntityIds ? 1 : 0;
	if (iParams.vertexEntityIds && iParams.partLooks != nullptr)
		vertexData = 2;
	if (iParams.vertexEntityIds && iParams.partBends != nullptr)
		vertexData += 4;
	return {iParams.entityId, static_cast<int32_t>(flatAndLook), vertexData, iParams.atlasTile};
}

static auto worldBox(const MeshResource& iMesh, const math::mat4& iModel) -> math::box3f {
	const auto& geometry = iMesh.getGeometry();
	return math::transformBox(iModel, math::box3f{geometry.boundsMin, geometry.boundsMax});
}

// The box of a draw, grown by what its vertices move.
static auto drawnBox(const MeshResource& iMesh, const math::mat4& iModel, const MeshDrawParams& iParams)
		-> math::box3f {
	const auto box = worldBox(iMesh, iModel);
	if (iParams.partBends == nullptr)
		return box;
	const math::vec3 reach{iParams.bendReach, iParams.bendReach, iParams.bendReach};
	return math::box3f{box.min() - reach, box.max() + reach};
}

static void queueOpaque(FrameData& ioData, const Renderer3D::MeshHandle& iMesh, const MeshResource& iResource,
						const math::mat4& iModel, const shared<gpu::Texture2D>& iTexture,
						const MeshDrawParams& iParams) {
	auto& data = ioData;
	data.opaque.push_back(OpaqueDraw{.mesh = iMesh,
									 .material = iParams.material,
									 .texture = iParams.material == nullptr ? iTexture : nullptr,
									 .partLooks = iParams.partLooks,
									 .partBends = iParams.partBends,
									 .instance = {.model = iModel, .tint = iParams.tint, .ids = instanceIds(iParams)},
									 .box = drawnBox(iResource, iModel, iParams)});
}

static void pushGroup(FrameData& ioData, DrawGroup iGroup) {
	ioData.groups.push_back({.visibleBase = static_cast<uint32_t>(ioData.instances.size()), .pad = {}});
	ioData.commands.push_back({.indexCount = iGroup.mesh->getIndexCount(),
							   .instanceCount = 0,
							   .firstIndex = 0,
							   .baseVertex = 0,
							   .baseInstance = 0});
	ioData.drawGroups.push_back(std::move(iGroup));
}

static void pushInstance(FrameData& ioData, const MeshInstance& iInstance, const math::box3f& iBox) {
	const auto& mn = iBox.min();
	const auto& mx = iBox.max();
	ioData.instances.push_back(iInstance);
	ioData.items.push_back({.boxMin = math::vec4{mn.x(), mn.y(), mn.z(), 0.f},
							.boxMax = math::vec4{mx.x(), mx.y(), mx.z(), 0.f},
							.group = static_cast<uint32_t>(ioData.groups.size() - 1),
							.pad = {}});
}

// Groups the queued opaque draws by mesh, material and texture, culls them and draws one instanced call per group.
static void flushOpaque(FrameData& ioData) {
	OWL_PROFILE_FUNCTION()

	auto& data = ioData;
	if (data.opaque.empty() && data.copies.empty())
		return;
	const auto count = static_cast<uint32_t>(data.opaque.size() + data.copies.size());
	data.order.resize(data.opaque.size());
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
	data.drawGroups.clear();
	for (const uint32_t index: data.order) {
		const auto& draw = data.opaque[index];
		if (data.drawGroups.empty() || !sameGroup(draw, data.drawGroups.back()))
			pushGroup(data, {.mesh = draw.mesh,
							 .material = draw.material,
							 .texture = draw.texture,
							 .partLooks = draw.partLooks,
							 .partBends = draw.partBends});
		pushInstance(data, draw.instance, draw.box);
	}
	for (const auto& draw: data.copiesDraws) {
		pushGroup(data, draw.group);
		for (uint32_t index = draw.first; index < draw.first + draw.count; ++index)
			pushInstance(data, data.copies[index], data.copyBoxes[index]);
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
		const auto& leader = data.drawGroups[group];
		const MeshInstanceBuffers buffers{.instances = data.instanceBuffer,
										  .visible = data.culling.getVisibleBuffer(),
										  .visibleBase = data.groups[group].visibleBase,
										  .partLooks = leader.partLooks,
										  .partBends = leader.partBends};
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
	data.copiesDraws.clear();
	data.copies.clear();
	data.copyBoxes.clear();
}

// Chooses the scattered objects on the GPU and draws them, one indirect call per submesh and level of detail.
static void flushScatter(FrameData& ioData) {
	OWL_PROFILE_FUNCTION()

	auto& scatter = ioData.scatter;
	if (!scatter.isGpu() || scatter.getDraws().empty())
		return;
	auto& renderer = (*ioData.renderer).get3D();
	const math::mat4 viewProjection = renderer.getViewProjection();
	const bool occlusion = !renderer.isShadowPass() && ioData.culling.hasPyramid(viewProjection);
	if (!scatter.cull(math::Frustum::fromViewProjection(viewProjection), occlusion))
		return;
	const auto draws = scatter.getDraws();
	for (size_t index = 0; index < draws.size(); ++index)
		renderer.drawMeshIndirect(draws[index].mesh,
								  {.instances = scatter.getInstanceBuffer(),
								   .visible = scatter.getVisibleBuffer(),
								   .visibleBase = draws[index].visibleBase},
								  scatter.getCommandBuffer(), static_cast<uint32_t>(index), {},
								  {.material = draws[index].material});
	ioData.stats.instancedBatchCount += static_cast<uint32_t>(draws.size());
	ioData.stats.opaqueDrawCount += scatter.getObjectCount();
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
	mp_data->scatter.init(m_renderer.getDevice(), mp_data->culling);
	mp_data->polylines.init(m_renderer.getDevice());
}

void RendererMesh::shutdown() {
	auto& data = *mp_data;
	data.scatter.shutdown();
	data.culling.shutdown();
	data.polylines.shutdown();
	data.instanceBuffer.reset();
	data.instanceCapacity = 0;
	data.skinBuffer.reset();
	data.skinCapacity = 0;
	data.skinMatrices.clear();
	data.skinned.clear();
	data.opaque.clear();
	data.copiesDraws.clear();
	data.copies.clear();
	data.copyBoxes.clear();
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
	data.copiesDraws.clear();
	data.copies.clear();
	data.copyBoxes.clear();
	data.skinned.clear();
	data.skinMatrices.clear();
	data.scatter.clear();
	data.polylines.begin(iCamera.getProjection(), iCamera.getView(),
						 iCamera.isCubeFace() ? ClipSpace::OpenGl : getClipSpace(m_renderer.getDevice()));
	data.stats = {};
}

void RendererMesh::endScene() {
	OWL_PROFILE_FUNCTION()

	flushOpaque(*mp_data);
	flushScatter(*mp_data);
	auto& data = *mp_data;
	const bool skin = uploadSkin(*mp_data);
	if (skin)
		flushSkinned(*mp_data);
	data.polylines.flush(m_renderer.get3D().getExposure());
	if (m_afterOpaque && !m_renderer.get3D().isShadowPass())
		m_afterOpaque();
	if (!m_renderer.get3D().isShadowPass()) {
		m_renderer.getVolume().flush();
		m_renderer.getPlasma().flush();
	}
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

void RendererMesh::drawSubmeshCopies(MeshResource& ioMesh, const size_t iSubmesh, const size_t iLod,
									 const std::span<const math::mat4> iModels, const MeshDrawParams& iParams) {
	drawSubmeshCopies(ioMesh, iSubmesh, iLod, iModels, {}, iParams);
}

void RendererMesh::drawSubmeshCopies(MeshResource& ioMesh, const size_t iSubmesh, const size_t iLod,
									 const std::span<const math::mat4> iModels, const std::span<const int32_t> iTiles,
									 const MeshDrawParams& iParams) {
	if (iModels.empty())
		return;
	auto& renderer = m_renderer.get3D();
	if (iParams.material != nullptr && iParams.material->isBlended()) {
		// Sorted one by one, or drawn in the depth of the blended shadows.
		for (const auto& model: iModels) drawSubmesh(ioMesh, iSubmesh, iLod, model, iParams);
		return;
	}
	if (renderer.isShadowPass() && renderer.isBlendedDepthOnly())
		return;
	const auto& mesh = ioMesh.getSubmeshMesh(iSubmesh, false, iLod, false);
	if (!mesh)
		return;
	auto& data = *mp_data;
	const auto count = static_cast<uint32_t>(iModels.size());
	data.copiesDraws.push_back({.group = {.mesh = mesh,
										  .material = iParams.material,
										  .texture = nullptr,
										  .partLooks = iParams.partLooks,
										  .partBends = iParams.partBends},
								.first = static_cast<uint32_t>(data.copies.size()),
								.count = count});
	auto ids = instanceIds(iParams);
	for (size_t index = 0; index < iModels.size(); ++index) {
		ids[3] = index < iTiles.size() ? iTiles[index] : iParams.atlasTile;
		data.copies.push_back({.model = iModels[index], .tint = iParams.tint, .ids = ids});
		data.copyBoxes.push_back(drawnBox(ioMesh, iModels[index], iParams));
	}
	if (renderer.isShadowPass())
		return;
	data.stats.opaqueDrawCount += count;
	if (iLod > 0)
		data.stats.lodDrawCount += count;
	if (iParams.flatDepth)
		data.stats.flatDrawCount += count;
}

void RendererMesh::buildOcclusion(const shared<gpu::Texture2D>& iDepth, const math::vec2ui& iSize,
								  const math::mat4& iViewProjection) {
	mp_data->culling.buildPyramid(iDepth, iSize, iViewProjection);
}

void RendererMesh::clearOcclusion() { mp_data->culling.clearPyramid(); }

auto RendererMesh::getScatter() -> utils::ScatterCullingPass& { return mp_data->scatter; }

auto RendererMesh::getStatistics() -> Statistics { return mp_data->stats; }

}// namespace owl::renderer
