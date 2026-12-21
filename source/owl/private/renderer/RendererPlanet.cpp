/**
 * @file RendererPlanet.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/RendererPlanet.h"

#include "renderer/ClipSpace.h"
#include "renderer/MaterialGraph.h"
#include "renderer/PlanetMap.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer3D.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/shaderFileUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace owl::renderer {

inline namespace detail_rendererplanet {

constexpr auto g_rendererKey = "planet";
constexpr uint32_t g_shellRings = 32;
constexpr uint32_t g_shellSegments = 64;
// Scale heights of the Rayleigh and Mie densities, as fractions of the atmosphere thickness.
constexpr double g_rayleighScale = 0.1;
constexpr double g_mieScale = 0.015;

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

struct AtmosphereUbo {
	math::mat4 viewProjection = math::identity<float, 4>();
	// xyz centre of the planet from the eye, w radius of the sea surface (drawn scale).
	math::vec4 center{0.f, 0.f, 0.f, 1.f};
	// x radius of the shell, y Rayleigh scale height, z Mie scale height, w 1 on a linear target.
	math::vec4 shell{1.f, 1.f, 1.f, 0.f};
	// xyz Rayleigh coefficients at the sea surface (per drawn metre), w the Mie one.
	math::vec4 scattering{0.f, 0.f, 0.f, 0.f};
	// xyz unit direction toward the sun.
	math::vec4 toSun{0.f, 1.f, 0.f, 0.f};
	// xyz pre-exposed illuminance of the sun times the intensity of the planet.
	math::vec4 sunColor{1.f, 1.f, 1.f, 0.f};
	// x eye height above the shell, y eye height above the sea surface (drawn scale, from the CPU in double).
	math::vec4 heights{0.f, 0.f, 0.f, 0.f};
	// x entity id, y 1 when the eye is inside the shell.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

struct QueuedAtmosphere {
	AtmosphereUbo ubo;
	double distance = 0.0;
	bool inside = false;
};

struct InternalData {
	// The renderer owning this state, its engine renderer and its device.
	RendererPlanet* owner = nullptr;
	Renderer* renderer = nullptr;
	gpu::RenderDevice* device = nullptr;
	shared<gpu::UniformBuffer> uniforms;
	// Front faces of the shell (an eye outside), then its back faces (an eye inside).
	std::array<shared<gpu::DrawData>, 2> shells;
	uint32_t indexCount = 0;
	// The terrain surface block compiled into the mesh shader, read on the first layered planet.
	MaterialProgram terrainProgram;
	bool terrainProgramRead = false;
};

struct FrameData {
	math::mat4 relativeViewProjection = math::identity<float, 4>();
	PlanetSun sun;
	std::vector<QueuedAtmosphere> atmospheres;
	RendererPlanet::Stats stats;
	bool open = false;
};


// The columns of the model are the planet axes at the drawn scale.
static auto modelOf(const math::vec3d& iTranslation, const double iScale, const PlanetDrawParams& iParams)
		-> math::mat4 {
	math::mat4 model = math::identity<float, 4>();
	const std::array<const math::vec3d*, 3> axes{&iParams.axisX, &iParams.axisY, &iParams.axisZ};
	for (uint8_t column = 0; column < 3; ++column)
		for (uint8_t row = 0; row < 3; ++row) model(row, column) = static_cast<float>((*axes[column])[row] * iScale);
	model(0, 3) = static_cast<float>(iTranslation.x());
	model(1, 3) = static_cast<float>(iTranslation.y());
	model(2, 3) = static_cast<float>(iTranslation.z());
	return model;
}

static auto makeShell(std::vector<uint32_t>& oIndices) -> std::vector<math::vec3> {
	std::vector<math::vec3> vertices;
	vertices.reserve(static_cast<size_t>(g_shellRings + 1) * (g_shellSegments + 1));
	for (uint32_t ring = 0; ring <= g_shellRings; ++ring) {
		const double theta = std::numbers::pi * static_cast<double>(ring) / g_shellRings;
		for (uint32_t segment = 0; segment <= g_shellSegments; ++segment) {
			const double phi = 2.0 * std::numbers::pi * static_cast<double>(segment) / g_shellSegments;
			vertices.emplace_back(static_cast<float>(std::sin(theta) * std::cos(phi)),
								  static_cast<float>(std::cos(theta)),
								  static_cast<float>(-std::sin(theta) * std::sin(phi)));
		}
	}
	// Counter-clockwise seen from outside.
	for (uint32_t ring = 0; ring < g_shellRings; ++ring) {
		for (uint32_t segment = 0; segment < g_shellSegments; ++segment) {
			const uint32_t a = ring * (g_shellSegments + 1) + segment;
			const uint32_t b = a + g_shellSegments + 1;
			oIndices.insert(oIndices.end(), {a, b, a + 1, a + 1, b, b + 1});
		}
	}
	return vertices;
}

static auto readTerrainProgram(InternalData& ioData) -> const MaterialProgram* {
	if (!ioData.terrainProgramRead) {
		ioData.terrainProgramRead = true;
		if (const auto file = Renderer::TextureLibrary::find("shaders/planet/planet_terrain.slangh"); file.has_value())
			ioData.terrainProgram = makePlanetTerrainProgram(utils::readShaderSource(*file));
		else
			OWL_CORE_WARN("RendererPlanet: The terrain shader block is not found, the colour ramp draws instead.")
	}
	return ioData.terrainProgram.code.empty() ? nullptr : &ioData.terrainProgram;
}

static void queueAtmosphere(FrameData& ioFrame, const float iExposure, const PlanetDrawParams& iParams) {
	const auto& settings = *iParams.settings;
	if (!settings.atmosphere || settings.atmosphereHeight <= 0.f)
		return;
	auto& data = ioFrame;
	const double scale = iParams.placement.scale;
	const math::vec3d& center = iParams.placement.center;
	const double radius = settings.radius * scale;
	const auto height = static_cast<double>(settings.atmosphereHeight);
	const double shell = (settings.radius + height) * scale;
	const double distance = center.norm();
	const double rayleighHeight = height * g_rayleighScale;
	const double mieHeight = height * g_mieScale;
	const auto coefficient = [scale](const double iDepth, const double iHeight) -> float {
		return static_cast<float>(iDepth / iHeight / scale);
	};
	const float exposure = iExposure * settings.scatteringIntensity;
	QueuedAtmosphere queued;
	queued.distance = distance;
	queued.inside = distance < shell;
	auto& ubo = queued.ubo;
	ubo.viewProjection = data.relativeViewProjection;
	ubo.center = {static_cast<float>(center.x()), static_cast<float>(center.y()), static_cast<float>(center.z()),
				  static_cast<float>(radius)};
	ubo.shell = {static_cast<float>(shell), static_cast<float>(rayleighHeight * scale),
				 static_cast<float>(mieHeight * scale), gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f};
	ubo.scattering = {coefficient(static_cast<double>(settings.rayleighDepth.x()), rayleighHeight),
					  coefficient(static_cast<double>(settings.rayleighDepth.y()), rayleighHeight),
					  coefficient(static_cast<double>(settings.rayleighDepth.z()), rayleighHeight),
					  coefficient(static_cast<double>(settings.mieDepth), mieHeight)};
	ubo.toSun = {data.sun.toSun.x(), data.sun.toSun.y(), data.sun.toSun.z(), 0.f};
	const math::vec3 color = data.sun.illuminance * exposure;
	ubo.sunColor = {color.x(), color.y(), color.z(), 0.f};
	ubo.heights = {static_cast<float>(distance - shell), static_cast<float>(distance - radius), 0.f, 0.f};
	ubo.ids = {iParams.entityId, queued.inside ? 1 : 0, 0, 0};
	data.atmospheres.push_back(queued);
}

}// namespace detail_rendererplanet

auto makePlanetTerrainProgram(std::string iCode) -> MaterialProgram {
	MaterialProgram program;
	uint64_t hash = 14695981039346656037ull;
	for (const char character: iCode) hash = (hash ^ static_cast<uint8_t>(character)) * 1099511628211ull;
	program.key = std::format("{:016x}", hash);
	program.code = std::move(iCode);
	return program;
}

struct RendererPlanet::Data : InternalData {};

struct RendererPlanet::Frame : FrameData {};

RendererPlanet::RendererPlanet(Renderer& ioRenderer) : m_renderer{ioRenderer}, mp_frame{mkUniq<Frame>()} {}

RendererPlanet::~RendererPlanet() = default;

auto RendererPlanet::bakeMap(const PlanetSurface& iSurface, const PlanetMapType iType, const uint32_t iResolution)
		-> shared<gpu::Texture2D> {
	OWL_PROFILE_FUNCTION()

	const auto image = bakePlanetMap(iSurface, iType, iResolution);
	auto texture = gpu::Texture2D::create(
			m_renderer.getDevice(),
			gpu::Texture2D::Specification{.size = image.size, .format = gpu::ImageFormat::Rgba8});
	if (!texture)
		return nullptr;
	// The textures take the bottom row first.
	std::vector<uint8_t> flipped(image.pixels.size());
	const size_t rowBytes = size_t{image.size.x()} * 4;
	for (size_t row = 0; row < image.size.y(); ++row)
		std::copy_n(image.pixels.begin() + static_cast<std::ptrdiff_t>(row * rowBytes), rowBytes,
					flipped.begin() + static_cast<std::ptrdiff_t>((image.size.y() - 1 - row) * rowBytes));
	texture->setData(flipped.data(), static_cast<uint32_t>(flipped.size()));
	return texture;
}

auto RendererPlanet::bakeMap(const PlanetTerrain& iTerrain, const PlanetMapType iType, const uint32_t iResolution)
		-> shared<gpu::Texture2D> {
	const auto& surface = iTerrain.getSurface();
	if (!surface) {
		OWL_CORE_WARN("RendererPlanet: Cannot bake a map of a terrain without a surface.")
		return nullptr;
	}
	return bakeMap(*surface, iType, iResolution);
}

void RendererPlanet::init() {
	OWL_PROFILE_FUNCTION()

	if (mp_data)
		shutdown();
	if (m_renderer.getDevice().getApi() == gpu::RenderAPI::Type::Null)
		return;
	mp_data = mkUniq<Data>();
	mp_data->owner = this;
	mp_data->renderer = &m_renderer;
	mp_data->device = &m_renderer.getDevice();
	const std::array<gpu::BindingDecl, 1> bindings{gpu::BindingDecl{.binding = 0,
																	.type = gpu::BindingType::UniformBuffer,
																	.count = 1,
																	.stages = gpu::ShaderStage::VertexFragment}};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->uniforms = gpu::UniformBuffer::create(m_renderer.getDevice(), static_cast<uint32_t>(sizeof(AtmosphereUbo)),
												   0, g_rendererKey);
	std::vector<uint32_t> indices;
	const auto vertices = makeShell(indices);
	mp_data->indexCount = static_cast<uint32_t>(indices.size());
	for (const auto& [slot, cull]:
		 {std::pair{size_t{0}, gpu::CullMode::Back}, std::pair{size_t{1}, gpu::CullMode::Front}}) {
		auto draw = gpu::DrawData::create(m_renderer.getDevice());
		auto copy = indices;
		draw->init({{"a_Position", gpu::ShaderDataType::Float3}}, g_rendererKey, copy, "planet_atmosphere",
				   {.cullMode = cull, .blendMode = gpu::BlendMode::Alpha, .depthTest = true, .depthWrite = false});
		draw->setVertexData(vertices.data(), static_cast<uint32_t>(vertices.size() * sizeof(math::vec3)));
		mp_data->shells[slot] = draw;
	}
}

void RendererPlanet::shutdown() {
	(*mp_frame).atmospheres.clear();
	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
}

auto RendererPlanet::isReady() -> bool { return mp_data != nullptr; }

void RendererPlanet::beginScene(const Camera& iCamera) {
	auto& data = (*mp_frame);
	data.relativeViewProjection = toDeviceClipSpace(m_renderer.getDevice(), iCamera,
													iCamera.getProjection() * cameraRelativeView(iCamera.getView()));
	data.atmospheres.clear();
	data.open = true;
}

void RendererPlanet::setSun(const PlanetSun& iSun) {
	auto& sun = (*mp_frame).sun;
	sun = iSun;
	if (const float length = sun.toSun.norm(); length > 0.f)
		sun.toSun = sun.toSun * (1.f / length);
	else
		sun.toSun = {0.f, 1.f, 0.f};
}

auto RendererPlanet::getSun() -> const PlanetSun& { return (*mp_frame).sun; }

void RendererPlanet::drawPlanet(const PlanetTerrain& iTerrain, const PlanetDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	auto& data = (*mp_frame);
	if (!data.open || iParams.settings == nullptr)
		return;
	++data.stats.planets;
	if (iParams.placement.scaledSpace)
		++data.stats.scaled;
	const double scale = iParams.placement.scale;
	const math::vec3d origin = iParams.eye + iParams.placement.center;
	const auto& ramp = iTerrain.getColorRamp();
	const auto& white = m_renderer.get3D().getWhiteTexture();
	std::array<shared<gpu::Texture2D>, g_planetLayerCount + 1> textures{ramp ? ramp : white};
	const MaterialProgram* program = nullptr;
	if (iParams.settings->layered && iTerrain.getLayerTable() && mp_data) {
		program = readTerrainProgram(*mp_data);
		for (size_t layer = 0; layer < g_planetLayerCount; ++layer)
			textures[layer] = iParams.layerTextures[layer] ? iParams.layerTextures[layer] : white;
		textures[g_planetLayerCount] = iTerrain.getLayerTable();
	}
	const auto textureSpan =
			std::span<const shared<gpu::Texture2D>>{textures}.first(program != nullptr ? textures.size() : 1);
	std::array<math::vec4, 8> values{};
	for (size_t axis = 0; axis < 3; ++axis) {
		const std::array<const math::vec3d*, 3> axes{&iParams.axisX, &iParams.axisY, &iParams.axisZ};
		const math::vec3d& direction = *axes[axis];
		values[1 + axis] = {static_cast<float>(direction.x()), static_cast<float>(direction.y()),
							static_cast<float>(direction.z()), 0.f};
	}
	for (const auto& chunk: iTerrain.getDrawList()) {
		++data.stats.chunks;
		if (!chunk.mesh || !m_renderer.get3D().isReady())
			continue;
		const math::vec3d turned =
				iParams.axisX * chunk.center.x() + iParams.axisY * chunk.center.y() + iParams.axisZ * chunk.center.z();
		const math::vec3d position = origin + turned * scale;
		MeshDrawParams params{.tint = {1.f, 1.f, 1.f, 1.f}, .entityId = iParams.entityId};
		if (program != nullptr) {
			const math::vec3d fromEye = iParams.placement.center + turned * scale;
			values[0] = {static_cast<float>(fromEye.x()), static_cast<float>(fromEye.y()),
						 static_cast<float>(fromEye.z()), static_cast<float>(1.0 / scale)};
			values[4] = {static_cast<float>(chunk.center.x()), static_cast<float>(chunk.center.y()),
						 static_cast<float>(chunk.center.z()), 0.f};
			const auto wrapped = [](const double iValue) -> float {
				return static_cast<float>(std::fmod(iValue, static_cast<double>(g_planetTexturePeriod)));
			};
			values[5] = {wrapped(chunk.center.x()), wrapped(chunk.center.y()), wrapped(chunk.center.z()), 0.f};
			params.program = program;
			params.programValues = values;
		}
		m_renderer.get3D().drawMesh(chunk.mesh, modelOf(position, scale, iParams), textureSpan, params);
	}
	queueAtmosphere(*mp_frame, m_renderer.get3D().getExposure(), iParams);
}

void RendererPlanet::endScene() {
	OWL_PROFILE_FUNCTION()

	auto& data = (*mp_frame);
	if (!data.open)
		return;
	data.open = false;
	if (!mp_data || data.atmospheres.empty()) {
		data.stats.atmospheres += static_cast<uint32_t>(data.atmospheres.size());
		data.atmospheres.clear();
		return;
	}
	std::ranges::sort(data.atmospheres, [](const QueuedAtmosphere& iA, const QueuedAtmosphere& iB) -> bool {
		return iA.distance > iB.distance;
	});
	for (const auto& queued: data.atmospheres) {
		const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
		mp_data->uniforms->setData(&queued.ubo, static_cast<uint32_t>(sizeof(AtmosphereUbo)), 0);
		mp_data->uniforms->bind();
		gpu::beginRenderPass(m_renderer.getDevice());
		m_renderer.getDevice().drawData(mp_data->shells[queued.inside ? 1 : 0], mp_data->indexCount);
		++data.stats.atmospheres;
	}
	data.atmospheres.clear();
}

auto RendererPlanet::getStats() -> Stats { return (*mp_frame).stats; }

void RendererPlanet::resetStats() { (*mp_frame).stats = {}; }

}// namespace owl::renderer
