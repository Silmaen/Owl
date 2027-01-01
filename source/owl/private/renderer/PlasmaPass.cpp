/**
 * @file PlasmaPass.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/PlasmaPass.h"

#include "math/linAlgebra.h"
#include "renderer/ClipSpace.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/FullScreenPass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace owl::renderer {

namespace {

constexpr auto g_rendererKey = "plasma";
// Room around the craft across the flow, and before and behind it in the depth map, in sizes.
constexpr float g_sideRoom = 0.7f;
constexpr float g_mapMargin = 0.05f;
// Distance ahead of the craft the layer is followed to, in standoffs.
constexpr float g_leadStandoffs = 3.f;
// Smallest size of a craft, as a share of its largest extent.
constexpr float g_minSizeShare = 0.05f;

// Stages of the shader.
constexpr int32_t g_stageMarch = 0;
constexpr int32_t g_stageRows = 1;
constexpr int32_t g_stageColumns = 2;

auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct PlasmaUbo {
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	math::mat4 toFlow = math::identity<float, 4>();
	// Normalised device bounds of the draw.
	math::vec4 bounds{-1.f, -1.f, 1.f, 1.f};
	// xy frame size, z 1 on a linear target, w steps of the march.
	math::vec4 frame{1.f, 1.f, 0.f, 48.f};
	// x half width of the map, y sign of its rows, z length of the craft, w length of the wake.
	math::vec4 flow{1.f, 1.f, 1.f, 6.f};
	// x range of the depth map, y its margin, z width of a texel, w texels on a side.
	math::vec4 map{1.f, 0.f, 1.f, 1.f};
	// rgb colour (sRGB as authored), w strength.
	math::vec4 front{1.f, 1.f, 1.f, 1.f};
	// rgb colour (sRGB as authored), w standoff.
	math::vec4 wake{1.f, 1.f, 1.f, 0.1f};
	// x turbulence, y seconds.
	math::vec4 detail{0.f, 0.f, 0.f, 0.f};
	// x entity id, y stage.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

auto dot(const math::vec3& iA, const math::vec3& iB) -> float { return iA * iB; }

auto columnOf(const math::mat4& iMatrix, const size_t iColumn) -> math::vec3 {
	return {iMatrix(0, iColumn), iMatrix(1, iColumn), iMatrix(2, iColumn)};
}

void setShape(PlasmaUbo& ioParams, const PlasmaFlow& iFlow) {
	ioParams.flow.x() = iFlow.halfWidth;
	ioParams.flow.z() = iFlow.length;
	ioParams.map = {iFlow.length + 2.f * g_mapMargin, g_mapMargin,
					2.f * iFlow.halfWidth / static_cast<float>(PlasmaPass::g_mapSize),
					static_cast<float>(PlasmaPass::g_mapSize)};
}

}// namespace

// ------------------------------------------------------------------------------------------------ PlasmaFlow

auto PlasmaFlow::getAxes() const -> math::mat4 {
	math::mat4 axes = math::identity<float, 4>();
	for (size_t column = 0; column < 3; ++column) {
		axes(0, column) = right[column];
		axes(1, column) = up[column];
		axes(2, column) = along[column];
	}
	return axes;
}

void PlasmaFlow::place(const math::box3f& iBounds) {
	const math::vec3 low = iBounds.min();
	const math::vec3 high = iBounds.max();
	const float halfX = std::max((high.x() - low.x()) * 0.5f, 0.f);
	const float halfY = std::max((high.y() - low.y()) * 0.5f, 0.f);
	const float depth = std::max(high.z() - low.z(), 0.f);
	const float widest = std::max({halfX, halfY, 1e-4f});
	size = std::max(std::sqrt(halfX * halfY), g_minSizeShare * std::max(widest, depth));
	halfWidth = widest / size + g_sideRoom;
	length = depth / size;
	origin = right * ((low.x() + high.x()) * 0.5f) + up * ((low.y() + high.y()) * 0.5f) + along * low.z();
}

auto PlasmaFlow::toFlow(const math::vec3& iEye) const -> math::mat4 {
	math::mat4 result = getAxes();
	const math::vec3 offset = iEye - origin;
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column) result(row, column) /= size;
	result(0, 3) = dot(right, offset) / size;
	result(1, 3) = dot(up, offset) / size;
	result(2, 3) = dot(along, offset) / size;
	return result;
}

auto PlasmaFlow::getBox(const PlasmaLook& iLook) const -> math::box3f {
	const float lead = std::max(iLook.standoff, 0.01f) * g_leadStandoffs;
	return {math::vec3{-halfWidth, -halfWidth, -lead},
			math::vec3{halfWidth, halfWidth, length + std::max(iLook.wakeLength, 0.f)}};
}

auto PlasmaFlow::getCamera() const -> Camera {
	const float half = halfWidth * size;
	Camera camera{math::orthoReversedZ(-half, half, -half, half, 0.f, (length + 2.f * g_mapMargin) * size)};
	const math::vec3 eye = origin - along * (g_mapMargin * size);
	math::mat4 transform = math::identity<float, 4>();
	for (size_t row = 0; row < 3; ++row) {
		transform(row, 0) = right[row];
		transform(row, 1) = up[row];
		transform(row, 2) = -along[row];
		transform(row, 3) = eye[row];
	}
	camera.setTransform(transform);
	return camera;
}

auto makePlasmaFlow(const math::vec3& iAlong, const math::mat4& iCraft) -> PlasmaFlow {
	PlasmaFlow flow;
	flow.along = iAlong.normalized();
	// Its own up axis, or its first one when the air comes along the former.
	math::vec3 reference = columnOf(iCraft, 1).normalized();
	if (std::abs(dot(reference, flow.along)) > 0.9f)
		reference = columnOf(iCraft, 0).normalized();
	flow.right = (flow.along ^ reference).normalized();
	flow.up = flow.right ^ flow.along;
	return flow;
}

auto coverOfBox(const math::mat4& iToClip, const math::box3f& iBox) -> std::optional<math::vec4> {
	const math::vec3 low = iBox.min();
	const math::vec3 high = iBox.max();
	constexpr float extreme = std::numeric_limits<float>::max();
	math::vec4 cover{extreme, extreme, -extreme, -extreme};
	uint32_t behind = 0;
	for (uint32_t corner = 0; corner < 8; ++corner) {
		const math::vec4 point =
				iToClip * math::vec4{(corner & 1u) != 0 ? high.x() : low.x(), (corner & 2u) != 0 ? high.y() : low.y(),
									 (corner & 4u) != 0 ? high.z() : low.z(), 1.f};
		if (point.w() <= 1e-4f) {
			++behind;
			continue;
		}
		const float x = point.x() / point.w();
		const float y = point.y() / point.w();
		cover = {std::min(cover.x(), x), std::min(cover.y(), y), std::max(cover.z(), x), std::max(cover.w(), y)};
	}
	if (behind == 8)
		return std::nullopt;
	if (behind > 0)
		return math::vec4{-1.f, -1.f, 1.f, 1.f};
	if (cover.x() >= 1.f || cover.y() >= 1.f || cover.z() <= -1.f || cover.w() <= -1.f)
		return std::nullopt;
	return math::vec4{std::max(cover.x(), -1.f), std::max(cover.y(), -1.f), std::min(cover.z(), 1.f),
					  std::min(cover.w(), 1.f)};
}

// ------------------------------------------------------------------------------------------------ PlasmaPass

struct PlasmaPass::Data {
	shared<gpu::DrawData> filterDraw;
	shared<gpu::DrawData> glowDraw;
	shared<gpu::UniformBuffer> uniformBuffer;
	std::array<Item, g_maxPlasmas> items{};
	uint32_t count = 0;
	View view;
};

PlasmaPass::PlasmaPass(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

PlasmaPass::~PlasmaPass() = default;

auto PlasmaPass::prepare() -> bool {
	if (mp_data)
		return true;
	auto& device = m_renderer.getDevice();
	const auto api = device.getApi();
	if (api != gpu::RenderAPI::Type::OpenGL && api != gpu::RenderAPI::Type::Vulkan)
		return false;
	OWL_PROFILE_FUNCTION()

	mp_data = mkUniq<Data>();
	const std::array<gpu::BindingDecl, 2> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::VertexFragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = 2,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(device, g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{device, blockId()};
	mp_data->filterDraw =
			utils::createFullScreenDraw(device, g_rendererKey, g_rendererKey,
										{.blendMode = gpu::BlendMode::Opaque, .depthTest = false, .depthWrite = false});
	mp_data->glowDraw = utils::createFullScreenDraw(
			device, g_rendererKey, g_rendererKey,
			{.blendMode = gpu::BlendMode::Additive, .depthTest = false, .depthWrite = false});
	mp_data->uniformBuffer = gpu::UniformBuffer::create(device, sizeof(PlasmaUbo), 0, g_rendererKey);
	return true;
}

void PlasmaPass::shutdown() {
	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

void PlasmaPass::gather(const shared<gpu::Texture2D>& iDepth, const PlasmaFlow& iFlow) {
	filterShape(iDepth, iFlow, g_stageRows);
}

void PlasmaPass::spread(const shared<gpu::Texture2D>& iRows, const PlasmaFlow& iFlow) {
	filterShape(iRows, iFlow, g_stageColumns);
}

void PlasmaPass::filterShape(const shared<gpu::Texture2D>& iSource, const PlasmaFlow& iFlow, const int32_t iStage) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data || !iSource)
		return;
	auto& device = m_renderer.getDevice();
	const gpu::RendererDescriptors::ScopedActive scoped{device, blockId()};
	PlasmaUbo params;
	setShape(params, iFlow);
	params.ids[1] = iStage;
	gpu::beginRenderPass(device);
	mp_data->uniformBuffer->setData(&params, sizeof(PlasmaUbo), 0);
	mp_data->uniformBuffer->bind();
	const std::array textures{iSource, iSource};
	device.bindTextures(textures);
	device.drawData(mp_data->filterDraw, 6);
}

void PlasmaPass::begin(const View& iView) {
	if (!mp_data)
		return;
	mp_data->view = iView;
	mp_data->count = 0;
}

void PlasmaPass::queue(const Item& iItem) {
	if (!mp_data || iItem.look == nullptr || iItem.flow == nullptr || !iItem.shape || mp_data->count >= g_maxPlasmas)
		return;
	mp_data->items[mp_data->count] = iItem;
	++mp_data->count;
}

void PlasmaPass::flush() {
	if (!mp_data || mp_data->count == 0)
		return;
	OWL_PROFILE_FUNCTION()

	auto& device = m_renderer.getDevice();
	const gpu::RendererDescriptors::ScopedActive scoped{device, blockId()};
	const View& view = mp_data->view;
	PlasmaUbo params;
	params.inverseViewProjection = inverse(view.relativeViewProjection);
	params.frame = {
			static_cast<float>(std::max(view.frameSize.x(), 1u)), static_cast<float>(std::max(view.frameSize.y(), 1u)),
			gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f, static_cast<float>(std::clamp(view.steps, 8u, 64u))};
	gpu::beginRenderPass(device);
	for (uint32_t index = 0; index < mp_data->count && view.sceneDepth; ++index) {
		const Item& item = mp_data->items[index];
		const PlasmaLook& look = *item.look;
		params.toFlow = item.flow->toFlow(view.eye);
		const auto cover = coverOfBox(view.relativeViewProjection * inverse(params.toFlow), item.flow->getBox(look));
		if (!cover)
			continue;
		params.bounds = *cover;
		setShape(params, *item.flow);
		const Camera camera = item.flow->getCamera();
		params.flow.y() = toDeviceClipSpace(device, camera, camera.getProjection())(1, 1) < 0.f ? -1.f : 1.f;
		params.flow.w() = std::max(look.wakeLength, 0.f);
		params.front = {look.frontColor.x(), look.frontColor.y(), look.frontColor.z(), item.strength};
		params.wake = {look.wakeColor.x(), look.wakeColor.y(), look.wakeColor.z(), std::max(look.standoff, 0.01f)};
		params.detail = {std::clamp(look.turbulence, 0.f, 1.f), view.seconds, 0.f, 0.f};
		params.ids = {item.entityId, g_stageMarch, 0, 0};
		mp_data->uniformBuffer->setData(&params, sizeof(PlasmaUbo), 0);
		mp_data->uniformBuffer->bind();
		const std::array textures{item.shape, view.sceneDepth};
		device.bindTextures(textures);
		device.drawData(mp_data->glowDraw, 6);
	}
	// The graph owns the textures: they are not kept between two frames.
	for (uint32_t index = 0; index < mp_data->count; ++index) mp_data->items[index] = {};
	mp_data->count = 0;
	mp_data->view.sceneDepth.reset();
}

}// namespace owl::renderer
