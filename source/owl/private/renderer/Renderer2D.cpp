/**
 * @file Renderer2D.cpp
 * @author Silmaen
 * @date 18/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer2D.h"

#include "app/Application.h"
#include "renderer/BackgroundRenderer.h"
#include "renderer/ClipSpace.h"
#include "renderer/Renderer.h"
#include "renderer/RendererTilemap.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/DrawRuns.h"
#include "renderer/utils/Lighting2DState.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::renderer {

namespace utils::inline r2d {
constexpr uint32_t g_maxQuadsPerBatch = 20000;
constexpr uint32_t g_maxCirclesPerBatch = 20000;
constexpr uint32_t g_maxLinesPerBatch = 20000;
constexpr uint32_t g_maxTextGlyphsPerBatch = 20000;
constexpr uint32_t g_maxBoxesPerBatch = 4096;
constexpr uint32_t g_maxTransientWorldsPerBatch = 20000;
// A run costs a draw: a batch with this many runs is drawn before it grows more.
constexpr uint32_t g_maxRunsPerBatch = 4096;
// Shapes flush earlier than glyphs: 20000 matrices plus their instances leave the cache (+30 % per quad).
constexpr uint32_t g_maxShapeTransientsPerBatch = 4096;

constexpr std::array g_quadVertexPositions = {math::vec4{-0.5f, -0.5f, 0.0f, 1.0f}, math::vec4{0.5f, -0.5f, 0.0f, 1.0f},
											  math::vec4{0.5f, 0.5f, 0.0f, 1.0f}, math::vec4{-0.5f, 0.5f, 0.0f, 1.0f}};

static uint32_t g_MaxTextureSlots = 0;

struct QuadInstance {
	int32_t worldIndex;
	// Texture slot of the normal map, -1 for none.
	int32_t normalIndex;
	// Bit 0: lit by the 2D lights; bit 1: shadow caster.
	uint32_t flags;
	uint32_t _pad0;
	math::vec4 color;
	std::array<math::vec2, 4> uv;
	uint32_t texIndex;
	int32_t entityId;
	math::vec2 tilingFactor;
};
static_assert(sizeof(QuadInstance) == 80, "QuadInstance must match shader std430 layout");

constexpr uint32_t g_quadLit = 1u;
constexpr uint32_t g_quadShadowCaster = 2u;

// A 2D light as `light2d.slangh` reads it (std430).
struct Light2DGpu {
	math::vec4 positionRadius;
	math::vec4 colorFalloff;
	math::vec4 spot;
	// x: first bin of its shadow row (-1 none), y: penumbra in bins, z: bins per row.
	math::vec4 shadow;
};
static_assert(sizeof(Light2DGpu) == 64, "Light2DGpu must match Light2D of light2d.slangh");

struct CircleInstance {
	int32_t worldIndex;
	float arcStart;
	float arcSweep;
	uint32_t _pad0;
	math::vec4 color;
	float thickness;
	float fade;
	int32_t entityId;
	uint32_t _pad1;
};
static_assert(sizeof(CircleInstance) == 48, "CircleInstance must match shader std430 layout");

struct LineInstance {
	math::vec3 point1;
	float _pad0;
	math::vec3 point2;
	float _pad1;
	math::vec4 color;
	int32_t entityId;
	float _pad2[3];
};
static_assert(sizeof(LineInstance) == 64, "LineInstance must match shader std430 layout");

struct TextInstance {
	int32_t worldIndex;
	uint32_t _pad0[3];
	math::vec4 color;
	std::array<math::vec2, 4> uv;
	uint32_t texIndex;
	int32_t entityId;
	math::vec2 outlineUv;
	math::vec4 outlineColor;
};
static_assert(sizeof(TextInstance) == 96, "TextInstance must match shader std430 layout");

struct BoxInstance {
	int32_t worldIndex;
	uint32_t texIndex;
	int32_t entityId;
	float cornerRadius;
	math::vec4 topColor;
	math::vec4 bottomColor;
	math::vec4 borderColor;
	math::vec4 shadowColor;
	math::vec2 size;
	math::vec2 shadowOffset;
	float shadowBlur;
	float borderWidth;
	// Grow of the drawn quad past each edge of the box, room for the shadow and the antialiasing.
	float margin;
	float _pad0;
	math::vec4 sliceInsets;
	math::vec4 sliceUv;
	math::vec4 uvRect;
};
static_assert(sizeof(BoxInstance) == 160, "BoxInstance must match shader std430 layout");

// Glyphs of a string laid out in its frame, kept while its font, text and layout stay the same.
struct ShapedText {
	shared<data::fonts::Font> font;
	std::string text;
	data::fonts::TextLayout layout;
	std::vector<data::fonts::Font::GlyphMetrics> glyphs;
};

// Direct-mapped: a string that changes every frame reuses the capacity of its slot instead of allocating.
constexpr size_t g_shapedTextSlots = 1024;

template<typename InstanceT>
struct BatchData {
	std::vector<InstanceT> instances;
	shared<gpu::DrawData> drawData;
	// The same draw tested against the depth attachment (`Renderer2D::setDepthTest`).
	shared<gpu::DrawData> depthDrawData;
	shared<gpu::StorageBuffer> ssbo;
};

template<typename InstanceT>
void resetBatch(BatchData<InstanceT>& iData, uint32_t iReserve) {
	iData.instances.clear();
	iData.instances.reserve(iReserve);
}

// Slot of a texture bound in the current batch, keyed by its backend identity; stale when generation differs.
struct TextureSlotEntry {
	uint64_t backendId = 0;
	uint32_t slot = 0;
	uint32_t generation = 0;
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	Renderer2D* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	struct CameraData {
		math::mat4 viewProjection;
		// x: linear target, y: 2D light count, z: lights on the ground plane (x, z), w: layer of a 3D scene.
		std::array<int32_t, 4> flags{};
		// rgb: linear ambient of the 2D lights; w: 1 when the 2D lighting is on.
		math::vec4 ambient{1.f, 1.f, 1.f, 0.f};
	};
	static_assert(sizeof(CameraData) == 96,
				  "CameraData must match the std140 layout of Camera in the renderer2D shaders.");
	CameraData cameraBuffer{};
	BatchData<QuadInstance> quad;
	BatchData<CircleInstance> circle;
	BatchData<LineInstance> line;
	BatchData<TextInstance> text;
	BatchData<BoxInstance> box;
	// Draw order of the batch: sorted by key at flush only when a key went backwards.
	DrawRuns runs;
	Renderer2D::Statistics stats;
	shared<gpu::Texture2D> whiteTexture;
	shared<gpu::UniformBuffer> cameraUniformBuffer;
	std::vector<shared<gpu::Texture2D>> textureSlots;
	uint32_t textureSlotIndex = 1;
	// Open-addressing table (power of two, at least twice the slot count), emptied by bumping the generation.
	std::vector<TextureSlotEntry> textureLookup;
	uint32_t textureLookupGeneration = 1;
	const gpu::Texture* lastTexture = nullptr;
	uint32_t lastTextureSlot = 0;
	std::vector<math::mat4> sceneWorlds;
	bool sceneWorldsDirty = false;
	uint32_t sceneWorldsCapacity = 0;
	shared<gpu::StorageBuffer> sceneWorldsSsbo;
	shared<gpu::StorageBuffer> sceneWorldsFallback;
	std::vector<math::mat4> transientWorlds;
	shared<gpu::StorageBuffer> transientWorldsSsbo;
	std::optional<Renderer2D::Scissor> scissor;
	// The primitives of the batch are tested against the depth attachment.
	bool depthTest = false;
	// Light and shadow buffers, light count and ambient, read by the other 2D renderers each frame.
	Lighting2DState lighting;
	// Reused every frame: the lights and the shadow rows of the shadow-casting ones.
	std::vector<Light2DGpu> lights;
	std::vector<float> shadowRows;
	std::vector<ShapedText> shapedTexts;
};
}// namespace utils::inline r2d

namespace {

// Identifier of this renderer's descriptor block, resolved once.
auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId("Renderer2D");
	return sId;
}

void setLightingParameters(utils::InternalData& ioData, const int32_t iLightCount, const math::vec4& iAmbient) {
	ioData.cameraBuffer.flags[1] = iLightCount;
	ioData.cameraBuffer.ambient = iAmbient;
	ioData.lighting.lightCount = iLightCount;
	ioData.lighting.ambient = iAmbient;
}

auto allocateTransientWorld(utils::InternalData& ioData, const math::mat4& iMatrix,
							const uint32_t iBatchLimit = utils::g_maxTransientWorldsPerBatch) -> int32_t {
	if (ioData.transientWorlds.size() >= iBatchLimit)
		ioData.owner->nextBatch();
	const auto slot = static_cast<int32_t>(ioData.transientWorlds.size());
	ioData.transientWorlds.push_back(iMatrix);
	return -(slot + 1);
}

// Transient path of resolveWorldIndex, kept out of line so the scene-world path stays a compare.
[[gnu::noinline]] auto allocateTransientTransform(utils::InternalData& ioData, const math::Transform& iTransform)
		-> int32_t {
	return allocateTransientWorld(ioData, iTransform(), utils::g_maxShapeTransientsPerBatch);
}

inline auto resolveWorldIndex(utils::InternalData& ioData, const int32_t iRequested, const math::Transform& iTransform)
		-> int32_t {
	return iRequested >= 0 ? iRequested : allocateTransientTransform(ioData, iTransform);
}

// The box behind a string: the measured text block grown by the padding, drawn as a quad of the quad batch.
void drawTextBackground(utils::InternalData& ioData, const StringData& iString, const math::mat4& iStringMat) {
	const auto box = data::fonts::measureTextLayout(*iString.font, iString.text, iString.layout);
	const math::vec2 padding{iString.backgroundPadding, iString.backgroundPadding};
	const math::vec2 low = box.min() - padding;
	const math::vec2 size = box.max() + padding - low;
	if (size.x() <= 0.f || size.y() <= 0.f)
		return;
	const math::vec2 center = low + size * 0.5f;
	math::mat4 boxMat = iStringMat;
	for (size_t row = 0; row < 4; ++row) {
		boxMat(row, 3) = iStringMat(row, 0) * center.x() + iStringMat(row, 1) * center.y() + iStringMat(row, 3);
		boxMat(row, 0) = iStringMat(row, 0) * size.x();
		boxMat(row, 1) = iStringMat(row, 1) * size.y();
	}
	if (ioData.quad.instances.size() >= utils::g_maxQuadsPerBatch || ioData.runs.size() >= utils::g_maxRunsPerBatch)
		ioData.owner->nextBatch();
	const Quad2DData defaults;
	ioData.quad.instances.push_back(utils::QuadInstance{.worldIndex = allocateTransientWorld(ioData, boxMat),
														.normalIndex = -1,
														.flags = 0u,
														._pad0 = 0u,
														.color = iString.backgroundColor,
														.uv = defaults.textureCoords,
														.texIndex = 0,
														.entityId = iString.entityId,
														.tilingFactor = defaults.tilingFactor});
	ioData.runs.note(utils::RunKind::Quad, iString.depth);
	ioData.stats.quadCount++;
}

// Uploads and draws `iCount` instances of a batch, from `iBegin`.
template<typename InstanceT>
void drawRange(utils::InternalData& ioData, utils::BatchData<InstanceT>& iBatch, const uint32_t iBegin,
			   const uint32_t iCount, const uint32_t iIndexCount) {
	iBatch.ssbo->setData(iBatch.instances.data() + iBegin, static_cast<uint32_t>(iCount * sizeof(InstanceT)), 0);
	iBatch.ssbo->bind();
	ioData.device->drawDataInstanced(ioData.depthTest ? iBatch.depthDrawData : iBatch.drawData, iIndexCount, iCount);
	ioData.stats.drawCalls++;
}

void drawRun(utils::InternalData& ioData, const utils::RunKind iKind, const uint32_t iBegin, const uint32_t iCount) {
	switch (iKind) {
		case utils::RunKind::Quad:
			drawRange(ioData, ioData.quad, iBegin, iCount, 6u);
			break;
		case utils::RunKind::Circle:
			drawRange(ioData, ioData.circle, iBegin, iCount, 6u);
			break;
		case utils::RunKind::Line:
			drawRange(ioData, ioData.line, iBegin, iCount, 2u);
			break;
		case utils::RunKind::Text:
			drawRange(ioData, ioData.text, iBegin, iCount, 6u);
			break;
		case utils::RunKind::Box:
			drawRange(ioData, ioData.box, iBegin, iCount, 6u);
			break;
	}
}

void drawRuns(utils::InternalData& ioData) {
	ioData.runs.forEachDraw([&ioData](const utils::RunKind iKind, const uint32_t iBegin,
									  const uint32_t iCount) -> void { drawRun(ioData, iKind, iBegin, iCount); });
}

void forgetTextureSlots(utils::InternalData& ioData) {
	ioData.lastTexture = nullptr;
	if (++ioData.textureLookupGeneration != 0)
		return;
	std::ranges::fill(ioData.textureLookup, utils::TextureSlotEntry{});
	ioData.textureLookupGeneration = 1;
}

auto textureLookupEntry(utils::InternalData& ioData, const uint64_t iBackendId) -> utils::TextureSlotEntry& {
	const auto mask = ioData.textureLookup.size() - 1;
	// Fibonacci hashing spreads the small consecutive ids of the backends over the table.
	auto index = static_cast<size_t>((iBackendId * 0x9E3779B97F4A7C15ULL) >> 32U) & mask;
	while (true) {
		auto& entry = ioData.textureLookup[index];
		if (entry.generation != ioData.textureLookupGeneration || entry.backendId == iBackendId)
			return entry;
		index = (index + 1) & mask;
	}
}

// Binds a texture not yet in the batch to a new slot (or starts a new batch), keyed by its backend identity.
[[gnu::noinline]] auto bindNewTextureSlot(utils::InternalData& ioData, const shared<gpu::Texture>& iTexture)
		-> uint32_t {
	const uint64_t backendId = iTexture->getBackendId();
	auto* entry = &textureLookupEntry(ioData, backendId);
	if (entry->generation != ioData.textureLookupGeneration) {
		if (ioData.textureSlotIndex >= utils::g_MaxTextureSlots) {
			ioData.owner->nextBatch();
			entry = &textureLookupEntry(ioData, backendId);
		}
		const uint32_t index = ioData.textureSlotIndex++;
		ioData.textureSlots[index] = std::static_pointer_cast<gpu::Texture2D>(iTexture);
		*entry = {.backendId = backendId, .slot = index, .generation = ioData.textureLookupGeneration};
	}
	ioData.lastTexture = iTexture.get();
	ioData.lastTextureSlot = entry->slot;
	return entry->slot;
}

// Bitwise: a cached layout is reused only for the very same options.
auto isSameLayout(const data::fonts::TextLayout& iLeft, const data::fonts::TextLayout& iRight) -> bool {
	const auto bits = [](const float iValue) -> uint32_t { return std::bit_cast<uint32_t>(iValue); };
	return bits(iLeft.fontSize) == bits(iRight.fontSize) && bits(iLeft.boxSize.x()) == bits(iRight.boxSize.x()) &&
		   bits(iLeft.boxSize.y()) == bits(iRight.boxSize.y()) && iLeft.horizontal == iRight.horizontal &&
		   iLeft.vertical == iRight.vertical && iLeft.wrap == iRight.wrap && iLeft.fit == iRight.fit &&
		   bits(iLeft.minFontSize) == bits(iRight.minFontSize) && bits(iLeft.kerning) == bits(iRight.kerning) &&
		   bits(iLeft.lineSpacing) == bits(iRight.lineSpacing);
}

auto shapedTextSlot(const StringData& iString) -> size_t {
	const auto& layout = iString.layout;
	size_t hash = std::hash<std::string_view>{}(iString.text);
	for (const size_t part:
		 {std::hash<const void*>{}(iString.font.get()), size_t{std::bit_cast<uint32_t>(layout.fontSize)},
		  size_t{std::bit_cast<uint32_t>(layout.boxSize.x())}, size_t{std::bit_cast<uint32_t>(layout.boxSize.y())}})
		hash ^= part + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
	return hash & (utils::g_shapedTextSlots - 1);
}

auto shapedGlyphs(utils::InternalData& ioData, const StringData& iString)
		-> std::span<const data::fonts::Font::GlyphMetrics> {
	auto& entry = ioData.shapedTexts[shapedTextSlot(iString)];
	if (entry.font != iString.font || !isSameLayout(entry.layout, iString.layout) || entry.text != iString.text) {
		entry.font = iString.font;
		entry.text.assign(iString.text);
		entry.layout = iString.layout;
		entry.glyphs.clear();
		data::fonts::forEachLaidOutGlyph(
				*iString.font, iString.text, iString.layout,
				[&entry](const data::fonts::Font::GlyphMetrics& iGlyph) -> void { entry.glyphs.push_back(iGlyph); });
	}
	return entry.glyphs;
}

// Texture slot of a quad's texture; the few bound slots are scanned before the hash is consulted.
inline auto textureSlotOf(utils::InternalData& ioData, const shared<gpu::Texture>& iTexture) -> uint32_t {
	if (iTexture.get() == ioData.lastTexture)
		return ioData.lastTextureSlot;
	const auto* slots = ioData.textureSlots.data();
	const uint32_t count = ioData.textureSlotIndex;
	for (uint32_t i = 1; i < count; ++i)
		if (slots[i].get() == iTexture.get())
			return i;
	return bindNewTextureSlot(ioData, iTexture);
}
}// namespace

struct Renderer2D::Data : utils::InternalData {};

Renderer2D::Renderer2D(Renderer& ioRenderer) : m_renderer{ioRenderer} {}

Renderer2D::~Renderer2D() = default;

void Renderer2D::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data) {
		OWL_CORE_WARN("Renderer2D: Already initiated.")
		mp_data.reset();
	}
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();

	{
		const std::array<gpu::BindingDecl, 7> r2dBindings{
				gpu::BindingDecl{.binding = 0,
								 .type = gpu::BindingType::UniformBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::VertexFragment},
				gpu::BindingDecl{.binding = 1,
								 .type = gpu::BindingType::CombinedImageSampler,
								 .count = 32,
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
				gpu::BindingDecl{.binding = 5,
								 .type = gpu::BindingType::StorageBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::Fragment},
				gpu::BindingDecl{.binding = 6,
								 .type = gpu::BindingType::StorageBuffer,
								 .count = 1,
								 .stages = gpu::ShaderStage::Fragment},
		};
		gpu::RendererDescriptors::declare(m_renderer.getDevice(), "Renderer2D", r2dBindings);
	}
	const gpu::RendererDescriptors::ScopedActive r2dScoped{m_renderer.getDevice(), blockId()};

	std::vector<uint32_t> quadIndices = {0, 1, 2, 2, 3, 0};
	std::vector<uint32_t> lineIndices = {0, 1};

	constexpr gpu::PipelineState depthTested{.depthTest = true, .depthWrite = false};
	const auto setupCornerVbo = [&quadIndices, this](const std::string& iShaderName,
													 const gpu::PipelineState& iState) -> shared<gpu::DrawData> {
		auto draw = gpu::DrawData::create(m_renderer.getDevice());
		draw->init({{"i_CornerIndex", gpu::ShaderDataType::Int}}, "renderer2D", quadIndices, iShaderName, iState);
		constexpr std::array<int32_t, 4> corners{0, 1, 2, 3};
		draw->setVertexData(corners.data(), static_cast<uint32_t>(corners.size() * sizeof(int32_t)));
		return draw;
	};
	const auto setupLineVbo = [&lineIndices, this](const gpu::PipelineState& iState) -> shared<gpu::DrawData> {
		auto draw = gpu::DrawData::create(m_renderer.getDevice());
		draw->init({{"i_EndpointIndex", gpu::ShaderDataType::Int}}, "renderer2D", lineIndices, "line", iState);
		constexpr std::array<int32_t, 2> endpoints{0, 1};
		draw->setVertexData(endpoints.data(), static_cast<uint32_t>(endpoints.size() * sizeof(int32_t)));
		return draw;
	};

	mp_data->quad.drawData = setupCornerVbo("quad", {});
	mp_data->quad.depthDrawData = setupCornerVbo("quad", depthTested);
	mp_data->circle.drawData = setupCornerVbo("circle", {});
	mp_data->circle.depthDrawData = setupCornerVbo("circle", depthTested);
	mp_data->text.drawData = setupCornerVbo("text", {});
	mp_data->text.depthDrawData = setupCornerVbo("text", depthTested);
	mp_data->box.drawData = setupCornerVbo("box", {});
	mp_data->box.depthDrawData = setupCornerVbo("box", depthTested);
	mp_data->line.drawData = setupLineVbo({.topology = gpu::PrimitiveTopology::Lines});
	mp_data->line.depthDrawData =
			setupLineVbo({.topology = gpu::PrimitiveTopology::Lines, .depthTest = true, .depthWrite = false});

	mp_data->whiteTexture = gpu::Texture2D::create(
			m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {1, 1}, .format = gpu::ImageFormat::Rgba8});
	uint32_t whiteTextureData = 0xffffffff;
	mp_data->whiteTexture->setData(&whiteTextureData, sizeof(uint32_t));

	utils::g_MaxTextureSlots = m_renderer.getDevice().getMaxTextureSlots();
	mp_data->textureSlots.resize(utils::g_MaxTextureSlots);
	mp_data->textureSlots[0] = mp_data->whiteTexture;
	mp_data->textureLookup.resize(std::bit_ceil(2 * size_t{utils::g_MaxTextureSlots}));

	mp_data->cameraUniformBuffer = gpu::UniformBuffer::create(m_renderer.getDevice(),
															  sizeof(utils::InternalData::CameraData), 0, "Renderer2D");
	mp_data->cameraUniformBuffer->bind();

	mp_data->quad.ssbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), utils::g_maxQuadsPerBatch * sizeof(utils::QuadInstance), 2, "Renderer2D");
	mp_data->circle.ssbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), utils::g_maxCirclesPerBatch * sizeof(utils::CircleInstance), 2, "Renderer2D");
	mp_data->line.ssbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), utils::g_maxLinesPerBatch * sizeof(utils::LineInstance), 2, "Renderer2D");
	mp_data->text.ssbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), utils::g_maxTextGlyphsPerBatch * sizeof(utils::TextInstance), 2, "Renderer2D");
	mp_data->box.ssbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), utils::g_maxBoxesPerBatch * sizeof(utils::BoxInstance), 2, "Renderer2D");

	mp_data->sceneWorldsFallback = gpu::StorageBuffer::create(
			m_renderer.getDevice(), static_cast<uint32_t>(sizeof(math::mat4)), 3, "Renderer2D");
	{
		const math::mat4 identity = math::identity<float, 4>();
		mp_data->sceneWorldsFallback->setData(&identity, static_cast<uint32_t>(sizeof(math::mat4)), 0);
	}
	mp_data->transientWorldsSsbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), utils::g_maxTransientWorldsPerBatch * sizeof(math::mat4), 4, "Renderer2D");
	mp_data->transientWorlds.reserve(utils::g_maxTransientWorldsPerBatch);
	mp_data->runs.reserve(utils::g_maxRunsPerBatch);
	mp_data->lighting.lights = gpu::StorageBuffer::create(
			m_renderer.getDevice(), g_maxLights2D * static_cast<uint32_t>(sizeof(utils::Light2DGpu)), 5, "Renderer2D");
	mp_data->lighting.shadows = gpu::StorageBuffer::create(
			m_renderer.getDevice(), g_maxLights2D * g_shadow2DBins * static_cast<uint32_t>(sizeof(float)), 6,
			"Renderer2D");
	mp_data->shapedTexts.resize(utils::g_shapedTextSlots);
	mp_data->lights.reserve(g_maxLights2D);
	mp_data->shadowRows.reserve(size_t{g_maxLights2D} * g_shadow2DBins);
}

void Renderer2D::shutdown() {
	OWL_PROFILE_FUNCTION()

	if (!mp_data) {
		OWL_CORE_WARN("Renderer2D: Already shut down.")
		return;
	}

	mp_data->cameraUniformBuffer.reset();
	mp_data->whiteTexture.reset();
	for (auto& text: mp_data->textureSlots) {
		if (text == nullptr)
			continue;
		text.reset();
	}
	mp_data->quad = utils::BatchData<utils::QuadInstance>{};
	mp_data->circle = utils::BatchData<utils::CircleInstance>{};
	mp_data->line = utils::BatchData<utils::LineInstance>{};
	mp_data->text = utils::BatchData<utils::TextInstance>{};
	mp_data->box = utils::BatchData<utils::BoxInstance>{};
	mp_data->sceneWorlds.clear();
	mp_data->sceneWorldsSsbo.reset();
	mp_data->sceneWorldsFallback.reset();
	mp_data->transientWorldsSsbo.reset();
	mp_data->transientWorlds.clear();
	mp_data->transientWorlds.shrink_to_fit();
	mp_data.reset();
	gpu::RendererDescriptors::release("Renderer2D");
}

void Renderer2D::beginScene(const Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	{
		const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
		mp_data->cameraBuffer.viewProjection =
				toDeviceClipSpace(m_renderer.getDevice(), iCamera, iCamera.getViewProjection());
		mp_data->cameraBuffer.flags[0] = gpu::Framebuffer::isLinearTargetBound() ? 1 : 0;
		mp_data->cameraBuffer.flags[2] = 0;
		mp_data->cameraBuffer.flags[3] = 0;
		setLightingParameters(*mp_data, 0, math::vec4{1.f, 1.f, 1.f, 0.f});
		mp_data->cameraUniformBuffer->setData(&mp_data->cameraBuffer, sizeof(utils::InternalData::CameraData), 0);
	}
	mp_data->scissor.reset();
	mp_data->depthTest = false;
	startBatch();
	m_renderer.getTilemap().beginScene(iCamera);
}

void Renderer2D::setDepthTest(const bool iEnabled) {
	if (!mp_data || mp_data->depthTest == iEnabled)
		return;
	nextBatch();
	mp_data->depthTest = iEnabled;
}

auto Renderer2D::isDepthTestEnabled() -> bool { return mp_data && mp_data->depthTest; }

void Renderer2D::setLighting(const Lighting2D& iLighting) {
	OWL_PROFILE_FUNCTION()

	if (!mp_data)
		return;
	auto& data = *mp_data;
	const size_t count = std::min(iLighting.lights.size(), size_t{g_maxLights2D});
	data.lights.clear();
	data.shadowRows.clear();
	for (size_t index = 0; index < count; ++index) {
		const auto& light = iLighting.lights[index];
		float firstBin = -1.f;
		if (light.castShadows && !iLighting.occluders.empty()) {
			firstBin = static_cast<float>(data.shadowRows.size());
			data.shadowRows.resize(data.shadowRows.size() + g_shadow2DBins);
			buildShadowRow2D(light.position, light.radius, iLighting.occluders,
							 std::span{data.shadowRows}.last(g_shadow2DBins));
		}
		const math::vec3 color = light.color * iLighting.exposureScale;
		data.lights.push_back({.positionRadius = {light.position.x(), light.position.y(), light.height, light.radius},
							   .colorFalloff = {color.x(), color.y(), color.z(), light.falloff},
							   .spot = {light.direction.x(), light.direction.y(), light.cosInner, light.cosOuter},
							   .shadow = {firstBin, light.shadowSoftness, static_cast<float>(g_shadow2DBins), 0.f}});
	}
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	if (!data.lights.empty())
		data.lighting.lights->setData(data.lights.data(),
									  static_cast<uint32_t>(data.lights.size() * sizeof(utils::Light2DGpu)), 0);
	if (!data.shadowRows.empty())
		data.lighting.shadows->setData(data.shadowRows.data(),
									   static_cast<uint32_t>(data.shadowRows.size() * sizeof(float)), 0);
	data.cameraBuffer.flags[2] = iLighting.groundPlane ? 1 : 0;
	data.cameraBuffer.flags[3] = iLighting.inScene3D ? 1 : 0;
	setLightingParameters(data, static_cast<int32_t>(data.lights.size()),
						  math::vec4{iLighting.ambient.x(), iLighting.ambient.y(), iLighting.ambient.z(),
									 std::max(iLighting.exposureScale, 1e-6f)});
	data.cameraUniformBuffer->setData(&data.cameraBuffer, sizeof(utils::InternalData::CameraData), 0);
}

void Renderer2D::clearLighting() {
	if (!mp_data || mp_data->cameraBuffer.ambient.w() == 0.f)
		return;
	setLightingParameters(*mp_data, 0, math::vec4{1.f, 1.f, 1.f, 0.f});
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->cameraUniformBuffer->setData(&mp_data->cameraBuffer, sizeof(utils::InternalData::CameraData), 0);
}

auto utils::getLighting2DState(const Renderer2D& iRenderer) -> const Lighting2DState& {
	static const Lighting2DState off;
	return iRenderer.mp_data ? iRenderer.mp_data->lighting : off;
}

auto Renderer2D::isLightingEnabled() -> bool { return mp_data && mp_data->cameraBuffer.ambient.w() != 0.f; }

auto Renderer2D::getViewProjection() -> math::mat4 {
	return mp_data ? mp_data->cameraBuffer.viewProjection : math::identity<float, 4>();
}

void Renderer2D::endScene() {
	OWL_PROFILE_FUNCTION()

	flush();
	mp_data->scissor.reset();
}

void Renderer2D::setScissor(const Scissor& iScissor) {
	nextBatch();
	mp_data->scissor = iScissor;
}

void Renderer2D::clearScissor() {
	nextBatch();
	mp_data->scissor.reset();
}

void Renderer2D::flush() {
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	float bgTexIndex = 0.0f;
	if (m_renderer.getBackground().hasPending()) {
		if (const auto bgTex = m_renderer.getBackground().getPendingTexture()) {
			bgTexIndex = static_cast<float>(mp_data->textureSlotIndex);
			mp_data->textureSlots[mp_data->textureSlotIndex] = bgTex;
			mp_data->textureSlotIndex++;
		}
	}

	shared<gpu::StorageBuffer> retiredSceneWorlds = mp_data->sceneWorldsDirty ? reserveSceneWorlds() : nullptr;
	gpu::beginRenderPass(m_renderer.getDevice());
	if (mp_data->scissor)
		m_renderer.getDevice().setScissor(mp_data->scissor->position, mp_data->scissor->size,
										  mp_data->scissor->targetHeight);
	retiredSceneWorlds.reset();
	m_renderer.getDevice().bindTextures(std::span{mp_data->textureSlots}.first(mp_data->textureSlotIndex));

	if (mp_data->sceneWorldsDirty) {
		mp_data->sceneWorldsDirty = false;
		if (!mp_data->sceneWorlds.empty() && mp_data->sceneWorldsSsbo != nullptr)
			mp_data->sceneWorldsSsbo->setData(mp_data->sceneWorlds.data(),
											  static_cast<uint32_t>(mp_data->sceneWorlds.size() * sizeof(math::mat4)),
											  0);
	}
	if (!mp_data->transientWorlds.empty()) {
		mp_data->transientWorldsSsbo->setData(
				mp_data->transientWorlds.data(),
				static_cast<uint32_t>(mp_data->transientWorlds.size() * sizeof(math::mat4)), 0);
	}
	mp_data->transientWorldsSsbo->bind(/*iBinding=*/4u);

	const bool hasSceneWorlds = !mp_data->sceneWorlds.empty() && mp_data->sceneWorldsSsbo != nullptr;
	(hasSceneWorlds ? mp_data->sceneWorldsSsbo : mp_data->sceneWorldsFallback)->bind(/*iBinding=*/3u);
	mp_data->lighting.lights->bind(/*iBinding=*/5u);
	mp_data->lighting.shadows->bind(/*iBinding=*/6u);

	m_renderer.getBackground().flushPending(bgTexIndex);

	m_renderer.getTilemap().flushPending();

	drawRuns(*mp_data);
	if (mp_data->scissor)
		m_renderer.getDevice().clearScissor();
}

void Renderer2D::startBatch() {
	utils::resetBatch(mp_data->quad, utils::g_maxQuadsPerBatch);
	utils::resetBatch(mp_data->circle, utils::g_maxCirclesPerBatch);
	utils::resetBatch(mp_data->line, utils::g_maxLinesPerBatch);
	utils::resetBatch(mp_data->text, utils::g_maxTextGlyphsPerBatch);
	utils::resetBatch(mp_data->box, utils::g_maxBoxesPerBatch);
	mp_data->runs.clear();
	mp_data->textureSlotIndex = 1;
	forgetTextureSlots(*mp_data);
	mp_data->transientWorlds.clear();
}

void Renderer2D::setSceneWorlds(const std::span<const math::mat4> iWorlds) {
	if (!mp_data)
		return;
	mp_data->sceneWorlds.assign(iWorlds.begin(), iWorlds.end());
	mp_data->sceneWorldsDirty = true;
}

auto Renderer2D::reserveSceneWorlds() -> shared<gpu::StorageBuffer> {
	const auto count = static_cast<uint32_t>(mp_data->sceneWorlds.size());
	if (count == 0 || (count <= mp_data->sceneWorldsCapacity && mp_data->sceneWorldsSsbo != nullptr))
		return nullptr;
	mp_data->sceneWorldsCapacity = std::bit_ceil(count);
	auto retired = std::move(mp_data->sceneWorldsSsbo);
	mp_data->sceneWorldsSsbo = gpu::StorageBuffer::create(
			m_renderer.getDevice(), mp_data->sceneWorldsCapacity * static_cast<uint32_t>(sizeof(math::mat4)), 3,
			"Renderer2D");
	return retired;
}

void Renderer2D::nextBatch() {
	flush();
	startBatch();
}

void Renderer2D::drawLine(const LineData& iLineData) {
	if (mp_data->line.instances.size() >= utils::g_maxLinesPerBatch || mp_data->runs.size() >= utils::g_maxRunsPerBatch)
		nextBatch();
	mp_data->line.instances.push_back(utils::LineInstance{.point1 = iLineData.point1,
														  ._pad0 = 0.f,
														  .point2 = iLineData.point2,
														  ._pad1 = 0.f,
														  .color = iLineData.color,
														  .entityId = iLineData.entityId,
														  ._pad2 = {0.f, 0.f, 0.f}});
	mp_data->runs.note(utils::RunKind::Line, iLineData.depth);
	mp_data->stats.lineCount++;
}

void Renderer2D::drawRect(const RectData& iRectData) {
	const math::mat4 trans = iRectData.transform();
	std::array<math::vec3, utils::g_quadVertexPositions.size()> corners;
	for (size_t i = 0; i < corners.size(); ++i) corners[i] = math::vec3{trans * utils::g_quadVertexPositions[i]};
	for (size_t i = 0; i < corners.size(); ++i)
		drawLine({.point1 = corners[i],
				  .point2 = corners[(i + 1) % corners.size()],
				  .color = iRectData.color,
				  .entityId = iRectData.entityId,
				  .depth = iRectData.depth});
}

void Renderer2D::drawPolyLine(const PolyLineData& iLineData) {
	if (iLineData.points.size() < 2) {
		OWL_CORE_WARN_ONCE("Renderer2D: The polyline of entity {} has fewer than two points, not drawn.",
						   iLineData.entityId)
		return;
	}
	const math::mat4 trans = iLineData.transform();
	const auto toWorld = [&trans](const math::vec3& iPoint) -> math::vec3 {
		return math::vec3{trans * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f}};
	};
	const math::vec3 first = toWorld(iLineData.points.front());
	math::vec3 previous = first;
	for (size_t i = 1; i < iLineData.points.size(); ++i) {
		const math::vec3 current = toWorld(iLineData.points[i]);
		drawLine({.point1 = previous,
				  .point2 = current,
				  .color = iLineData.color,
				  .entityId = iLineData.entityId,
				  .depth = iLineData.depth});
		previous = current;
	}
	if (iLineData.closed)
		drawLine({.point1 = previous,
				  .point2 = first,
				  .color = iLineData.color,
				  .entityId = iLineData.entityId,
				  .depth = iLineData.depth});
}

void Renderer2D::drawCircle(const CircleData& iCircleData) {
	OWL_PROFILE_FUNCTION()

	if (mp_data->circle.instances.size() >= utils::g_maxCirclesPerBatch ||
		mp_data->runs.size() >= utils::g_maxRunsPerBatch)
		nextBatch();
	const int32_t worldIndex = resolveWorldIndex(*mp_data, iCircleData.worldIndex, iCircleData.transform);
	mp_data->circle.instances.push_back(utils::CircleInstance{.worldIndex = worldIndex,
															  .arcStart = iCircleData.arcStart,
															  .arcSweep = iCircleData.arcSweep,
															  ._pad0 = 0u,
															  .color = iCircleData.color,
															  .thickness = iCircleData.thickness,
															  .fade = iCircleData.fade,
															  .entityId = iCircleData.entityId,
															  ._pad1 = 0u});
	mp_data->runs.note(utils::RunKind::Circle, iCircleData.depth);
	mp_data->stats.quadCount++;
}

void Renderer2D::drawQuad(const Quad2DData& iQuadData) {
	OWL_PROFILE_FUNCTION()

	if (mp_data->quad.instances.size() >= utils::g_maxQuadsPerBatch || mp_data->runs.size() >= utils::g_maxRunsPerBatch)
		nextBatch();
	// A normal-mapped quad takes two slots: both must land in the same batch.
	if (iQuadData.normalMap != nullptr && mp_data->textureSlotIndex + 2 > utils::g_MaxTextureSlots)
		nextBatch();
	const uint32_t textureIndex = iQuadData.texture == nullptr ? 0 : textureSlotOf(*mp_data, iQuadData.texture);
	const int32_t normalIndex =
			iQuadData.normalMap == nullptr ? -1 : static_cast<int32_t>(textureSlotOf(*mp_data, iQuadData.normalMap));
	const uint32_t flags =
			(iQuadData.lit ? utils::g_quadLit : 0u) | (iQuadData.shadowCaster ? utils::g_quadShadowCaster : 0u);
	const int32_t worldIndex = resolveWorldIndex(*mp_data, iQuadData.worldIndex, iQuadData.transform);
	mp_data->quad.instances.push_back(utils::QuadInstance{.worldIndex = worldIndex,
														  .normalIndex = normalIndex,
														  .flags = flags,
														  ._pad0 = 0u,
														  .color = iQuadData.color,
														  .uv = iQuadData.textureCoords,
														  .texIndex = textureIndex,
														  .entityId = iQuadData.entityId,
														  .tilingFactor = iQuadData.tilingFactor});
	mp_data->runs.note(utils::RunKind::Quad, iQuadData.depth);
	mp_data->stats.quadCount++;
}

void Renderer2D::drawString(const StringData& iStringData) { drawStyledString(iStringData, {}); }

void Renderer2D::drawStyledString(const StringData& iStringData, const std::span<const GlyphStyle> iStyles) {
	if (iStringData.font == nullptr) {
		OWL_CORE_ERROR_ONCE("Renderer2D: drawString called without a font.")
		return;
	}

	const auto& font = *iStringData.font;
	const uint32_t textureIndex = textureSlotOf(*mp_data, font.getAtlasTexture());
	const math::mat4 stringMat = iStringData.transform();
	if (iStringData.backgroundColor.a() > 0.f && !iStringData.text.empty())
		drawTextBackground(*mp_data, iStringData, stringMat);
	const auto emitGlyph = [&](const data::fonts::Font::GlyphMetrics& iGlyph, const GlyphStyle* iStyle) -> void {
		const auto& [quad, uv] = iGlyph;
		const float outline =
				iStyle != nullptr && iStyle->bold > 0.f ? iStyle->bold : std::max(iStringData.outlineWidth, 0.f);
		const float slant = iStyle != nullptr ? iStyle->slant : 0.f;
		if (mp_data->text.instances.size() >= utils::g_maxTextGlyphsPerBatch ||
			mp_data->runs.size() >= utils::g_maxRunsPerBatch)
			nextBatch();

		const math::vec2 glyphCenter = (quad.min() + quad.max()) * 0.5f;
		const math::vec2 glyphSize = quad.max() - quad.min() + math::vec2{2.f * outline, 2.f * outline};
		// stringMat * translate(center) * scale(size, 1), expanded: the glyph is an axis-aligned quad of its frame.
		math::mat4 glyphMat = stringMat;
		// A slant shears the glyph about its centre: its top leans right.
		for (size_t row = 0; row < 4; ++row) {
			glyphMat(row, 3) =
					stringMat(row, 0) * glyphCenter.x() + stringMat(row, 1) * glyphCenter.y() + stringMat(row, 3);
			glyphMat(row, 0) = stringMat(row, 0) * glyphSize.x();
			glyphMat(row, 1) = stringMat(row, 1) * glyphSize.y() + stringMat(row, 0) * slant * glyphSize.y();
		}

		// The outline grows the quad and its coordinates by the same fraction: the shader dilates inside that margin.
		const math::vec2 quadSize = quad.max() - quad.min();
		const math::vec2 uvSize = uv.max() - uv.min();
		const math::vec2 uvGrow{quadSize.x() > 0.f ? outline * uvSize.x() / quadSize.x() : 0.f,
								quadSize.y() > 0.f ? outline * uvSize.y() / quadSize.y() : 0.f};
		const math::vec2 uvLow = uv.min() - uvGrow;
		const math::vec2 uvHigh = uv.max() + uvGrow;
		const std::array<math::vec2, 4> glyphUv{math::vec2{uvLow.x(), uvLow.y()}, math::vec2{uvHigh.x(), uvLow.y()},
												math::vec2{uvHigh.x(), uvHigh.y()}, math::vec2{uvLow.x(), uvHigh.y()}};
		const int32_t glyphWorldIndex = allocateTransientWorld(*mp_data, glyphMat);
		const math::vec4 color = iStyle != nullptr ? iStyle->color : iStringData.color;
		const math::vec4 outlineColor =
				iStyle != nullptr && iStyle->bold > 0.f ? iStyle->color : iStringData.outlineColor;
		mp_data->text.instances.push_back(utils::TextInstance{.worldIndex = glyphWorldIndex,
															  ._pad0 = {0u, 0u, 0u},
															  .color = color,
															  .uv = glyphUv,
															  .texIndex = textureIndex,
															  .entityId = iStringData.entityId,
															  .outlineUv = uvGrow,
															  .outlineColor = outlineColor});
		mp_data->runs.note(utils::RunKind::Text, iStringData.depth);
		mp_data->stats.quadCount++;
	};
	size_t index = 0;
	for (const auto& glyph: shapedGlyphs(*mp_data, iStringData)) {
		emitGlyph(glyph, index < iStyles.size() ? &iStyles[index] : nullptr);
		++index;
	}
}

void Renderer2D::drawBox(const BoxData& iBoxData) {
	if (iBoxData.size.x() <= 0.f || iBoxData.size.y() <= 0.f)
		return;
	if (mp_data->box.instances.size() >= utils::g_maxBoxesPerBatch || mp_data->runs.size() >= utils::g_maxRunsPerBatch)
		nextBatch();
	// Room for the world first: binding the texture may start a batch, which empties the transient worlds.
	if (mp_data->transientWorlds.size() >= utils::g_maxShapeTransientsPerBatch)
		nextBatch();
	const uint32_t textureIndex = iBoxData.texture == nullptr ? 0 : textureSlotOf(*mp_data, iBoxData.texture);
	const bool shadow = iBoxData.shadowColor.a() > 0.f;
	const float shadowReach =
			shadow ? std::max(std::abs(iBoxData.shadowOffset.x()), std::abs(iBoxData.shadowOffset.y())) +
							 std::max(iBoxData.shadowBlur, 0.f)
				   : 0.f;
	const float halfSide = std::min(iBoxData.size.x(), iBoxData.size.y()) * 0.5f;
	mp_data->box.instances.push_back(utils::BoxInstance{
			.worldIndex = allocateTransientWorld(*mp_data, iBoxData.transform(), utils::g_maxShapeTransientsPerBatch),
			.texIndex = textureIndex,
			.entityId = iBoxData.entityId,
			.cornerRadius = std::clamp(iBoxData.cornerRadius, 0.f, halfSide),
			.topColor = iBoxData.topColor,
			.bottomColor = iBoxData.bottomColor,
			.borderColor = iBoxData.borderColor,
			.shadowColor = shadow ? iBoxData.shadowColor : math::vec4{0.f, 0.f, 0.f, 0.f},
			.size = iBoxData.size,
			.shadowOffset = iBoxData.shadowOffset,
			.shadowBlur = std::max(iBoxData.shadowBlur, 0.f),
			.borderWidth = std::clamp(iBoxData.borderWidth, 0.f, halfSide),
			.margin = shadowReach + 1.f,
			._pad0 = 0.f,
			.sliceInsets = iBoxData.sliceInsets,
			.sliceUv = iBoxData.sliceUv,
			.uvRect = iBoxData.uvRect});
	mp_data->runs.note(utils::RunKind::Box, iBoxData.depth);
	mp_data->stats.quadCount++;
}

void Renderer2D::resetStats() {
	mp_data->stats.drawCalls = 0;
	mp_data->stats.quadCount = 0;
	mp_data->stats.lineCount = 0;
}

auto Renderer2D::getStats() -> Statistics { return mp_data->stats; }

}// namespace owl::renderer
