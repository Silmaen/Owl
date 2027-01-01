/**
 * @file RendererPlanet.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/RendererPlanet.h"

#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "renderer/ClipSpace.h"
#include "renderer/MaterialGraph.h"
#include "renderer/PlanetMap.h"
#include "renderer/PlanetRelief.h"
#include "renderer/QualitySettings.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer3D.h"
#include "renderer/gpu/DrawData.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/gpu/RenderPass.h"
#include "renderer/gpu/RendererDescriptors.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/gpu/UniformBuffer.h"
#include "renderer/utils/FullScreenPass.h"
#if OWL_WITH_RENDER
#include "renderer/utils/shaderFileUtils.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <numbers>
#include <numeric>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::renderer {

inline namespace detail_rendererplanet {

constexpr auto g_rendererKey = "planet";
// Descriptor block of the cloud march and composite (two textures each); their shaders sit in the planet folder.
constexpr auto g_cloudKey = "planet_clouds";
constexpr uint32_t g_shellRings = 32;
constexpr uint32_t g_shellSegments = 64;

static auto blockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_rendererKey);
	return sId;
}

static auto cloudBlockId() -> gpu::RendererId {
	static const gpu::RendererId sId = gpu::RendererDescriptors::getId(g_cloudKey);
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
	// x entity id, y 1 when the eye is inside the shell, z 1 when the ground draws its own air (continuous atmosphere).
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
	// xyz unit direction toward the second sun.
	math::vec4 toSun2{0.f, 1.f, 0.f, 0.f};
	// xyz pre-exposed illuminance of the second sun times the intensity of the planet, 0 without one.
	math::vec4 sunColor2{0.f, 0.f, 0.f, 0.f};
};

struct ShellUbo {
	math::mat4 viewProjection = math::identity<float, 4>();
	// Shell space to eye-relative space, scale and turn included.
	math::mat4 model = math::identity<float, 4>();
	// rgb tint (sRGB as authored), a opacity.
	math::vec4 color{1.f, 1.f, 1.f, 1.f};
	// xyz unit direction toward the sun.
	math::vec4 toSun{0.f, 1.f, 0.f, 0.f};
	// xyz pre-exposed illuminance of the sun times the intensity of the planet.
	math::vec4 sunColor{1.f, 1.f, 1.f, 0.f};
	// x 1 for a ring, y inner / outer radius of a ring, z 1 on a linear target, w 1 when textured.
	math::vec4 shape{0.f, 0.f, 0.f, 0.f};
	// x entity id.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
	// xyz unit direction toward the second sun.
	math::vec4 toSun2{0.f, 1.f, 0.f, 0.f};
	// xyz pre-exposed illuminance of the second sun times the intensity of the planet, 0 without one.
	math::vec4 sunColor2{0.f, 0.f, 0.f, 0.f};
	// A ring: x 1 when shadowed by the planet, y planet radius / outer radius, z thickness / outer radius.
	math::vec4 ring{0.f, 0.f, 0.f, 0.f};
};

struct CloudUbo {
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	// xyz centre of the planet from the eye, w radius of the sea surface (drawn scale).
	math::vec4 center{0.f, 0.f, 0.f, 1.f};
	// x radius of the base, y radius of the top, z extinction per drawn metre, w march steps.
	math::vec4 layer{1.f, 2.f, 0.01f, 32.f};
	// x coverage, y type, z size of the noise, w anisotropy.
	math::vec4 shape{0.5f, 0.5f, 1.f, 0.3f};
	// rgb tint (sRGB as authored), w 1 on a linear target.
	math::vec4 albedo{1.f, 1.f, 1.f, 0.f};
	// rgb pre-exposed sun, w 1 when a weather map is bound.
	math::vec4 sun{1.f, 1.f, 1.f, 0.f};
	// xyz direction the sun light travels.
	math::vec4 sunTravel{0.f, -1.f, 0.f, 0.f};
	// rgb ambient, w distance over which the haze takes the colour.
	math::vec4 ambient{0.f, 0.f, 0.f, 1.f};
	// xy frame size in pixels.
	math::vec4 frame{1.f, 1.f, 0.f, 0.f};
	// xyz planet axes turned by the rotation of the layer; the first w is the opacity.
	math::vec4 axisX{1.f, 0.f, 0.f, 1.f};
	math::vec4 axisY{0.f, 1.f, 0.f, 0.f};
	math::vec4 axisZ{0.f, 0.f, 1.f, 0.f};
	// x entity id, y 1 into the cloud target (stopped by the scene depth, premultiplied colour).
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

struct CompositeUbo {
	math::mat4 inverseViewProjection = math::identity<float, 4>();
	// xy size of the target drawn into, zw size of the cloud target.
	math::vec4 frame{1.f, 1.f, 1.f, 1.f};
	// x entity id.
	std::array<int32_t, 4> ids{-1, 0, 0, 0};
};

struct QueuedShell {
	ShellUbo ubo;
	CloudUbo cloud;
	shared<gpu::Texture2D> texture;
	double distance = 0.0;
	// Draw to use: 0 sphere seen from outside, 1 sphere seen from inside, 2 ring, 3 volumetric layer.
	size_t draw = 0;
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
	// Clouds seen from outside, from inside, and the ring.
	std::array<shared<gpu::DrawData>, 3> shellDraws;
	std::array<uint32_t, 3> shellIndexCounts{};
	// The frame-covering draws of the volumetric clouds: marched in place, marched into the cloud target, filtered up.
	shared<gpu::UniformBuffer> cloudUniforms;
	shared<gpu::DrawData> cloudDraw;
	shared<gpu::DrawData> cloudMarchDraw;
	shared<gpu::DrawData> cloudCompositeDraw;
	// The terrain surface block compiled into the mesh shader, read on the first layered planet.
	MaterialProgram terrainProgram;
	bool terrainProgramRead = false;
	// The colour-ramp surface block, read on the first planet drawn with geomorphing, aerial perspective, night lights or an ocean.
	MaterialProgram rampProgram;
	bool rampProgramRead = false;
	// The instances of the sea patches drawn last, and the list of all of them in order.
	shared<gpu::StorageBuffer> seaPatches;
	shared<gpu::StorageBuffer> seaPatchOrder;
	uint32_t seaPatchCapacity = 0;
};

// A liquid surface kept for `drawLiquids`.
struct QueuedLiquid {
	Renderer3D::MeshHandle mesh;
	math::mat4 model;
	MeshDrawParams params;
	std::array<math::vec4, g_materialBlockValueCount> values{};
	std::array<shared<gpu::Texture2D>, 6> textures;
	size_t textureCount = 0;
	// Sea patches: their range in `FrameData::deferredPatches`; none for the mesh of a chunk.
	uint32_t firstPatch = 0;
	uint32_t patchCount = 0;
};

// The maps requested by name; the termination of a bake finds it gone when the renderer is.
struct MapRequests {
	struct Request {
		uint64_t serial = 0;
		bool ready = false;
		shared<gpu::Texture2D> texture;
	};
	std::unordered_map<std::string, Request> byName;
	uint64_t lastSerial = 0;
};

// Write a picture into a texture: the textures take the bottom row first.
static void uploadMap(gpu::Texture2D& ioTexture, const PlanetMapImage& iImage) {
	std::vector<uint8_t> flipped(iImage.pixels.size());
	const size_t rowBytes = size_t{iImage.size.x()} * 4;
	for (size_t row = 0; row < iImage.size.y(); ++row)
		std::copy_n(iImage.pixels.begin() + static_cast<std::ptrdiff_t>(row * rowBytes), rowBytes,
					flipped.begin() + static_cast<std::ptrdiff_t>((iImage.size.y() - 1 - row) * rowBytes));
	ioTexture.setData(flipped.data(), static_cast<uint32_t>(flipped.size()));
}

struct FrameData {
	shared<MapRequests> maps = mkShared<MapRequests>();
	math::mat4 relativeViewProjection = math::identity<float, 4>();
	PlanetSun sun;
	// The second sun of the planet drawn (a binary star), black without one.
	PlanetSun secondSun{.toSun = {0.f, 1.f, 0.f}, .illuminance = {0.f, 0.f, 0.f}};
	std::vector<QueuedAtmosphere> atmospheres;
	std::vector<QueuedShell> shells;
	RendererPlanet::Stats stats;
	bool open = false;
	// The volumetric layers kept from a depth pass for `drawClouds`, and the cloud target `endScene` filters up.
	bool capture = false;
	std::vector<QueuedShell> captured;
	shared<gpu::Texture2D> compositeClouds;
	shared<gpu::Texture2D> compositeDepth;
	// Whether `drawPlanet` keeps the near liquid surfaces for `drawLiquids`, and those kept.
	bool deferLiquids = false;
	bool hideLiquids = false;
	std::vector<QueuedLiquid> liquids;
	// The sea patches of the planet being drawn, and those of the liquids kept.
	std::vector<MeshInstance> seaPatches;
	std::vector<MeshInstance> deferredPatches;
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

// A flat annulus: for each of the segments, an inner vertex (y 0) and an outer one (y 1) on the unit circle of the XZ plane.
static auto makeRing(std::vector<uint32_t>& oIndices) -> std::vector<math::vec3> {
	std::vector<math::vec3> vertices;
	vertices.reserve(size_t{2} * (g_shellSegments + 1));
	for (uint32_t segment = 0; segment <= g_shellSegments; ++segment) {
		const double phi = 2.0 * std::numbers::pi * static_cast<double>(segment) / g_shellSegments;
		const auto x = static_cast<float>(std::cos(phi));
		const auto z = static_cast<float>(-std::sin(phi));
		vertices.emplace_back(x, 0.f, z);
		vertices.emplace_back(x, 1.f, z);
	}
	for (uint32_t segment = 0; segment < g_shellSegments; ++segment) {
		const uint32_t a = 2 * segment;
		oIndices.insert(oIndices.end(), {a, a + 1, a + 2, a + 2, a + 1, a + 3});
	}
	return vertices;
}

// The planet axes turned about its Y axis by an angle, in degrees.
static auto turnedParams(const PlanetDrawParams& iParams, const double iDegrees) -> PlanetDrawParams {
	PlanetDrawParams turned = iParams;
	const double angle = iDegrees * std::numbers::pi / 180.0;
	const double cosine = std::cos(angle);
	const double sine = std::sin(angle);
	turned.axisX = iParams.axisX * cosine - iParams.axisZ * sine;
	turned.axisZ = iParams.axisX * sine + iParams.axisZ * cosine;
	return turned;
}

// A volumetric cloud layer: the frame-covering ray march around the planet, at the drawn scale.
static void queueClouds(const FrameData& iFrame, const float iExposure, const PlanetDrawParams& iParams,
						const PlanetShell& iShell, const PlanetDrawParams& iTurned, QueuedShell& ioQueued) {
	const auto& settings = *iParams.settings;
	const double scale = iParams.placement.scale;
	ioQueued.draw = 3;
	auto& cloud = ioQueued.cloud;
	const auto* const bound = gpu::Framebuffer::getBound();
	const math::vec2ui size = bound != nullptr ? bound->getSpecification().size : iParams.frameSize;
	cloud.inverseViewProjection = inverse(iFrame.relativeViewProjection);
	const auto& centre = iParams.placement.center;
	const double base = (settings.radius + static_cast<double>(iShell.height)) * scale;
	cloud.center = {static_cast<float>(centre.x()), static_cast<float>(centre.y()), static_cast<float>(centre.z()),
					static_cast<float>(settings.radius * scale)};
	cloud.layer = {static_cast<float>(base), static_cast<float>(base + static_cast<double>(iShell.thickness) * scale),
				   static_cast<float>(static_cast<double>(iShell.extinction) / scale),
				   static_cast<float>(std::clamp(iParams.cloudSteps, 4u, 512u))};
	cloud.shape = {iShell.coverage, iShell.cloudType,
				   static_cast<float>(static_cast<double>(iShell.noiseScale) * scale), 0.3f};
	cloud.albedo = {iShell.color.x(), iShell.color.y(), iShell.color.z(),
					gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f};
	const math::vec3 sunColor = iFrame.sun.illuminance * (iExposure * settings.scatteringIntensity);
	cloud.sun = {sunColor.x(), sunColor.y(), sunColor.z(), ioQueued.texture ? 1.f : 0.f};
	cloud.sunTravel = {-iFrame.sun.toSun.x(), -iFrame.sun.toSun.y(), -iFrame.sun.toSun.z(), 0.f};
	cloud.ambient = {0.f, 0.f, 0.f, static_cast<float>(static_cast<double>(settings.atmosphereHeight) * scale * 4.0)};
	cloud.frame = {static_cast<float>(size.x()), static_cast<float>(size.y()), 0.f, 0.f};
	cloud.axisX = {static_cast<float>(iTurned.axisX.x()), static_cast<float>(iTurned.axisX.y()),
				   static_cast<float>(iTurned.axisX.z()), iShell.opacity};
	cloud.axisY = {static_cast<float>(iTurned.axisY.x()), static_cast<float>(iTurned.axisY.y()),
				   static_cast<float>(iTurned.axisY.z()), 0.f};
	cloud.axisZ = {static_cast<float>(iTurned.axisZ.x()), static_cast<float>(iTurned.axisZ.y()),
				   static_cast<float>(iTurned.axisZ.z()), 0.f};
	cloud.ids = {iParams.entityId, 0, 0, 0};
}

// Queues the shells of a planet into `ioShells`; with `iCloudsOnly`, its marched cloud layers alone.
static void queueShells(FrameData& ioFrame, const float iExposure, const PlanetDrawParams& iParams,
						std::vector<QueuedShell>& ioShells, const bool iCloudsOnly) {
	const auto& settings = *iParams.settings;
	const double scale = iParams.placement.scale;
	const double distance = iParams.placement.center.norm();
	for (size_t index = 0; index < settings.shells.size() && index < g_planetMaxShells; ++index) {
		const auto& shell = settings.shells[index];
		if (shell.opacity <= 0.f)
			continue;
		const bool ring = shell.kind == PlanetShellKind::Ring;
		const bool marched = isCloudLayerMarched(settings, shell, iParams.placement);
		if (iCloudsOnly && !marched)
			continue;
		const double radius = ring ? settings.radius * static_cast<double>(shell.outerRadius)
								   : settings.radius + static_cast<double>(shell.height);
		const double spin = static_cast<double>(shell.spin) + static_cast<double>(iParams.shellWindSpin[index]);
		const auto turned = turnedParams(iParams, static_cast<double>(shell.rotation) + spin * iParams.time);
		QueuedShell queued;
		queued.distance = distance;
		queued.texture = iParams.shellTextures[index];
		if (marched) {
			queueClouds(ioFrame, iExposure, iParams, shell, turned, queued);
			ioShells.push_back(std::move(queued));
			continue;
		}
		if (ring)
			queued.draw = 2;
		else
			queued.draw = distance < radius * scale ? 1 : 0;
		queued.texture = iParams.shellTextures[index];
		auto& ubo = queued.ubo;
		ubo.viewProjection = ioFrame.relativeViewProjection;
		ubo.model = modelOf(iParams.placement.center, radius * scale, turned);
		ubo.color = {shell.color.x(), shell.color.y(), shell.color.z(), shell.opacity};
		ubo.toSun = {ioFrame.sun.toSun.x(), ioFrame.sun.toSun.y(), ioFrame.sun.toSun.z(), 0.f};
		const math::vec3 sunColor = ioFrame.sun.illuminance * (iExposure * settings.scatteringIntensity);
		ubo.sunColor = {sunColor.x(), sunColor.y(), sunColor.z(), 0.f};
		ubo.toSun2 = {ioFrame.secondSun.toSun.x(), ioFrame.secondSun.toSun.y(), ioFrame.secondSun.toSun.z(), 0.f};
		const math::vec3 secondColor = ioFrame.secondSun.illuminance * (iExposure * settings.scatteringIntensity);
		ubo.sunColor2 = {secondColor.x(), secondColor.y(), secondColor.z(), 0.f};
		ubo.shape = {ring ? 1.f : 0.f, shell.innerRadius / std::max(shell.outerRadius, 1e-3f),
					 gpu::Framebuffer::isLinearTargetBound() ? 1.f : 0.f, queued.texture ? 1.f : 0.f};
		ubo.ids = {iParams.entityId, 0, 0, 0};
		if (ring)
			ubo.ring = {shell.receivePlanetShadow ? 1.f : 0.f, 1.f / std::max(shell.outerRadius, 1.f),
						shell.ringThickness / static_cast<float>(radius), 0.f};
		ioShells.push_back(std::move(queued));
	}
}

static auto readProgram([[maybe_unused]] MaterialProgram& ioProgram, [[maybe_unused]] bool& ioRead,
						[[maybe_unused]] const std::string_view iFile) -> const MaterialProgram* {
#if OWL_WITH_RENDER
	if (!ioRead) {
		ioRead = true;
		if (const auto file = Renderer::TextureLibrary::find(std::string{iFile}); file.has_value())
			ioProgram = makePlanetTerrainProgram(utils::readShaderSource(*file));
		else
			OWL_CORE_WARN("RendererPlanet: The shader block {} is not found, the default surface draws instead.", iFile)
	}
	return ioProgram.code.empty() ? nullptr : &ioProgram;
#else
	return nullptr;
#endif
}

static auto readTerrainProgram(InternalData& ioData) -> const MaterialProgram* {
	return readProgram(ioData.terrainProgram, ioData.terrainProgramRead, "shaders/planet/planet_terrain.slangh");
}

static auto readRampProgram(InternalData& ioData) -> const MaterialProgram* {
	return readProgram(ioData.rampProgram, ioData.rampProgramRead, "shaders/planet/planet_ramp.slangh");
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
	const double rayleighHeight = height * g_planetRayleighScale;
	const double mieHeight = height * g_planetMieScale;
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
	ubo.toSun2 = {data.secondSun.toSun.x(), data.secondSun.toSun.y(), data.secondSun.toSun.z(), 0.f};
	const math::vec3 secondColor = data.secondSun.illuminance * exposure;
	ubo.sunColor2 = {secondColor.x(), secondColor.y(), secondColor.z(), 0.f};
	ubo.heights = {static_cast<float>(distance - shell), static_cast<float>(distance - radius), 0.f, 0.f};
	ubo.ids = {iParams.entityId, queued.inside ? 1 : 0, settings.atmosphereContinuous ? 1 : 0, 0};
	data.atmospheres.push_back(queued);
}

}// namespace detail_rendererplanet

auto isCloudLayerMarched(const PlanetSettings& iSettings, const PlanetShell& iShell, const PlanetPlacement& iPlacement)
		-> bool {
	if (iShell.kind == PlanetShellKind::Ring || !iShell.volumetric || iShell.opacity <= 0.f)
		return false;
	const double top = iSettings.radius + static_cast<double>(iShell.height + iShell.thickness);
	return iPlacement.center.norm() / iPlacement.scale - top < static_cast<double>(iShell.volumetricRange);
}

auto makePlanetTerrainProgram(std::string iCode) -> MaterialProgram {
	MaterialProgram program;
	uint64_t hash = 14695981039346656037ull;
	for (const char character: iCode) hash = (hash ^ static_cast<uint8_t>(character)) * 1099511628211ull;
	program.key = std::format("{:016x}", hash);
	program.code = std::move(iCode);
	return program;
}

// Eye distances over which a chunk vertex moves to its parent surface, reached before the merge at ~2 lodFactor sizes.
static auto morphDistances(const PlanetSettings& iSettings, const float iLodFactor, const PlanetChunkKey& iKey,
						   const PlanetPlacement& iPlacement) -> std::pair<float, float> {
	if (iSettings.geomorphRange <= 0.f || iKey.level == 0 || iPlacement.scaledSpace)
		return {0.f, 0.f};
	const auto size = static_cast<float>(getChunkSize(iKey, iSettings.radius));
	const float end = 1.4f * iLodFactor * size;
	return {end * (1.f - 0.6f * std::clamp(iSettings.geomorphRange, 0.f, 1.f)), end};
}

// Whether the chunks of a terrain carry liquid surfaces.
static auto hasLiquids(const PlanetTerrain& iTerrain) -> bool {
	return iTerrain.getSurface() && iTerrain.getSurface()->hasLiquidMeshes();
}

// Slots (shader slot - 1): albedo, normal, layer rules, relief, sea and air, night lights or overlay; 7 on: environment.
constexpr size_t g_rulesSlot = 2;
constexpr size_t g_reliefSlot = 3;
constexpr size_t g_tableSlot = 4;
constexpr size_t g_nightSlot = 5;

// The textures of a planet draw and how many the program reads.
struct PlanetTextures {
	std::array<shared<gpu::Texture2D>, g_nightSlot + 1> slots{};
	size_t count = 1;
};

// Overlay for the shader: 0 none, opacity for Mix, 2 + it Multiply, minus exposed luminance Emit, 4 + it EmitNight.
static auto overlayValue(const PlanetSettings& iSettings, const bool iOverlay, const float iExposure) -> float {
	if (!iOverlay)
		return 0.f;
	switch (iSettings.overlayBlend) {
		case PlanetOverlayBlend::Mix:
			return std::clamp(iSettings.overlayOpacity, 0.f, 1.f);
		case PlanetOverlayBlend::Multiply:
			return 2.f + std::clamp(iSettings.overlayOpacity, 0.f, 1.f);
		case PlanetOverlayBlend::Emit:
			return -std::max(iSettings.overlayEmission * iExposure, 1e-6f);
		case PlanetOverlayBlend::EmitNight:
			return 4.f + std::max(iSettings.overlayEmission * iExposure, 1e-6f);
	}
	return 0.f;
}

// Picks the terrain program of a planet draw and fills its textures (atlases, layer rules, table, night lights).
static auto selectPlanetTextures(PlanetTextures& oTextures, InternalData& ioData, const PlanetTerrain& iTerrain,
								 const PlanetDrawParams& iParams, const shared<gpu::Texture2D>& iWhite,
								 const bool iNightLights) -> const MaterialProgram* {
	auto& textures = oTextures.slots;
	textures.fill(iWhite);
	if (const auto& ramp = iTerrain.getColorRamp(); ramp)
		textures[0] = ramp;
	const MaterialProgram* program = nullptr;
	bool rampTable = false;
	const auto& settings = *iParams.settings;
	const bool covered = hasPlanetGroundCover(settings);
	if (settings.layered && iTerrain.getLayerTable() && iTerrain.getLayerRules()) {
		program = readTerrainProgram(ioData);
		textures[0] = iParams.layerAtlas ? iParams.layerAtlas : iWhite;
		textures[1] = iParams.normalAtlas ? iParams.normalAtlas : iWhite;
		textures[g_rulesSlot] = iTerrain.getLayerRules();
		textures[g_tableSlot] = iTerrain.getLayerTable();
	} else if (settings.geomorphRange > 0.f || settings.aerialDistance > 0.f || iNightLights || settings.ocean ||
			   settings.atmosphereContinuous || covered || hasLiquids(iTerrain) || iTerrain.getReliefMap() ||
			   iParams.overlayTexture || std::ranges::any_of(settings.shells, [](const PlanetShell& iShell) -> bool {
				   return iShell.kind == PlanetShellKind::Ring && iShell.castShadow;
			   })) {
		program = readRampProgram(ioData);
		// The liquids, the continuous atmosphere and the ground covers read their values from the layer table.
		if ((settings.ocean || settings.atmosphereContinuous || covered || hasLiquids(iTerrain)) &&
			iTerrain.getLayerTable()) {
			textures[g_tableSlot] = iTerrain.getLayerTable();
			rampTable = true;
		}
		if (covered && iTerrain.getLayerRules())
			textures[g_rulesSlot] = iTerrain.getLayerRules();
	}
	if (program == nullptr)
		return nullptr;
	if (const auto& relief = iTerrain.getReliefMap(); relief) {
		textures[g_reliefSlot] = relief;
		oTextures.count = std::max(oTextures.count, g_reliefSlot + 1);
	}
	if (iNightLights) {
		textures[g_nightSlot] = iParams.nightTexture;
		oTextures.count = g_nightSlot + 1;
	} else if (settings.layered || rampTable) {
		oTextures.count = g_tableSlot + 1;
	}
	if (iParams.overlayTexture) {
		textures[g_nightSlot] = iParams.overlayTexture;
		oTextures.count = textures.size();
	}
	return program;
}

// The per-chunk values of the terrain programs: the chunk from the eye, its centre and the morph distances.
static void setChunkValues(std::array<math::vec4, g_materialBlockValueCount>& ioValues, const PlanetDrawParams& iParams,
						   const float iLodFactor, const PlanetTerrain::DrawChunk& iChunk,
						   const math::vec3d& iFromEye) {
	const double scale = iParams.placement.scale;
	ioValues[0] = {static_cast<float>(iFromEye.x()), static_cast<float>(iFromEye.y()), static_cast<float>(iFromEye.z()),
				   static_cast<float>(1.0 / scale)};
	const auto [morphStart, morphEnd] = morphDistances(*iParams.settings, iLodFactor, iChunk.key, iParams.placement);
	ioValues[4] = {static_cast<float>(iChunk.center.x()), static_cast<float>(iChunk.center.y()),
				   static_cast<float>(iChunk.center.z()), morphEnd};
	const auto wrapped = [](const double iValue) -> float {
		return static_cast<float>(std::fmod(iValue, static_cast<double>(g_planetTexturePeriod)));
	};
	ioValues[5] = {wrapped(iChunk.center.x()), wrapped(iChunk.center.y()), wrapped(iChunk.center.z()), morphStart};
}

// Sky colour the ground fades into and w the fade per metre, or the sunlight the air scatters and w -1 (continuous).
static auto hazeOf(const PlanetSettings& iSettings, const PlanetSun& iSun, const float iExposure, const bool iLiquids)
		-> math::vec4 {
	if (iSettings.atmosphere && iSettings.atmosphereContinuous && iSettings.atmosphereHeight > 0.f) {
		const math::vec3 light = iSun.illuminance * (iExposure * iSettings.scatteringIntensity);
		return {light.x(), light.y(), light.z(), -1.f};
	}
	if ((iSettings.aerialDistance <= 0.f && !iSettings.ocean && !iLiquids) || !iSettings.atmosphere)
		return {0.f, 0.f, 0.f, 0.f};
	constexpr float inverseFourPi = 0.0795775f;
	const float strength = iExposure * iSettings.scatteringIntensity * inverseFourPi;
	const math::vec3& light = iSun.illuminance;
	const math::vec3& depth = iSettings.rayleighDepth;
	const float mie = iSettings.mieDepth;
	return {light.x() * (depth.x() + mie) * strength, light.y() * (depth.y() + mie) * strength,
			light.z() * (depth.z() + mie) * strength,
			iSettings.aerialDistance > 0.f ? 1.f / iSettings.aerialDistance : 0.f};
}

// The liquid modes of a draw (graph[1].w of the material block, see planet_effects.slangh).
constexpr uint32_t g_liquidSea = 1u;
constexpr uint32_t g_liquidSurface = 2u;
constexpr uint32_t g_liquidFloor = 4u;
constexpr uint32_t g_liquidEyeUnder = 8u;
constexpr uint32_t g_liquidOverScene = 16u;
// Beside them, the ground takes the cover of its surface objects.
constexpr uint32_t g_groundCover = 32u;
// Slots of the scene colour and depth of a liquid drawn over it, those of the layer atlases the liquids do not read.
constexpr size_t g_sceneColorSlot = 0;
constexpr size_t g_sceneDepthSlot = 1;

// The liquid modes of the ground: flattened sea, seabed (also a body without a sea), the eye under it.
static auto groundLiquidModes(const PlanetSettings& iSettings, const PlanetPlacement& iPlacement) -> uint32_t {
	if (!iSettings.hasSea())
		return g_liquidFloor;
	if (!iSettings.ocean || iSettings.heightScale <= 0.f)
		return 0;
	if (!iSettings.seabed)
		return g_liquidSea;
	const bool under = !iPlacement.scaledSpace && iPlacement.center.norm() < iSettings.radius * iPlacement.scale;
	return g_liquidFloor | (under ? g_liquidEyeUnder : 0u);
}

// Whether the near liquids of a planet may wait for the scene: seen from over its clouds, it keeps them under those.
static auto canDeferLiquids(const PlanetDrawParams& iParams) -> bool {
	const auto& settings = *iParams.settings;
	const double distance = iParams.placement.center.norm();
	return !iParams.placement.scaledSpace &&
		   std::ranges::none_of(settings.shells, [&](const PlanetShell& iShell) -> bool {
			   return iShell.kind != PlanetShellKind::Ring && iShell.opacity > 0.f &&
					  distance > (settings.radius + static_cast<double>(iShell.height)) * iParams.placement.scale;
		   });
}

// Open sea chunks drawn together, with the values of the nearest: the waves near the eye keep their precision.
struct SeaPatchGroup {
	std::vector<MeshInstance>* patches = nullptr;
	size_t first = 0;
	double nearest = std::numeric_limits<double>::max();
	std::array<math::vec4, g_materialBlockValueCount> values{};

	[[nodiscard]] auto getCount() const -> uint32_t { return static_cast<uint32_t>(patches->size() - first); }
};

static void pushSeaPatch(SeaPatchGroup& ioGroup, const MeshInstance& iPatch, const double iDistance,
						 const std::array<math::vec4, g_materialBlockValueCount>& iValues) {
	ioGroup.patches->push_back(iPatch);
	if (iDistance >= ioGroup.nearest)
		return;
	ioGroup.nearest = iDistance;
	ioGroup.values = iValues;
}

// Uploads sea patches for the draws that follow; false when the buffers cannot hold them.
static auto uploadSeaPatches(InternalData& ioData, const std::span<const MeshInstance> iPatches) -> bool {
	constexpr uint32_t instanceBinding = 5;
	constexpr uint32_t visibleBinding = 6;
	constexpr auto rendererName = "Renderer3D";
	const auto count = static_cast<uint32_t>(iPatches.size());
	if (count > ioData.seaPatchCapacity || !ioData.seaPatches || !ioData.seaPatchOrder) {
		const uint32_t capacity = std::max({count, ioData.seaPatchCapacity * 2, 64u});
		ioData.seaPatches = gpu::StorageBuffer::create(
				*ioData.device, capacity * static_cast<uint32_t>(sizeof(MeshInstance)), instanceBinding, rendererName);
		ioData.seaPatchOrder = gpu::StorageBuffer::create(
				*ioData.device, capacity * static_cast<uint32_t>(sizeof(uint32_t)), visibleBinding, rendererName);
		if (!ioData.seaPatches || !ioData.seaPatchOrder) {
			OWL_CORE_WARN("RendererPlanet: No buffer for {} sea patches, they are not drawn.", count)
			return false;
		}
		ioData.seaPatchCapacity = capacity;
		std::vector<uint32_t> order(capacity);
		std::iota(order.begin(), order.end(), 0u);
		ioData.seaPatchOrder->setData(order.data(), capacity * static_cast<uint32_t>(sizeof(uint32_t)), 0);
	}
	ioData.seaPatches->setData(iPatches.data(), count * static_cast<uint32_t>(sizeof(MeshInstance)), 0);
	return true;
}

// The liquids of a planet being drawn: what its chunks share, and the open sea patches met so far.
struct LiquidPass {
	// The chunks at least this deep in the sea are instances of `seaPatch`: their depth does not show.
	Renderer3D::MeshHandle seaPatch;
	float openSeaDepth = std::numeric_limits<float>::infinity();
	uint32_t seaLiquid = 0;
	// The liquid modes of a surface, and whether those near the eye wait for the scene.
	uint32_t modes = g_liquidSurface;
	bool defers = false;
	SeaPatchGroup nearPatches;
	SeaPatchGroup farPatches;
};

static auto beginLiquids(FrameData& ioFrame, const PlanetTerrain& iTerrain, const PlanetDrawParams& iParams,
						 const bool iDefers) -> LiquidPass {
	const auto& settings = *iParams.settings;
	ioFrame.seaPatches.clear();
	LiquidPass pass;
	pass.seaPatch = iTerrain.getSeaPatch();
	if (pass.seaPatch)
		pass.openSeaDepth = getPlanetOpenSeaDepth(iTerrain.getSurface()->getSettings());
	pass.seaLiquid = static_cast<uint32_t>(std::max(settings.findLiquid(settings.seaLiquid), 0));
	pass.modes = g_liquidSurface | (groundLiquidModes(settings, iParams.placement) & g_liquidEyeUnder);
	pass.defers = iDefers && canDeferLiquids(iParams);
	pass.nearPatches = {.patches = &ioFrame.deferredPatches, .first = ioFrame.deferredPatches.size()};
	pass.farPatches = {.patches = &ioFrame.seaPatches, .first = 0};
	return pass;
}

// Draws the liquid surface of a chunk, or keeps it: an open sea for `endLiquids`, one near the eye for `drawLiquids`.
static void drawLiquid(InternalData& ioData, FrameData& ioFrame, LiquidPass& ioPass, const PlanetDrawParams& iParams,
					   const PlanetTerrain::DrawChunk& iChunk, const math::vec3d& iPosition,
					   const PlanetTextures& iTextures, MeshDrawParams iDraw) {
	const double scale = iParams.placement.scale;
	// The liquid surfaces do not geomorph: their uv carry the depth and the liquid.
	std::array<math::vec4, g_materialBlockValueCount> values{};
	std::ranges::copy(iDraw.programValues, values.begin());
	values[1].w() = static_cast<float>(ioPass.modes);
	values[4].w() = 0.f;
	const bool deferred =
			ioPass.defers && iPosition.norm() - iChunk.extent * scale < RendererPlanet::g_liquidSceneDistance * scale;
	if (iChunk.openSeaDepth >= ioPass.openSeaDepth) {
		const math::vec3 fromEye{values[0].x(), values[0].y(), values[0].z()};
		pushSeaPatch(deferred ? ioPass.nearPatches : ioPass.farPatches,
					 {.model = modelOf(iPosition, scale * iParams.settings->radius, iParams),
					  .tint = getPlanetSeaPatch(iChunk.key, ioPass.seaLiquid),
					  .ids = {iParams.entityId, 0, 0, 0}},
					 static_cast<double>(fromEye.norm()), values);
		return;
	}
	const math::mat4 model = modelOf(iPosition, scale, iParams);
	if (deferred) {
		ioFrame.liquids.push_back({.mesh = iChunk.liquid,
								   .model = model,
								   .params = iDraw,
								   .values = values,
								   .textures = iTextures.slots,
								   .textureCount = iTextures.count});
		return;
	}
	iDraw.programValues = values;
	ioData.renderer->get3D().drawMesh(iChunk.liquid, model,
									  std::span<const shared<gpu::Texture2D>>{iTextures.slots}.first(iTextures.count),
									  iDraw);
}

// Draws the open sea met by `drawLiquid` in one call, its part near the eye kept for `drawLiquids`.
static void endLiquids(InternalData& ioData, FrameData& ioFrame, const LiquidPass& iPass,
					   const PlanetTextures& iTextures, MeshDrawParams iDraw, const bool iCounted) {
	if (const uint32_t count = iPass.nearPatches.getCount(); count > 0)
		ioFrame.liquids.push_back({.mesh = iPass.seaPatch,
								   .model = math::identity<float, 4>(),
								   .params = iDraw,
								   .values = iPass.nearPatches.values,
								   .textures = iTextures.slots,
								   .textureCount = iTextures.count,
								   .firstPatch = static_cast<uint32_t>(iPass.nearPatches.first),
								   .patchCount = count});
	const uint32_t count = iPass.farPatches.getCount();
	if (count == 0 || !uploadSeaPatches(ioData, ioFrame.seaPatches))
		return;
	iDraw.programValues = iPass.farPatches.values;
	ioData.renderer->get3D().drawMeshInstanced(
			iPass.seaPatch, {.instances = ioData.seaPatches, .visible = ioData.seaPatchOrder}, count,
			std::span<const shared<gpu::Texture2D>>{iTextures.slots}.first(iTextures.count), iDraw);
	if (!iCounted)
		return;
	ioFrame.stats.seaPatches += count;
	++ioFrame.stats.seaDraws;
}

static void initClouds(InternalData& ioData) {
	const std::array<gpu::BindingDecl, 2> bindings{gpu::BindingDecl{.binding = 0,
																	.type = gpu::BindingType::UniformBuffer,
																	.count = 1,
																	.stages = gpu::ShaderStage::VertexFragment},
												   gpu::BindingDecl{.binding = 1,
																	.type = gpu::BindingType::CombinedImageSampler,
																	.count = 2,
																	.stages = gpu::ShaderStage::Fragment}};
	gpu::RendererDescriptors::declare(*ioData.device, g_cloudKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{*ioData.device, cloudBlockId()};
	ioData.cloudUniforms = gpu::UniformBuffer::create(
			*ioData.device, static_cast<uint32_t>(std::max(sizeof(CloudUbo), sizeof(CompositeUbo))), 0, g_cloudKey);
	const auto makeQuad = [&ioData](const char* iShader, const gpu::BlendMode iBlend) -> shared<gpu::DrawData> {
		return utils::createFullScreenDraw(*ioData.device, g_rendererKey, iShader,
										   {.blendMode = iBlend, .depthTest = false, .depthWrite = false});
	};
	ioData.cloudDraw = makeQuad("planet_clouds", gpu::BlendMode::Alpha);
	ioData.cloudMarchDraw = makeQuad("planet_clouds", gpu::BlendMode::Premultiplied);
	ioData.cloudCompositeDraw = makeQuad("planet_clouds_composite", gpu::BlendMode::Premultiplied);
}

static void drawCloudLayer(InternalData& ioData, const QueuedShell& iQueued, const bool iIntoTarget,
						   const shared<gpu::Texture2D>& iSceneDepth) {
	auto cloud = iQueued.cloud;
	const auto medium = ioData.renderer->get3D().getMediumLight();
	cloud.ambient = {medium.ambient.x(), medium.ambient.y(), medium.ambient.z(), cloud.ambient.w()};
	if (iIntoTarget) {
		// The cloud target is linear and smaller than the frame the layer was queued for.
		if (const auto* const bound = gpu::Framebuffer::getBound(); bound != nullptr)
			cloud.frame = {static_cast<float>(bound->getSpecification().size.x()),
						   static_cast<float>(bound->getSpecification().size.y()), 0.f, 0.f};
		cloud.albedo.w() = 1.f;
		cloud.ids[1] = 1;
	}
	const gpu::RendererDescriptors::ScopedActive scoped{ioData.renderer->getDevice(), cloudBlockId()};
	ioData.cloudUniforms->setData(&cloud, static_cast<uint32_t>(sizeof(CloudUbo)), 0);
	ioData.cloudUniforms->bind();
	const auto& white = ioData.renderer->get3D().getWhiteTexture();
	const std::array textures{iQueued.texture ? iQueued.texture : white, iSceneDepth ? iSceneDepth : white};
	ioData.renderer->getDevice().bindTextures(textures);
	gpu::beginRenderPass(ioData.renderer->getDevice());
	ioData.renderer->getDevice().drawData(iIntoTarget ? ioData.cloudMarchDraw : ioData.cloudDraw, 6);
}

static void drawCloudComposite(InternalData& ioData, const FrameData& iFrame, const int32_t iEntityId) {
	const auto* const bound = gpu::Framebuffer::getBound();
	const math::vec2ui frame = bound != nullptr ? bound->getSpecification().size : math::vec2ui{1, 1};
	const math::vec2ui clouds = iFrame.compositeClouds->getSize();
	CompositeUbo ubo;
	ubo.inverseViewProjection = inverse(iFrame.relativeViewProjection);
	ubo.frame = {static_cast<float>(frame.x()), static_cast<float>(frame.y()), static_cast<float>(clouds.x()),
				 static_cast<float>(clouds.y())};
	ubo.ids = {iEntityId, 0, 0, 0};
	const gpu::RendererDescriptors::ScopedActive scoped{ioData.renderer->getDevice(), cloudBlockId()};
	ioData.cloudUniforms->setData(&ubo, static_cast<uint32_t>(sizeof(CompositeUbo)), 0);
	ioData.cloudUniforms->bind();
	const std::array textures{iFrame.compositeClouds, iFrame.compositeDepth
															  ? iFrame.compositeDepth
															  : ioData.renderer->get3D().getWhiteTexture()};
	ioData.renderer->getDevice().bindTextures(textures);
	gpu::beginRenderPass(ioData.renderer->getDevice());
	ioData.renderer->getDevice().drawData(ioData.cloudCompositeDraw, 6);
}

struct RendererPlanet::Data : InternalData {};

struct RendererPlanet::Frame : FrameData {};

RendererPlanet::RendererPlanet(Renderer& ioRenderer) : m_renderer{ioRenderer}, mp_frame{mkUniq<Frame>()} {}

RendererPlanet::~RendererPlanet() = default;

auto RendererPlanet::bakeMap(const PlanetSurface& iSurface, const PlanetMapType iType, const uint32_t iResolution)
		-> shared<gpu::Texture2D> {
	PlanetMapOptions options;
	options.type = iType;
	options.width = iResolution;
	return bakeMap(iSurface, options);
}

auto RendererPlanet::bakeMap(const PlanetSurface& iSurface, const PlanetMapOptions& iOptions)
		-> shared<gpu::Texture2D> {
	OWL_PROFILE_FUNCTION()

	const auto image = bakePlanetMap(iSurface, iOptions);
	auto texture = gpu::Texture2D::create(
			m_renderer.getDevice(),
			gpu::Texture2D::Specification{.size = image.size, .format = gpu::ImageFormat::Rgba8});
	if (!texture)
		return nullptr;
	uploadMap(*texture, image);
	return texture;
}

auto RendererPlanet::requestMap(const std::string& iName, const shared<const PlanetSurface>& iSurface,
								const PlanetMapOptions& iOptions, core::task::Scheduler* ioScheduler) -> std::string {
	if (iName.empty() || !iSurface)
		return {};
	const uint32_t width = std::clamp(iOptions.width, 2u, g_planetMapMaxWidth) & ~1u;
	const math::vec2ui size{width, width / 2};
	const auto& maps = mp_frame->maps;
	auto& request = maps->byName[iName];
	if (!request.texture || request.texture->getSize() != size) {
		request.texture = gpu::Texture2D::create(
				m_renderer.getDevice(), gpu::Texture2D::Specification{.size = size, .format = gpu::ImageFormat::Rgba8});
		if (!request.texture) {
			maps->byName.erase(iName);
			return {};
		}
		std::vector<uint8_t> empty(size_t{size.x()} * size.y() * 4, 0);
		request.texture->setData(empty.data(), static_cast<uint32_t>(empty.size()));
		m_renderer.setRuntimeTexture(iName, request.texture);
	}
	request.serial = ++maps->lastSerial;
	request.ready = false;
	if (ioScheduler == nullptr) {
		uploadMap(*request.texture, bakePlanetMap(*iSurface, iOptions));
		request.ready = true;
		return Renderer::getRuntimeTextureReference(iName);
	}
	auto image = mkShared<PlanetMapImage>();
	ioScheduler->pushTask(
			core::task::Task([image, iSurface, iOptions,
							  ioScheduler]() -> void { *image = bakePlanetMap(*iSurface, iOptions, ioScheduler); },
							 [image, name = iName, serial = request.serial, owner = weak<MapRequests>{maps}]() -> void {
								 const auto alive = owner.lock();
								 if (!alive)
									 return;
								 const auto found = alive->byName.find(name);
								 if (found == alive->byName.end() || found->second.serial != serial)
									 return;
								 uploadMap(*found->second.texture, *image);
								 found->second.ready = true;
							 }));
	return Renderer::getRuntimeTextureReference(iName);
}

auto RendererPlanet::isMapReady(const std::string& iName) const -> bool {
	const auto found = mp_frame->maps->byName.find(iName);
	return found != mp_frame->maps->byName.end() && found->second.ready;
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
	const std::array<gpu::BindingDecl, 2> bindings{gpu::BindingDecl{.binding = 0,
																	.type = gpu::BindingType::UniformBuffer,
																	.count = 1,
																	.stages = gpu::ShaderStage::VertexFragment},
												   gpu::BindingDecl{.binding = 1,
																	.type = gpu::BindingType::CombinedImageSampler,
																	.count = 1,
																	.stages = gpu::ShaderStage::Fragment}};
	gpu::RendererDescriptors::declare(m_renderer.getDevice(), g_rendererKey, bindings);
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	mp_data->uniforms = gpu::UniformBuffer::create(
			m_renderer.getDevice(),
			static_cast<uint32_t>(std::max({sizeof(AtmosphereUbo), sizeof(ShellUbo), sizeof(CloudUbo)})), 0,
			g_rendererKey);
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
	std::vector<uint32_t> ringIndices;
	const auto ringVertices = makeRing(ringIndices);
	const std::array<std::pair<const std::vector<math::vec3>*, const std::vector<uint32_t>*>, 3> geometries{
			std::pair{&vertices, &indices}, std::pair{&vertices, &indices}, std::pair{&ringVertices, &ringIndices}};
	const std::array cullModes{gpu::CullMode::Back, gpu::CullMode::Front, gpu::CullMode::None};
	for (size_t slot = 0; slot < geometries.size(); ++slot) {
		auto draw = gpu::DrawData::create(m_renderer.getDevice());
		auto copy = *geometries[slot].second;
		draw->init({{"a_Position", gpu::ShaderDataType::Float3}}, g_rendererKey, copy, "planet_shell",
				   {.cullMode = cullModes[slot],
					.blendMode = gpu::BlendMode::Alpha,
					.depthTest = true,
					.depthWrite = false});
		draw->setVertexData(geometries[slot].first->data(),
							static_cast<uint32_t>(geometries[slot].first->size() * sizeof(math::vec3)));
		mp_data->shellDraws[slot] = draw;
		mp_data->shellIndexCounts[slot] = static_cast<uint32_t>(geometries[slot].second->size());
	}
	initClouds(*mp_data);
}

void RendererPlanet::shutdown() {
	mp_frame->maps = mkShared<MapRequests>();
	auto& frame = *mp_frame;
	frame.atmospheres.clear();
	frame.shells.clear();
	frame.captured.clear();
	frame.compositeClouds.reset();
	frame.compositeDepth.reset();
	if (!mp_data)
		return;
	mp_data.reset();
	gpu::RendererDescriptors::release(g_rendererKey);
	gpu::RendererDescriptors::release(g_cloudKey);
}

auto RendererPlanet::isReady() -> bool { return mp_data != nullptr; }

void RendererPlanet::beginScene(const Camera& iCamera) {
	auto& data = (*mp_frame);
	data.relativeViewProjection = toDeviceClipSpace(m_renderer.getDevice(), iCamera,
													iCamera.getProjection() * cameraRelativeView(iCamera.getView()));
	data.atmospheres.clear();
	data.shells.clear();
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

void RendererPlanet::setSecondSun(const PlanetSun& iSun) {
	auto& sun = (*mp_frame).secondSun;
	sun = iSun;
	if (const float length = sun.toSun.norm(); length > 0.f)
		sun.toSun = sun.toSun * (1.f / length);
	else
		sun = {.toSun = {0.f, 1.f, 0.f}, .illuminance = {0.f, 0.f, 0.f}};
}

void RendererPlanet::drawPlanet(const PlanetTerrain& iTerrain, const PlanetDrawParams& iParams) {
	OWL_PROFILE_FUNCTION()

	auto& data = (*mp_frame);
	if (!data.open || iParams.settings == nullptr)
		return;
	// A depth pass (a multisampled or pixel-art layer, the clouds) draws the ground only, counted by its colour pass.
	const bool depthOnly = data.capture || m_renderer.get3D().isShadowPass();
	if (!depthOnly) {
		++data.stats.planets;
		if (iParams.placement.scaledSpace)
			++data.stats.scaled;
	}
	const double scale = iParams.placement.scale;
	const math::vec3d origin = iParams.eye + iParams.placement.center;
	PlanetTextures textures;
	// An overlay takes the slot of the night lights.
	const bool nightLights = iParams.nightTexture != nullptr && iParams.settings->nightIntensity > 0.f &&
							 iParams.overlayTexture == nullptr;
	const MaterialProgram* program = mp_data ? selectPlanetTextures(textures, *mp_data, iTerrain, iParams,
																	m_renderer.get3D().getWhiteTexture(), nightLights)
											 : nullptr;
	if (!mp_data)
		textures.slots[0] = iTerrain.getColorRamp() ? iTerrain.getColorRamp() : m_renderer.get3D().getWhiteTexture();
	const auto textureSpan = std::span<const shared<gpu::Texture2D>>{textures.slots}.first(textures.count);
	std::array<math::vec4, g_materialBlockValueCount> values{};
	const auto& settings = *iParams.settings;
	const bool covered = program != nullptr && iTerrain.getLayerTable() && hasPlanetGroundCover(settings);
	const uint32_t groundModes = groundLiquidModes(settings, iParams.placement) | (covered ? g_groundCover : 0u);
	const float exposure = m_renderer.get3D().getExposure();
	const math::vec3 ocean{static_cast<float>(groundModes), exposure, settings.seaLevel};
	values[6] = hazeOf(settings, (*mp_frame).sun, exposure, hasLiquids(iTerrain));
	values[7] = {(*mp_frame).sun.toSun.x(), (*mp_frame).sun.toSun.y(), (*mp_frame).sun.toSun.z(),
				 nightLights ? iParams.settings->nightIntensity * m_renderer.get3D().getExposure() : 0.f};
	// The shader rebuilds the Z axis as X cross Y: graph[3] carries the relief map instead.
	for (size_t axis = 0; axis < 2; ++axis) {
		const math::vec3d& direction = axis == 0 ? iParams.axisX : iParams.axisY;
		values[1 + axis] = {static_cast<float>(direction.x()), static_cast<float>(direction.y()),
							static_cast<float>(direction.z()), ocean[axis]};
	}
	const PlanetSettings biased = biasPlanetDetail(settings, m_renderer.getQuality().clamped().lodBias);
	const uint32_t reliefSide = iTerrain.getReliefSide();
	values[3] = {getPlanetReliefDistance(biased, reliefSide), static_cast<float>(reliefSide),
				 overlayValue(settings, iParams.overlayTexture != nullptr && program != nullptr, exposure), ocean[2]};
	// The shadow of the first ring that casts one: its radii in metres and its opacity.
	if (const auto caster = std::ranges::find_if(settings.shells,
												 [](const PlanetShell& iShell) -> bool {
													 return iShell.kind == PlanetShellKind::Ring && iShell.castShadow &&
															iShell.opacity > 0.f;
												 });
		caster != settings.shells.end())
		values[8] = {static_cast<float>(settings.radius * static_cast<double>(caster->innerRadius)),
					 static_cast<float>(settings.radius * static_cast<double>(caster->outerRadius)), caster->opacity,
					 1.f};
	// The merge distance of the quadtree under the level-of-detail bias, which the morph reaches first.
	const float lodFactor = biased.lodFactor;
	// The view of the pass: the camera, or the light camera of a shadow cascade.
	const bool cull = m_renderer.get3D().isReady();
	const auto frustum = math::Frustum::fromViewProjection(m_renderer.get3D().getViewProjection());
	auto liquids = beginLiquids(data, iTerrain, iParams, data.deferLiquids && !depthOnly);
	// What the draws of every chunk share.
	MeshDrawParams params{.tint = {1.f, 1.f, 1.f, 1.f}, .entityId = iParams.entityId};
	params.starReceiver = {static_cast<float>(1. / scale), iParams.starsSeen.x(), iParams.starsSeen.y(),
						   iParams.starsSeen.z()};
	params.program = program;
	params.programValues = program != nullptr ? std::span<const math::vec4>{values} : std::span<const math::vec4>{};
	for (const auto& chunk: iTerrain.getDrawList()) {
		const math::vec3d turned =
				iParams.axisX * chunk.center.x() + iParams.axisY * chunk.center.y() + iParams.axisZ * chunk.center.z();
		const math::vec3d position = origin + turned * scale;
		if (cull && chunk.extent > 0.0 && !isPlanetChunkInView(frustum, position, chunk.extent * scale)) {
			++data.stats.culledChunks;
			continue;
		}
		if (!depthOnly)
			++data.stats.chunks;
		if (!chunk.mesh || !m_renderer.get3D().isReady())
			continue;
		if (program != nullptr)
			setChunkValues(values, iParams, lodFactor, chunk, iParams.placement.center + turned * scale);
		m_renderer.get3D().drawMesh(chunk.mesh, modelOf(position, scale, iParams), textureSpan, params);
		if (chunk.liquid && program != nullptr && !data.hideLiquids)
			drawLiquid(*mp_data, data, liquids, iParams, chunk, position, textures, params);
	}
	if (program != nullptr)
		endLiquids(*mp_data, data, liquids, textures, params, !depthOnly);
	if (depthOnly) {
		if (data.capture)
			queueShells(data, m_renderer.get3D().getExposure(), iParams, data.captured, true);
		return;
	}
	queueShells(data, m_renderer.get3D().getExposure(), iParams, data.shells, false);
	queueAtmosphere(*mp_frame, m_renderer.get3D().getExposure(), iParams);
}

void RendererPlanet::endScene() {
	OWL_PROFILE_FUNCTION()

	auto& data = (*mp_frame);
	if (!data.open)
		return;
	data.open = false;
	const bool composite = data.compositeClouds != nullptr;
	if (!mp_data || (data.atmospheres.empty() && data.shells.empty())) {
		data.stats.atmospheres += static_cast<uint32_t>(data.atmospheres.size());
		data.stats.shells += static_cast<uint32_t>(data.shells.size());
		if (composite &&
			std::ranges::any_of(data.shells, [](const QueuedShell& iShell) -> bool { return iShell.draw == 3; }))
			++data.stats.cloudComposites;
		data.atmospheres.clear();
		data.shells.clear();
		data.compositeClouds.reset();
		data.compositeDepth.reset();
		return;
	}
	std::ranges::stable_sort(data.atmospheres, [](const QueuedAtmosphere& iA, const QueuedAtmosphere& iB) -> bool {
		return iA.distance > iB.distance;
	});
	std::ranges::stable_sort(data.shells, [](const QueuedShell& iA, const QueuedShell& iB) -> bool {
		return iA.distance > iB.distance;
	});
	const gpu::RendererDescriptors::ScopedActive scoped{m_renderer.getDevice(), blockId()};
	const auto& white = m_renderer.get3D().getWhiteTexture();
	size_t shell = 0;
	size_t atmosphere = 0;
	bool composited = false;
	while (shell < data.shells.size() || atmosphere < data.atmospheres.size()) {
		// Far to near, the shells of a planet before its atmosphere haze.
		const bool shellNext =
				shell < data.shells.size() && (atmosphere >= data.atmospheres.size() ||
											   data.shells[shell].distance >= data.atmospheres[atmosphere].distance);
		if (shellNext) {
			const auto& queued = data.shells[shell++];
			if (queued.draw == 3) {
				++data.stats.shells;
				++data.stats.volumetricClouds;
				// The cloud target holds every marched layer: it is filtered up once, at the farthest of them.
				if (composite && !composited) {
					drawCloudComposite(*mp_data, data, queued.cloud.ids[0]);
					++data.stats.cloudComposites;
					composited = true;
				} else if (!composite) {
					drawCloudLayer(*mp_data, queued, false, nullptr);
				}
				continue;
			}
			mp_data->uniforms->setData(&queued.ubo, static_cast<uint32_t>(sizeof(ShellUbo)), 0);
			mp_data->uniforms->bind();
			const std::array textures{queued.texture ? queued.texture : white};
			m_renderer.getDevice().bindTextures(textures);
			gpu::beginRenderPass(m_renderer.getDevice());
			m_renderer.getDevice().drawData(mp_data->shellDraws[queued.draw], mp_data->shellIndexCounts[queued.draw]);
			++data.stats.shells;
			continue;
		}
		const auto& queued = data.atmospheres[atmosphere++];
		mp_data->uniforms->setData(&queued.ubo, static_cast<uint32_t>(sizeof(AtmosphereUbo)), 0);
		mp_data->uniforms->bind();
		gpu::beginRenderPass(m_renderer.getDevice());
		m_renderer.getDevice().drawData(mp_data->shells[queued.inside ? 1 : 0], mp_data->indexCount);
		++data.stats.atmospheres;
	}
	data.atmospheres.clear();
	data.shells.clear();
	data.compositeClouds.reset();
	data.compositeDepth.reset();
}

void RendererPlanet::setCloudCapture(const bool iCapture) {
	auto& data = *mp_frame;
	data.capture = iCapture;
	if (iCapture)
		data.captured.clear();
}

void RendererPlanet::drawClouds(const shared<gpu::Texture2D>& iSceneDepth) {
	OWL_PROFILE_FUNCTION()

	auto& data = *mp_frame;
	auto& device = m_renderer.getDevice();
	const math::vec4 clearColor = device.getClearColor();
	device.setClearColor({0.f, 0.f, 0.f, 0.f});
	device.clear();
	device.setClearColor(clearColor);
	std::ranges::stable_sort(data.captured, [](const QueuedShell& iA, const QueuedShell& iB) -> bool {
		return iA.distance > iB.distance;
	});
	for (const auto& queued: data.captured) {
		++data.stats.marchedClouds;
		if (mp_data)
			drawCloudLayer(*mp_data, queued, true, iSceneDepth);
	}
	data.captured.clear();
}

void RendererPlanet::setCloudComposite(const shared<gpu::Texture2D>& iClouds,
									   const shared<gpu::Texture2D>& iSceneDepth) {
	auto& data = *mp_frame;
	data.compositeClouds = iClouds;
	data.compositeDepth = iSceneDepth;
}

void RendererPlanet::setLiquidsDeferred(const bool iDeferred) {
	auto& data = *mp_frame;
	data.deferLiquids = iDeferred;
	if (!iDeferred)
		return;
	data.liquids.clear();
	data.deferredPatches.clear();
}

void RendererPlanet::setLiquidsHidden(const bool iHidden) { mp_frame->hideLiquids = iHidden; }

auto RendererPlanet::hasDeferredLiquids() const -> bool { return !mp_frame->liquids.empty(); }

void RendererPlanet::drawLiquids(const shared<gpu::Texture2D>& iColor, const shared<gpu::Texture2D>& iDepth) {
	OWL_PROFILE_FUNCTION()

	auto& data = *mp_frame;
	const bool overScene = iColor && iDepth;
	const auto steps = static_cast<float>(m_renderer.getQuality().getLiquidReflectionSteps());
	const bool patched = !data.deferredPatches.empty() && uploadSeaPatches(*mp_data, data.deferredPatches);
	for (auto& queued: data.liquids) {
		if (overScene) {
			queued.textures[g_sceneColorSlot] = iColor;
			queued.textures[g_sceneDepthSlot] = iDepth;
			queued.values[1].w() += static_cast<float>(g_liquidOverScene);
			queued.values[5].w() = steps;
		}
		queued.params.programValues = queued.values;
		const auto textures = std::span<const shared<gpu::Texture2D>>{queued.textures}.first(
				std::max<size_t>(queued.textureCount, 2));
		if (queued.patchCount == 0) {
			m_renderer.get3D().drawMesh(queued.mesh, queued.model, textures, queued.params);
		} else if (patched) {
			m_renderer.get3D().drawMeshInstanced(queued.mesh,
												 {.instances = mp_data->seaPatches,
												  .visible = mp_data->seaPatchOrder,
												  .visibleBase = queued.firstPatch},
												 queued.patchCount, textures, queued.params);
			data.stats.seaPatches += queued.patchCount;
			++data.stats.seaDraws;
		}
	}
	data.liquids.clear();
	data.deferredPatches.clear();
}

auto RendererPlanet::getStats() -> Stats { return (*mp_frame).stats; }

void RendererPlanet::resetStats() { (*mp_frame).stats = {}; }

}// namespace owl::renderer
