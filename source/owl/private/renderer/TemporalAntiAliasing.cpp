/**
 * @file TemporalAntiAliasing.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/TemporalAntiAliasing.h"

#include "renderer/ClipSpace.h"
#include "renderer/MotionTable.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/FullScreenPass.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace owl::renderer {

namespace {

constexpr auto g_rendererKey = "temporal_aa";
constexpr auto g_shaderFolder = "post_process";
// Width of the colour box of the neighbourhood, in standard deviations.
constexpr float g_boxWidth = 1.25f;
constexpr uint32_t g_motionBinding = 2;
// Words of the first buffer of the motions, doubled until a frame fits.
constexpr uint32_t g_minMotionWords = 256;

auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct TemporalUbo {
	math::mat4 reprojection = math::identity<float, 4>();
	math::mat4 anchorReprojection = math::identity<float, 4>();
	math::vec4 frame{1.f, 1.f, 1.f, 1.f};
	math::vec4 params{TemporalAntiAliasing::g_frameShare, 0.f, g_boxWidth, 0.f};
	math::vec4 upscale{1.f, 1.f, 0.f, 0.f};
	math::mat4 toRelative = math::identity<float, 4>();
	math::mat4 previousClip = math::identity<float, 4>();
	math::vec4i motion{0, 0, 0, 0};
};

// Forward axis of a view, in the world.
auto forwardOf(const math::mat4& iView) -> math::vec3 {
	const math::mat4 world = inverse(iView);
	const math::vec3 forward{-world(0, 2), -world(1, 2), -world(2, 2)};
	const float length = forward.norm();
	return length > 0.f ? forward / length : forward;
}

auto toVec3(const math::vec3d& iVector) -> math::vec3 {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

// Vector from the anchor to the eye, along the axes of the anchor.
auto eyeFromAnchor(const TemporalAntiAliasing::View& iView) -> math::vec3 {
	const math::vec3 offset = toVec3(iView.eye - iView.anchor.position);
	const math::vec4 local = iView.anchor.rotation.transposed() * math::vec4{offset.x(), offset.y(), offset.z(), 0.f};
	return {local.x(), local.y(), local.z()};
}

}// namespace

struct TemporalAntiAliasing::Data {
	// Send the motions of the frame to the GPU, and their layout to `ubo`.
	void uploadMotions(const gpu::RenderDevice& iDevice);

	shared<gpu::DrawData> drawData;
	shared<gpu::UniformBuffer> uniformBuffer;
	// Words of the motion table of the frame.
	shared<gpu::StorageBuffer> motionBuffer;
	// Capacity of `motionBuffer`, in words.
	uint32_t motionCapacity = 0;
	// The two histories: the previous output is read while the other is written.
	std::array<shared<gpu::Framebuffer>, 2> history;
	// History the last resolve wrote.
	uint32_t current = 0;
	// Whether `history[current]` holds a resolved frame of `previous`.
	bool valid = false;
	// View of the last resolve.
	View previous;
	// Frames resolved, the index of the jitter.
	uint64_t frame = 0;
	// Parameters of the resolve of the frame, read by its pass.
	TemporalUbo ubo;
	// Motions of the resolve of the frame.
	Motions motions;
	// Reprojections of the resolve of the frame; it reads the history through them.
	Reuse reuse;
	// Move of the eye into `previous`, in metres.
	math::vec3d lastMove{0.0, 0.0, 0.0};
};

void TemporalAntiAliasing::Data::uploadMotions(const gpu::RenderDevice& iDevice) {
	ubo.motion = {0, 0, 0, motions.reduced.isValid() ? 1 : 0};
	std::span<const math::vec4i> words;
	if (motions.table != nullptr && (reuse.world || reuse.anchor))
		words = motions.table->build();
	const auto count = static_cast<uint32_t>(words.size());
	if (!motionBuffer || motionCapacity < count) {
		motionCapacity = std::bit_ceil(std::max(count, g_minMotionWords));
		motionBuffer = gpu::StorageBuffer::create(iDevice, motionCapacity * static_cast<uint32_t>(sizeof(math::vec4i)),
												  g_motionBinding, g_rendererKey);
	}
	if (!motionBuffer)
		return;
	if (words.empty()) {
		// The content of the buffer is streamed again each frame: one empty word takes the place of the last motions.
		const math::vec4i none{-1, -1, -1, -1};
		motionBuffer->setData(&none, sizeof(none), 0);
		return;
	}
	motionBuffer->setData(words.data(), count * static_cast<uint32_t>(sizeof(math::vec4i)), 0);
	ubo.motion.x() = static_cast<int32_t>(motions.table->getHashShift());
	ubo.motion.y() = static_cast<int32_t>(motions.table->getFirstMotionWord());
	ubo.motion.z() = 1;
}

TemporalAntiAliasing::TemporalAntiAliasing(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

TemporalAntiAliasing::~TemporalAntiAliasing() = default;

void TemporalAntiAliasing::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("TemporalAntiAliasing: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	const std::array<gpu::BindingDecl, 4> bindings{
			gpu::BindingDecl{.binding = 0,
							 .type = gpu::BindingType::UniformBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 1,
							 .type = gpu::BindingType::CombinedImageSampler,
							 .count = 3,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = g_motionBinding,
							 .type = gpu::BindingType::StorageBuffer,
							 .count = 1,
							 .stages = gpu::ShaderStage::Fragment},
			gpu::BindingDecl{.binding = 3,
							 .type = gpu::BindingType::CombinedImageSamplerInteger,
							 .count = 2,
							 .stages = gpu::ShaderStage::Fragment},
	};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->drawData =
			utils::createFullScreenDraw(m_renderer.getDevice(), g_shaderFolder, g_rendererKey,
										{.blendMode = gpu::BlendMode::Opaque, .depthTest = false, .depthWrite = false});
	mp_data->uniformBuffer = gpu::UniformBuffer::create(m_renderer.getDevice(), sizeof(TemporalUbo), 0, g_rendererKey);
	mp_data->uniformBuffer->bind();
}

void TemporalAntiAliasing::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("TemporalAntiAliasing: Already shut down.")
		return;
	}
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

auto TemporalAntiAliasing::halton(uint32_t iIndex, const uint32_t iBase) -> float {
	float fraction = 1.f;
	float result = 0.f;
	while (iIndex > 0 && iBase > 1) {
		fraction /= static_cast<float>(iBase);
		result += fraction * static_cast<float>(iIndex % iBase);
		iIndex /= iBase;
	}
	return result;
}

auto TemporalAntiAliasing::getJitter(const uint64_t iFrame, const math::vec2ui& iSize) -> math::vec2 {
	const auto index = static_cast<uint32_t>(iFrame % g_jitterPhases) + 1;
	// A pixel spans 2 / size in normalized device coordinates.
	return {(halton(index, 2) - 0.5f) * 2.f / static_cast<float>(std::max(iSize.x(), 1u)),
			(halton(index, 3) - 0.5f) * 2.f / static_cast<float>(std::max(iSize.y(), 1u))};
}

auto TemporalAntiAliasing::jitterProjection(const math::mat4& iProjection, const math::vec2& iJitter) -> math::mat4 {
	math::mat4 jittered = iProjection;
	for (size_t column = 0; column < 4; ++column) {
		jittered(0, column) += iJitter.x() * iProjection(3, column);
		jittered(1, column) += iJitter.y() * iProjection(3, column);
	}
	return jittered;
}

auto TemporalAntiAliasing::getReuse(const View& iPrevious, const View& iCurrent, const math::vec3d& iLastMove)
		-> Reuse {
	if (iPrevious.frameSize != iCurrent.frameSize)
		return {};
	Reuse reuse;
	const math::vec3d move = iCurrent.eye - iPrevious.eye;
	const bool steady = move.norm() <= g_cutDistance ||
						(move - iLastMove).norm() <= g_cutDistance + g_cutMoveRatio * iLastMove.norm();
	const math::vec3 before = forwardOf(iPrevious.view);
	const math::vec3 now = forwardOf(iCurrent.view);
	reuse.world = steady && before * now >= g_cutCosine;
	const auto& [id, position, rotation] = iCurrent.anchor;
	if (id == 0 || id != iPrevious.anchor.id)
		return reuse;
	const math::mat4 turn = rotation * iPrevious.anchor.rotation.transposed();
	const math::vec4 turned = turn * math::vec4{before.x(), before.y(), before.z(), 0.f};
	reuse.anchor = (eyeFromAnchor(iCurrent) - eyeFromAnchor(iPrevious)).norm() <= static_cast<float>(g_cutDistance) &&
				   math::vec3{turned.x(), turned.y(), turned.z()} * now >= g_cutCosine;
	// An anchor at rest reprojects as the world does: one fetch is enough.
	if (reuse.world && position == iPrevious.anchor.position && rotation == iPrevious.anchor.rotation)
		reuse.anchor = false;
	return reuse;
}

auto TemporalAntiAliasing::getReprojection(const View& iPrevious, const View& iCurrent) -> math::mat4 {
	const math::vec3 offset = toVec3(iCurrent.eye - iPrevious.eye);
	const math::mat4 current = iCurrent.projection * cameraRelativeView(iCurrent.view);
	const math::mat4 previous = iPrevious.projection * cameraRelativeView(iPrevious.view);
	return previous * math::translate(math::identity<float, 4>(), offset) * inverse(current);
}

auto TemporalAntiAliasing::getAnchorReprojection(const View& iPrevious, const View& iCurrent) -> math::mat4 {
	const auto identity = math::identity<float, 4>();
	const math::mat4 current = iCurrent.projection * cameraRelativeView(iCurrent.view);
	const math::mat4 previous = iPrevious.projection * cameraRelativeView(iPrevious.view);
	// From the current eye to the anchor, turned as the anchor did, then from the previous eye.
	const math::mat4 toAnchor = math::translate(identity, toVec3(iCurrent.eye - iCurrent.anchor.position));
	const math::mat4 fromAnchor = math::translate(identity, toVec3(iPrevious.anchor.position - iPrevious.eye));
	return previous * fromAnchor * iPrevious.anchor.rotation * iCurrent.anchor.rotation.transposed() * toAnchor *
		   inverse(current);
}

void TemporalAntiAliasing::resetHistory() {
	if (mp_data)
		mp_data->valid = false;
}

void TemporalAntiAliasing::releaseHistory() {
	if (!mp_data || !mp_data->history[0])
		return;
	mp_data->history = {};
	mp_data->valid = false;
}

auto TemporalAntiAliasing::isHistoryValid() const -> bool {
	return mp_data && (mp_data->reuse.world || mp_data->reuse.anchor);
}

auto TemporalAntiAliasing::getLastReuse() const -> Reuse { return mp_data ? mp_data->reuse : Reuse{}; }

auto TemporalAntiAliasing::getAnchorId() const -> uint64_t { return mp_data ? mp_data->previous.anchor.id : 0; }

auto TemporalAntiAliasing::getFrameIndex() const -> uint64_t { return mp_data ? mp_data->frame : 0; }

auto TemporalAntiAliasing::recordResolve(RenderGraph& ioGraph, const RenderGraph::Resource iColor,
										 const RenderGraph::Resource iDepth, const View& iView)
		-> RenderGraph::Resource {
	return recordResolve(ioGraph, iColor, iDepth, iView, Motions{});
}

auto TemporalAntiAliasing::recordResolve(RenderGraph& ioGraph, const RenderGraph::Resource iColor,
										 const RenderGraph::Resource iDepth, const View& iView, const Motions& iMotions)
		-> RenderGraph::Resource {
	using Graph = RenderGraph;
	if (!mp_data || iView.frameSize.x() == 0 || iView.frameSize.y() == 0)
		return iColor;
	auto& data = *mp_data;
	for (auto& history: data.history) {
		if (!history) {
			using Attachment = gpu::AttachmentSpecification;
			history = gpu::Framebuffer::create(
					m_renderer.getDevice(),
					{.size = iView.frameSize,
					 .attachments = {{.format = Attachment::Format::Rgba16F, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
					 .samples = 1,
					 .swapChainTarget = false,
					 .debugName = "temporal history"});
			data.valid = false;
		} else if (history->getSpecification().size != iView.frameSize) {
			history->resize(iView.frameSize);
			data.valid = false;
		}
		if (!history)
			return iColor;
	}
	data.reuse = data.valid ? getReuse(data.previous, iView, data.lastMove) : Reuse{};
	const bool readsHistory = data.reuse.world || data.reuse.anchor;
	const uint32_t written = data.current ^ 1u;
	if (data.reuse.world)
		data.ubo.reprojection = getReprojection(data.previous, iView);
	if (data.reuse.anchor)
		data.ubo.anchorReprojection = getAnchorReprojection(data.previous, iView);
	data.motions = iMotions;
	if (readsHistory) {
		data.ubo.toRelative = inverse(iView.projection * cameraRelativeView(iView.view));
		data.ubo.previousClip = data.previous.projection * cameraRelativeView(data.previous.view);
	}
	data.ubo.frame = {static_cast<float>(iView.frameSize.x()), static_cast<float>(iView.frameSize.y()),
					  1.f / static_cast<float>(iView.frameSize.x()), 1.f / static_cast<float>(iView.frameSize.y())};
	data.ubo.params = {g_frameShare, data.reuse.world ? 1.f : 0.f, g_boxWidth, data.reuse.anchor ? 1.f : 0.f};
	const math::vec2ui drawn = iView.drawnSize.x() == 0 ? iView.frameSize : iView.drawnSize;
	data.ubo.upscale = {static_cast<float>(drawn.x()), static_cast<float>(drawn.y()), iView.drawnJitter.x(),
						iView.drawnJitter.y()};
	const Graph::Resource previous =
			readsHistory ? ioGraph.importFramebuffer("temporal history", *data.history[data.current])
						 : Graph::Resource{};
	const Graph::Resource resolved = ioGraph.importFramebuffer("temporal resolve", *data.history[written]);
	ioGraph.addPass(
			"temporal anti-aliasing",
			[this, iColor, iDepth, previous, resolved](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(iColor);
				ioBuilder.read(iDepth);
				ioBuilder.read(mp_data->motions.reduced);
				if (previous.isValid())
					ioBuilder.read(previous);
				ioBuilder.write(resolved);
			},
			[this, iColor, iDepth, previous](const Graph::PassContext& iContext) -> void {
				if (!mp_data)
					return;
				const auto color = iContext.getTexture(iColor);
				const auto depth = iContext.getTexture(iDepth);
				// Without a history the colour fills its slot: a history never drawn is never sampled.
				const auto history = previous.isValid() ? iContext.getTexture(previous) : color;
				const auto ids = iContext.getTexture(Graph::getEntityIds(iDepth));
				const auto& reduced = mp_data->motions.reduced;
				const auto reducedIds = reduced.isValid() ? iContext.getTexture(Graph::getEntityIds(reduced)) : ids;
				if (!color || !depth || !history || !ids || !reducedIds)
					return;
				const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
				mp_data->uploadMotions(m_renderer.getDevice());
				mp_data->uniformBuffer->setData(&mp_data->ubo, sizeof(TemporalUbo), 0);
				if (mp_data->motionBuffer)
					mp_data->motionBuffer->bind(g_motionBinding);
				const std::array textures{color, depth, history, ids, reducedIds};
				m_renderer.getDevice().bindTextures(textures);
				m_renderer.getDevice().drawData(mp_data->drawData, 6);
			});
	data.current = written;
	data.lastMove = data.valid ? iView.eye - data.previous.eye : math::vec3d{0.0, 0.0, 0.0};
	data.valid = true;
	data.previous = iView;
	++data.frame;
	return resolved;
}

}// namespace owl::renderer
