/**
 * @file SceneLightPasses.cpp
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
#include "core/task/Task.h"
#include "input/Input.h"
#include "math/Frustum.h"
#include "math/elementaryFunctions.h"
#include "physics/PhysicCommand.h"
#include "renderer/AreaLights.h"
#include "renderer/ClipSpace.h"
#include "renderer/ColorEncoder.h"
#include "renderer/OutlinePass.h"
#include "renderer/PostProcess.h"
#include "renderer/ProceduralSky.h"
#include "renderer/Renderer.h"
#include "renderer/RendererMesh.h"
#include "renderer/RendererMeshLayer.h"
#include "renderer/RendererParticles.h"
#include "renderer/RendererVoxel.h"
#include "renderer/SunOcclusion.h"
#include "renderer/VolumePass.h"
#include "renderer/gpu/Framebuffer.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/HudLibrary.h"
#include "scene/HudTheme.h"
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
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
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

// Clear a shadow target between two faces drawn into it: depth to the far plane, no entity.
void clearShadowFace(renderer::Renderer& ioRenderer, renderer::gpu::Framebuffer& ioTarget) {
	const math::vec4 clearColor = ioRenderer.getDevice().getClearColor();
	ioRenderer.getDevice().setClearColor(
			{renderer::g_farDepth, renderer::g_farDepth, renderer::g_farDepth, renderer::g_farDepth});
	ioRenderer.getDevice().clear();
	ioRenderer.getDevice().setClearColor(clearColor);
	ioTarget.clearAttachment(1, -1);
}

// Clear a probe face between two faces drawn into it, as the graph clears a linear target.
void clearProbeFace(renderer::Renderer& ioRenderer, renderer::gpu::Framebuffer& ioTarget) {
	const math::vec4 clearColor = ioRenderer.getDevice().getClearColor();
	ioRenderer.getDevice().setClearColor({renderer::ColorEncoder::srgbToLinear(clearColor.r()),
										  renderer::ColorEncoder::srgbToLinear(clearColor.g()),
										  renderer::ColorEncoder::srgbToLinear(clearColor.b()), clearColor.a()});
	ioRenderer.getDevice().clear();
	ioRenderer.getDevice().setClearColor(clearColor);
	ioTarget.clearAttachment(1, -1);
}

// Distance from a point to the volume of a probe, 0 inside.
auto distanceToProbe(const math::vec3& iPoint, const math::vec3& iCenter,
					 const scene::component::ReflectionProbe& iProbe) -> float {
	const math::vec3 offset = iPoint - iCenter;
	if (iProbe.shape == scene::component::ReflectionProbe::Shape::Sphere)
		return std::max(offset.norm() - iProbe.radius, 0.f);
	const math::vec3 outside{std::max(std::abs(offset.x()) - iProbe.extents.x(), 0.f),
							 std::max(std::abs(offset.y()) - iProbe.extents.y(), 0.f),
							 std::max(std::abs(offset.z()) - iProbe.extents.z(), 0.f)};
	return outside.norm();
}

// Far plane of the face cameras of a probe, in world units.
constexpr float g_probeFar = 500.f;

// Largest procedural sky rendered for the Null backend, which never samples it.
constexpr uint32_t g_headlessSkyWidth = 64;

// Prefiltered levels an environment builds: the Null backend never samples the GGX ones (a CPU minute in Debug).
auto environmentLevelCount(renderer::Renderer& ioRenderer) -> uint32_t {
	return ioRenderer.getDevice().getApi() == renderer::gpu::RenderAPI::Type::Null ? 1u : 6u;
}

// Environments the scenes of the process share, most recent first: a level change never filters the sky again.
constexpr size_t g_builtEnvironmentCount = 2;

using EnvironmentResult = shared<std::optional<renderer::EnvironmentMap>>;

struct BuiltEnvironment {
	std::string key;
	// While its worker runs: owned by the scenes waiting for it, the worker stops once none is left.
	weak<std::optional<renderer::EnvironmentMap>> building;
	size_t task = 0;
	// Once a scene uploaded it: kept for the next scenes.
	EnvironmentResult map;
};

struct BuiltEnvironments {
	std::mutex mutex;
	std::vector<BuiltEnvironment> entries;
};

auto builtEnvironments() -> BuiltEnvironments& {
	static BuiltEnvironments environments;
	return environments;
}

// Identity of a source: the HDRI file found (time and size tell an edit) or the sky; empty, never kept, when missing.
auto environmentKey(renderer::Renderer& ioRenderer, const std::filesystem::path& iHdri, const bool iProcedural,
					const std::array<float, 16>& iSky) -> std::string {
	std::string key = std::format("{}:", environmentLevelCount(ioRenderer));
	if (iProcedural) {
		for (const float value: iSky) key += std::format("{},", value);
		return key;
	}
	const auto& app = app::Application::get();
	if (const std::string packed = iHdri.generic_string(); app.hasPackedAssets() && app.packContains(packed))
		return key + "pack:" + packed;
	std::vector<std::filesystem::path> candidates;
	if (iHdri.is_relative()) {
		for (const auto& [title, assetsPath]: app.getAssetDirectories()) candidates.push_back(assetsPath / iHdri);
	}
	candidates.push_back(iHdri);
	for (const auto& candidate: candidates) {
		std::error_code ec;
		const auto time = std::filesystem::last_write_time(candidate, ec);
		const auto size = ec ? 0 : std::filesystem::file_size(candidate, ec);
		if (!ec)
			return std::format("{}{}:{}:{}", key, candidate.generic_string(), time.time_since_epoch().count(), size);
	}
	return {};
}

// An environment a scene waits for: ready when `loading` is false and the result holds a map.
struct EnvironmentRequest {
	EnvironmentResult result;
	size_t task = 0;
	bool loading = false;
};

using EnvironmentBuilder =
		std::function<std::optional<renderer::EnvironmentMap>(const std::function<bool()>& iCancelled)>;

// The environment another scene built or builds, else `iBuild` on a worker, stopped once no scene waits for it.
auto requestEnvironment(const std::string& iKey, EnvironmentBuilder iBuild) -> EnvironmentRequest {
	if (!app::Application::instanced())
		return {.result = mkShared<std::optional<renderer::EnvironmentMap>>(iBuild({}))};
	auto& [mutex, environments] = builtEnvironments();
	const std::scoped_lock<std::mutex> lock(mutex);
	if (const auto found =
				iKey.empty() ? environments.end() : std::ranges::find(environments, iKey, &BuiltEnvironment::key);
		found != environments.end()) {
		std::rotate(environments.begin(), found, std::next(found));
		const auto& entry = environments.front();
		if (entry.map)
			return {.result = entry.map};
		if (auto building = entry.building.lock(); building)
			return {.result = std::move(building), .task = entry.task, .loading = true};
		environments.erase(environments.begin());
	}
	auto result = mkShared<std::optional<renderer::EnvironmentMap>>();
	const weak<std::optional<renderer::EnvironmentMap>> wanted = result;
	const auto task = app::Application::get().getTaskScheduler().pushTask(
			core::task::Task{[wanted, build = std::move(iBuild)]() -> void {
				if (wanted.expired())
					return;
				auto map = build([&wanted]() -> bool { return wanted.expired(); });
				if (const auto target = wanted.lock(); target)
					*target = std::move(map);
			}});
	if (!iKey.empty()) {
		environments.insert(environments.begin(), {.key = iKey, .building = wanted, .task = task, .map = nullptr});
		if (environments.size() > g_builtEnvironmentCount)
			environments.resize(g_builtEnvironmentCount);
	}
	return {.result = std::move(result), .task = task, .loading = true};
}

// Keep a map a scene just uploaded for the next scenes that ask for the same source.
void keepEnvironment(const std::string& iKey, const EnvironmentResult& iResult) {
	if (iKey.empty())
		return;
	auto& [mutex, environments] = builtEnvironments();
	const std::scoped_lock<std::mutex> lock(mutex);
	if (const auto found = std::ranges::find(environments, iKey, &BuiltEnvironment::key);
		found != environments.end() && found->building.lock() == iResult)
		found->map = iResult;
}

// Strength the shaders read for a light (lux, candela or nits) and the shape of an area light (`GpuLight::area`).
auto lightEmission(const component::Light& iLight, const math::Transform& iWorld) -> std::pair<float, math::vec4> {
	using Type = component::Light::Type;
	const float power = std::max(iLight.intensity, 0.f);
	const math::vec4 axis4 = iWorld() * math::vec4{1.f, 0.f, 0.f, 0.f};
	math::vec3 axis{axis4.x(), axis4.y(), axis4.z()};
	axis = axis.normSq() > 1e-12f ? axis.normalized() : math::vec3{1.f, 0.f, 0.f};
	const float radius = std::max(iLight.radius, component::g_minAreaSize);
	const math::vec2 size{std::max(iLight.size.x(), component::g_minAreaSize),
						  std::max(iLight.size.y(), component::g_minAreaSize)};
	switch (iLight.type) {
		case Type::Directional:
			return {power, {}};
		case Type::Point:
			return {power / (4.f * std::numbers::pi_v<float>), {}};
		case Type::Spot:
			return {power / std::numbers::pi_v<float>, {}};
		case Type::Rectangle:
			{
				const math::vec3 half = axis * (0.5f * size.x());
				return {renderer::getRectangleLuminance(power, size), {half.x(), half.y(), half.z(), 0.5f * size.y()}};
			}
		case Type::Disc:
			{
				const math::vec3 half = axis * radius;
				return {renderer::getDiscLuminance(power, radius), {half.x(), half.y(), half.z(), radius}};
			}
		case Type::Sphere:
			return {power / (4.f * std::numbers::pi_v<float>), {0.f, 0.f, 0.f, radius}};
	}
	return {power, {}};
}

auto toDoubleVector(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto toFloatVector(const math::vec3d& iVector) -> math::vec3 {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

// Share of the intensity of a directional light a receiver gets: the inverse square of a star, 1 otherwise.
auto starFalloff(const Entity& iLight, const component::StarLight& iSeen) -> float {
	const math::vec3 linear =
			component::getLightLinearColor(iLight) * iLight.getComponent<component::Light>().intensity;
	const float full = 0.2126f * linear.x() + 0.7152f * linear.y() + 0.0722f * linear.z();
	return iSeen.star && full > 0.f ? component::getBrightness(iSeen) / full : 1.f;
}

}// namespace

auto SceneRenderer::getSunVisibility(const math::vec3& iToSun, const float iAngularRadius) const -> float {
	if (mp_renderCamera == nullptr)
		return 1.f;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	return getSunVisibilityFrom(getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()}), iToSun,
								iAngularRadius, entt::null);
}

auto SceneRenderer::getSunVisibilityFrom(const math::vec3d& iFrom, const math::vec3& iToSun, const float iAngularRadius,
										 const entt::entity iReceiver) const -> float {
	std::array<renderer::SunOccluder, 16> occluders{};
	size_t count = 0;
	for (const auto [handle, planet]: m_scene.m_registry.view<const component::Planet>().each()) {
		if (!planet.eclipses || handle == iReceiver || count >= occluders.size())
			continue;
		occluders[count++] = {.centre = component::getPlanetFrame(m_scene, Entity{handle, &m_scene}).centre,
							  .radius = planet.settings.clamped().radius};
	}
	if (count == 0)
		return 1.f;
	return renderer::computeSunVisibility(iFrom, toDoubleVector(iToSun), static_cast<double>(iAngularRadius),
										  std::span{occluders}.first(count));
}

auto SceneRenderer::pushStarLight(const Entity& iLight, const math::vec3d& iEye, const float iIndex) -> math::vec3 {
	const auto& star = iLight.getComponent<component::Star>();
	const auto seen = component::getStarLight(iLight, iEye);
	const math::vec3 toStar = toFloatVector(seen.toLight);
	const math::vec3d world = m_scene.getEntityWorldPosition(iLight);
	const math::vec3 position = toFloatVector(world - getViewOrigin());
	// The light holds the illuminance at the eye: the shaders scale it by the square of the eye distance over theirs.
	const math::vec3 color = seen.illuminance;
	const double eyeDistance = star.referenceDistance > 0. ? (world - iEye).norm() : 0.;
	m_gpuLights.push_back({.positionRange = {position.x(), position.y(), position.z(), static_cast<float>(eyeDistance)},
						   .directionType = {-toStar.x(), -toStar.y(), -toStar.z(), 6.f},
						   .color = {color.x(), color.y(), color.z(), 0.f},
						   .spotCosines = {1.f, 1.f, -1.f, seen.angularRadius},
						   .area = {iIndex, getSunVisibility(toStar, seen.angularRadius), 0.f, 0.f}});
	return toStar * -1.f;
}

void SceneRenderer::recordLightPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	m_gpuLights.clear();
	m_starLights.clear();
	m_shadowSettings = {};
	m_shadowCandidates.clear();
	m_localCasters.clear();
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
	rendering().get3D().setExposure(renderer::Renderer3D::exposureOf(mp_renderCamera->getPostProcess().ev100));
	m_shadowCascades.count = 0;
	const component::Light* shadowLight = nullptr;
	math::vec3 shadowDirection{0.f, -1.f, 0.f};
	float shadowAngularRadius = 0.f;
	const math::vec3d eyeWorld = getViewOrigin() + toDoubleVector(eye);
	float starCount = 0.f;
	for (const auto [handle, light]: m_scene.m_registry.view<component::Light>().each()) {
		if (m_gpuLights.size() >= renderer::Renderer3D::g_maxLights)
			break;
		const Entity entity{handle, &m_scene};
		if (!light.enabled || !m_scene.isEffectivelyVisible(entity, editorMode))
			continue;
		const math::Transform world = drawnWorld(entity);
		if (light.type == component::Light::Type::Directional && entity.hasComponent<component::Star>()) {
			const auto star = pushStarLight(entity, eyeWorld, starCount);
			m_starLights.push_back(handle);
			starCount += 1.f;
			if (shadowLight == nullptr && light.castShadows) {
				shadowLight = &light;
				shadowDirection = star;
				shadowAngularRadius = m_gpuLights.back().spotCosines.w();
				m_shadowSettings.lightIndex = static_cast<int32_t>(m_gpuLights.size() - 1);
			}
			continue;
		}
		const math::vec4 forward = world() * math::vec4{0.f, 0.f, -1.f, 0.f};
		const math::vec3 direction = math::vec3{forward.x(), forward.y(), forward.z()}.normalized();
		const math::vec3& position = world.translation();
		const auto [strength, area] = lightEmission(light, world);
		const float eclipse = light.type == component::Light::Type::Directional
									  ? getSunVisibility(direction * -1.f, light.angularRadius)
									  : 1.f;
		const math::vec3 color = math::vec3{renderer::ColorEncoder::srgbToLinear(light.color.x()),
											renderer::ColorEncoder::srgbToLinear(light.color.y()),
											renderer::ColorEncoder::srgbToLinear(light.color.z())} *
								 (strength * eclipse);
		m_gpuLights.push_back(
				{.positionRange = {position.x(), position.y(), position.z(), std::max(light.range, 0.01f)},
				 .directionType = {direction.x(), direction.y(), direction.z(), static_cast<float>(light.type)},
				 .color = {color.x(), color.y(), color.z(), 0.f},
				 .spotCosines = {math::cos(light.innerAngle), math::cos(std::max(light.outerAngle, light.innerAngle)),
								 -1.f,
								 light.type == component::Light::Type::Directional
										 ? std::clamp(light.angularRadius, 0.f, component::g_maxAngularRadius)
										 : 0.f},
				 .area = area});
		if (light.castShadows && light.type != component::Light::Type::Directional) {
			const auto lightIndex = static_cast<uint32_t>(m_gpuLights.size() - 1);
			m_localCasters.resize(lightIndex + 1);
			m_localCasters[lightIndex] = {
					.position = position,
					.direction = direction,
					.outerAngle = std::max(light.outerAngle, light.innerAngle),
					.range = std::max(light.range, 0.01f),
					.resolution = rendering().getQuality().scaledShadowResolution(light.shadowResolution),
					.bias = light.shadowBias,
					.lightSize = area.w(),
					.point = light.type != component::Light::Type::Spot};
			const auto* visibility = m_scene.m_registry.try_get<component::Visibility>(handle);
			m_shadowCandidates.push_back({.lightIndex = lightIndex,
										  .distance = renderer::distanceToLightRange(eye, position, light.range),
										  .intensity = strength,
										  .gameplay = visibility != nullptr && visibility->gameplay});
		}
		if (shadowLight == nullptr && light.type == component::Light::Type::Directional && light.castShadows) {
			shadowLight = &light;
			shadowDirection = direction;
			shadowAngularRadius = std::clamp(light.angularRadius, 0.f, component::g_maxAngularRadius);
			m_shadowSettings.lightIndex = static_cast<int32_t>(m_gpuLights.size() - 1);
		}
	}
	rendering().get3D().setSceneLights(m_gpuLights);
	// The layer sun stands in for a scene that has no light at all, never for lights switched off.
	rendering().get3D().setLayerSun(m_scene.m_registry.view<component::Light>().empty());
	rendering().get3D().setEditorAmbient(editorMode ? m_scene.m_editorAmbient : math::vec3{0.f, 0.f, 0.f});
	recordLocalShadowPasses(ioGraph);
	if (shadowLight == nullptr)
		return;
	const uint32_t shadowResolution = rendering().getQuality().scaledShadowResolution(shadowLight->shadowResolution);
	m_shadowCascades = renderer::computeShadowCascades(
			*mp_renderCamera,
			{.lightDirection = shadowDirection,
			 .shadowDistance = shadowLight->shadowDistance,
			 .cascadeCount = std::min(shadowLight->cascadeCount, rendering().getQuality().maxCascades),
			 .resolution = shadowResolution,
			 .splitBlend = shadowLight->cascadeSplitBlend,
			 .splits = shadowLight->cascadeSplits});
	m_shadowSettings.cascadeCount = m_shadowCascades.count;
	m_shadowSettings.bias = shadowLight->shadowBias;
	m_shadowSettings.tanAngularRadius = math::tan(shadowAngularRadius);
	m_shadowSettings.resolution = shadowResolution;
	m_shadowSettings.viewDepthRow = mp_renderCamera->getView().row(2);
	const math::vec2ui mapSize{shadowResolution, shadowResolution};
	for (uint32_t index = 0; index < m_shadowCascades.count; ++index) {
		const auto& cascade = m_shadowCascades.cascades[index];
		const auto& lightView = cascade.camera.getView();
		const math::vec4 lightEye = inverse(lightView) * math::vec4{0.f, 0.f, 0.f, 1.f};
		m_shadowSettings.relativeViewProjections[index] =
				cascade.camera.getProjection() * renderer::cameraRelativeView(lightView);
		m_shadowSettings.origins[index] = math::vec3{lightEye.x(), lightEye.y(), lightEye.z()};
		m_shadowSettings.splitDepths[index] = cascade.splitDepth;
		m_shadowSettings.texelWorldSizes[index] = cascade.texelWorldSize;
		m_shadowSettings.depthRanges[index] = cascade.depthRange;
		m_shadowTargets[index] = ioGraph.createTarget("shadow map", Graph::TargetFormat::Depth, mapSize);
		ioGraph.addPass(
				"shadow cascade",
				[target = m_shadowTargets[index]](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(target); },
				[this, index](const Graph::PassContext&) -> void {
					renderShadowCasters(m_shadowCascades.cascades[index].camera);
					renderParticleShadows(m_shadowCascades.cascades[index].camera);
					renderVolumeShadows(m_shadowCascades.cascades[index].camera);
				});
	}
}

void SceneRenderer::recordLocalShadowPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	m_localShadows.spots.clear();
	m_localShadows.points.clear();
	m_spotShadowTargets.clear();
	m_pointFaceTargets.clear();
	m_spotShadowCameras.clear();
	m_pointShadowFaces.clear();
	if (m_shadowCandidates.empty())
		return;
	const auto budget = renderer::getLocalShadowBudget(rendering().getDevice());
	auto& spots = m_shadowCandidates;
	const auto firstPoint =
			std::ranges::stable_partition(spots, [this](const renderer::ShadowCandidate& iCandidate) -> bool {
				return !m_localCasters[iCandidate.lightIndex].point;
			});
	std::vector<renderer::ShadowCandidate> points{firstPoint.begin(), firstPoint.end()};
	spots.erase(firstPoint.begin(), firstPoint.end());
	renderer::rankShadowCandidates(spots, budget.spot);
	renderer::rankShadowCandidates(points, budget.point);

	for (const auto& candidate: spots) {
		const auto& caster = m_localCasters[candidate.lightIndex];
		const auto camera =
				renderer::computeSpotShadowCamera(caster.position, caster.direction, caster.outerAngle, caster.range);
		m_localShadows.spots.push_back(
				{.lightIndex = candidate.lightIndex,
				 .relativeViewProjection = camera.getProjection() * renderer::cameraRelativeView(camera.getView()),
				 .origin = caster.position,
				 .tanHalfAngle = math::tan(std::clamp(caster.outerAngle, 0.0175f, 1.48f)),
				 .map = nullptr,
				 .resolution = caster.resolution,
				 .bias = caster.bias});
		m_spotShadowCameras.push_back(camera);
		const auto target =
				ioGraph.createTarget("spot shadow", Graph::TargetFormat::Depth, {caster.resolution, caster.resolution});
		m_spotShadowTargets.push_back(target);
		ioGraph.addPass(
				"spot shadow", [target](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(target); },
				[this, index = m_spotShadowCameras.size() - 1](const Graph::PassContext&) -> void {
					renderShadowCasters(m_spotShadowCameras[index]);
				});
	}

	if (m_pointShadowCubes.size() < points.size())
		m_pointShadowCubes.resize(points.size());
	for (size_t index = 0; index < points.size(); ++index) {
		const auto& caster = m_localCasters[points[index].lightIndex];
		auto& cube = m_pointShadowCubes[index];
		if (!cube || cube->getFaceSize(0) != caster.resolution)
			cube = renderer::gpu::TextureCube::create(rendering().getDevice(),
													  {.size = {caster.resolution, caster.resolution},
													   .format = renderer::gpu::ImageFormat::R32F,
													   .filterMode = renderer::gpu::FilterMode::Nearest});
		if (!cube)
			continue;
		m_pointShadowFaces.push_back(renderer::computePointShadowFaces(caster.position, caster.range));
		m_localShadows.points.push_back({.lightIndex = points[index].lightIndex,
										 .depth = m_pointShadowFaces.back().depth,
										 .cube = cube,
										 .resolution = caster.resolution,
										 .bias = caster.bias,
										 .lightSize = caster.lightSize});
	}
	// The faces of every cube of one size are drawn one after the other in a single target.
	std::vector<uint32_t> faceSizes;
	for (size_t index = 0; index < m_localShadows.points.size(); ++index) {
		const uint32_t size = m_localShadows.points[index].resolution;
		const auto known = std::ranges::find(faceSizes, size);
		const bool created = known == faceSizes.end();
		if (created) {
			faceSizes.push_back(size);
			m_pointFaceTargets.push_back(
					ioGraph.createTarget("point shadow face", Graph::TargetFormat::Depth, {size, size}));
		}
		const auto target =
				m_pointFaceTargets[created ? faceSizes.size() - 1 : static_cast<size_t>(known - faceSizes.begin())];
		ioGraph.addPass(
				"point shadow", [target](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(target); },
				[this, index, target](const Graph::PassContext& iContext) -> void {
					auto* const face = iContext.getFramebuffer(target);
					const auto& shadow = m_localShadows.points[index];
					if (face == nullptr || !shadow.cube)
						return;
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						clearShadowFace(rendering(), *face);
						renderShadowCasters(m_pointShadowFaces[index].cameras[side]);
						static_cast<void>(face->copyAttachmentToCube(0, *shadow.cube, side, 0));
					}
				});
	}
}

auto SceneRenderer::recordDepthEffects(renderer::RenderGraph& ioGraph,
									   const renderer::RenderGraph::Resource iSceneColor,
									   const math::vec2ui& iFrameSize) -> renderer::RenderGraph::Resource {
	using Graph = renderer::RenderGraph;
	// A camera moving further than this in one frame jumped (a teleport, a floating-origin shift): no blur then.
	constexpr float jump = 50.f;
	m_postDepth = {};
	const auto& camera = *mp_renderCamera;
	const auto& post = camera.getPostProcess();
	const bool tracked = m_scene.status != Scene::Status::Editing && !m_drawingRenderTarget;
	std::optional<math::mat4> reprojection;
	if (tracked && post.motionBlur && !m_frameAccessibility.reducedMotion && m_previousView) {
		const math::vec4 eye = inverse(camera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
		const math::vec4 previousEye = inverse(m_previousView->view) * math::vec4{0.f, 0.f, 0.f, 1.f};
		if ((eye - previousEye).normSq() < jump * jump)
			reprojection = rendering().getPostProcess().getReprojection(
					renderer::toDeviceClipSpace(rendering().getDevice(), camera, camera.getProjection()),
					camera.getView(),
					renderer::toDeviceClipSpace(rendering().getDevice(), camera, m_previousView->projection),
					m_previousView->view);
	}
	if (tracked)
		m_previousView = PreviousView{.projection = camera.getProjection(), .view = camera.getView()};
	const size_t flares = post.lensFlare ? collectFlareSources() : 0;
	if (!post.depthOfField && !reprojection && flares == 0)
		return iSceneColor;
	// The occluder depth may be smaller than the frame: the effects take a depth of their own, the outline reuses it.
	m_postDepth = ioGraph.createTarget("post depth", Graph::TargetFormat::Depth);
	ioGraph.addPass(
			"post depth", [depth = m_postDepth](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(depth); },
			[this](const Graph::PassContext&) -> void { renderShadowCasters(*mp_renderCamera); });
	Graph::Resource color = iSceneColor;
	if (const auto focused = rendering().getPostProcess().recordDepthOfField(ioGraph, color, m_postDepth, post,
																			 camera.getProjection(), iFrameSize);
		focused.isValid())
		color = focused;
	if (reprojection) {
		if (const auto blurred = rendering().getPostProcess().recordMotionBlur(ioGraph, color, m_postDepth, post,
																			   *reprojection, iFrameSize);
			blurred.isValid())
			color = blurred;
	}
	if (flares > 0) {
		if (const auto flared = rendering().getLensFlare().recordLensFlares(
					ioGraph, color, m_postDepth, post,
					renderer::toDeviceClipSpace(rendering().getDevice(), camera, camera.getViewProjection()),
					std::span{m_flareSources.data(), flares}, iFrameSize);
			flared.isValid())
			color = flared;
	}
	return color;
}

auto SceneRenderer::collectFlareSources() -> size_t {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
	const float exposure = rendering().get3D().getExposure();
	std::array<float, renderer::LensFlare::g_maxSources> brightness{};
	size_t count = 0;
	for (const auto [handle, light]: m_scene.m_registry.view<component::Light>().each()) {
		const Entity entity{handle, &m_scene};
		if (!light.enabled || light.flare <= 0.f || !m_scene.isEffectivelyVisible(entity, editorMode))
			continue;
		const math::Transform world = drawnWorld(entity);
		const bool directional = light.type == component::Light::Type::Directional;
		renderer::LensFlareSource source{.position = world.translation(), .directional = directional, .color = {}};
		float candela = light.intensity / (4.f * std::numbers::pi_v<float>);
		float distance = (world.translation() - eye).norm();
		if (directional) {
			// A star shines from where it stands for the eye, its illuminance there.
			const auto seen = component::getStarLight(entity, getViewOrigin() + toDoubleVector(eye));
			source.position = toFloatVector(seen.toLight);
			// Dimmed by the planets that hide the disc from the eye, as its light is.
			candela =
					light.intensity * starFalloff(entity, seen) * getSunVisibility(source.position, seen.angularRadius);
			distance = 0.f;
		} else if (light.type == component::Light::Type::Spot) {
			candela = light.intensity / std::numbers::pi_v<float>;
		}
		const float value = rendering().getLensFlare().brightnessOf(candela, distance, exposure, light.flare);
		if (value <= 1e-4f)
			continue;
		const math::vec3 linear{renderer::ColorEncoder::srgbToLinear(light.color.x()),
								renderer::ColorEncoder::srgbToLinear(light.color.y()),
								renderer::ColorEncoder::srgbToLinear(light.color.z())};
		source.color = linear * value;
		size_t slot = count < brightness.size() ? count++ : brightness.size();
		if (slot == brightness.size()) {
			if (value <= brightness.back())
				continue;
			slot = brightness.size() - 1;
		}
		while (slot > 0 && brightness[slot - 1] < value) {
			brightness[slot] = brightness[slot - 1];
			m_flareSources[slot] = m_flareSources[slot - 1];
			--slot;
		}
		brightness[slot] = value;
		m_flareSources[slot] = source;
	}
	return count;
}

void SceneRenderer::readShadowTargets(renderer::RenderGraph::PassBuilder& ioBuilder) const {
	for (uint32_t index = 0; index < m_shadowSettings.cascadeCount; ++index) ioBuilder.read(m_shadowTargets[index]);
	for (const auto& target: m_spotShadowTargets) ioBuilder.read(target);
	for (const auto& target: m_pointFaceTargets) ioBuilder.read(target);
}

namespace {

struct ProbeCandidate {
	entt::entity handle;
	math::vec3 position;
	float distance;
};

}// namespace

struct SceneRenderer::ProbePassRecorder {
	using Graph = renderer::RenderGraph;

	Scene& scene;
	SceneRenderer& self;
	Graph& graph;
	std::vector<ProbeCandidate> candidates;

	[[nodiscard]] auto drawsThreeD() const -> bool {
		const auto& layers = self.rendering().getRenderStack().getLayers();
		bool drawsThreeD = false;
		for (size_t index = 0; index < layers.size() && !drawsThreeD; ++index) {
			const std::string_view type{layers[index]->getTypeKey()};
			drawsThreeD = (type == "RendererVoxel" || type == "RendererMesh") &&
						  self.layerHasContent(layers[index]->getName());
		}
		return drawsThreeD;
	}

	void collectCandidates() {
		const bool editorMode = scene.status == Scene::Status::Editing;
		const math::vec4 eye4 = inverse(self.mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
		const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
		for (const auto [handle, probe]: scene.m_registry.view<component::ReflectionProbe>().each()) {
			const Entity entity{handle, &scene};
			if (!scene.isEffectivelyVisible(entity, editorMode))
				continue;
			const math::vec3 position = self.drawnWorld(entity).translation();
			candidates.push_back(
					{.handle = handle, .position = position, .distance = distanceToProbe(eye, position, probe)});
		}
		const auto kept =
				std::min<size_t>(candidates.size(), renderer::getLocalShadowBudget(self.rendering().getDevice()).point);
		std::ranges::partial_sort(candidates, candidates.begin() + static_cast<std::ptrdiff_t>(kept),
								  [](const ProbeCandidate& iFirst, const ProbeCandidate& iSecond) -> bool {
									  return std::tuple{iFirst.distance, iFirst.handle} <
											 std::tuple{iSecond.distance, iSecond.handle};
								  });
		candidates.resize(kept);
	}

	// Create the cube of a probe when missing or of another size.
	void ensureCubes(ProbeState& ioState, const component::ReflectionProbe& iProbe) const {
		const uint32_t levels = renderer::getProbeLevelCount(iProbe.resolution);
		if (ioState.cube && ioState.cube->getFaceSize(0) == iProbe.resolution &&
			ioState.cube->getLevelCount() == levels)
			return;
		const renderer::gpu::Texture::Specification spec{.size = {iProbe.resolution, iProbe.resolution},
														 .format = renderer::gpu::ImageFormat::Rgba16F,
														 .levelCount = levels};
		ioState.cube = renderer::gpu::TextureCube::create(self.rendering().getDevice(), spec);
		ioState.capture = renderer::gpu::TextureCube::create(self.rendering().getDevice(), spec);
		ioState.captured = false;
	}

	// Handles of the probes to capture this frame: the stale ones, plus the realtime one captured the longest ago.
	[[nodiscard]] auto chooseCaptures() -> std::vector<entt::entity> {
		std::vector<entt::entity> captured;
		entt::entity realtime = entt::null;
		uint64_t realtimeFrame = std::numeric_limits<uint64_t>::max();
		for (const auto& candidate: candidates) {
			const auto& probe = scene.m_registry.get<component::ReflectionProbe>(candidate.handle);
			auto& state = self.m_probeStates[candidate.handle];
			ensureCubes(state, probe);
			if (!state.cube || !state.capture)
				continue;
			const bool stale = !state.captured || (state.position - candidate.position).normSq() > 1e-8f ||
							   state.generation != scene.m_probeGeneration || state.request != probe.captureRequest;
			if (stale)
				captured.push_back(candidate.handle);
			else if (probe.realtime && state.frame < realtimeFrame) {
				realtime = candidate.handle;
				realtimeFrame = state.frame;
			}
		}
		if (realtime != entt::null)
			captured.push_back(realtime);
		return captured;
	}

	void addCapturePass(const size_t iIndex) {
		SceneRenderer* const owner = &self;
		graph.addPass(
				"probe capture",
				[owner, iIndex](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.write(owner->m_probeCaptures[iIndex].chainTargets.front());
					owner->readShadowTargets(ioBuilder);
				},
				[owner, iIndex](const Graph::PassContext& iContext) -> void {
					const auto& probeCapture = owner->m_probeCaptures[iIndex];
					auto* const face = iContext.getFramebuffer(probeCapture.chainTargets.front());
					if (face == nullptr)
						return;
					owner->useShadowMaps(iContext);
					owner->rendering().get3D().setReflectionProbes({});
					const uint32_t size = probeCapture.cube->getFaceSize(0);
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						clearProbeFace(owner->rendering(), *face);
						owner->renderProbeFace(probeCapture.faces.cameras[side], size);
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.capture, side, 0));
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.cube, side, 0));
					}
				});
	}

	void addChainPass(const size_t iIndex, const uint32_t iLevel) {
		SceneRenderer* const owner = &self;
		graph.addPass(
				"probe chain",
				[owner, iIndex, iLevel](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.write(owner->m_probeCaptures[iIndex].chainTargets[iLevel]);
					ioBuilder.read(owner->m_probeCaptures[iIndex].chainTargets[iLevel - 1]);
				},
				[owner, iIndex, iLevel](const Graph::PassContext& iContext) -> void {
					const auto& probeCapture = owner->m_probeCaptures[iIndex];
					auto* const face = iContext.getFramebuffer(probeCapture.chainTargets[iLevel]);
					if (face == nullptr)
						return;
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						owner->rendering().getReflectionProbes().drawDownsampledFace(probeCapture.capture, side,
																					 iLevel);
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.capture, side, iLevel));
					}
				});
	}

	void addFilterPass(const size_t iIndex, const uint32_t iLevel) {
		SceneRenderer* const owner = &self;
		graph.addPass(
				"probe filter",
				[owner, iIndex, iLevel](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.write(owner->m_probeCaptures[iIndex].filterTargets[iLevel - 1]);
					ioBuilder.read(owner->m_probeCaptures[iIndex].chainTargets.back());
				},
				[owner, iIndex, iLevel](const Graph::PassContext& iContext) -> void {
					const auto& probeCapture = owner->m_probeCaptures[iIndex];
					auto* const face = iContext.getFramebuffer(probeCapture.filterTargets[iLevel - 1]);
					if (face == nullptr)
						return;
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						owner->rendering().getReflectionProbes().drawFilteredFace(probeCapture.capture, side, iLevel);
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.cube, side, iLevel));
					}
				});
	}

	void recordCapture(const entt::entity iHandle, const float iExposure) {
		const auto& probe = scene.m_registry.get<component::ReflectionProbe>(iHandle);
		auto& state = self.m_probeStates[iHandle];
		const auto found = std::ranges::find(candidates, iHandle, &ProbeCandidate::handle);
		state.position = found->position;
		state.captureExposure = iExposure;
		state.generation = scene.m_probeGeneration;
		state.request = probe.captureRequest;
		state.frame = self.m_probeFrame;
		state.captured = true;
		++self.m_probeCaptureCount;
		ProbeCapture capture{.cube = state.cube,
							 .capture = state.capture,
							 .faces = renderer::computePointShadowFaces(state.position, g_probeFar),
							 .chainTargets = {},
							 .filterTargets = {}};
		const uint32_t levels = state.cube->getLevelCount();
		for (uint32_t level = 0; level < levels; ++level) {
			const uint32_t size = state.cube->getFaceSize(level);
			capture.chainTargets.push_back(graph.createTarget(level == 0 ? "probe capture" : "probe chain",
															  Graph::TargetFormat::Linear, {size, size}));
			if (level > 0)
				capture.filterTargets.push_back(
						graph.createTarget("probe filter", Graph::TargetFormat::Linear, {size, size}));
		}
		self.m_probeCaptures.push_back(std::move(capture));
		const size_t index = self.m_probeCaptures.size() - 1;
		addCapturePass(index);
		for (uint32_t level = 1; level < levels; ++level) addChainPass(index, level);
		for (uint32_t level = 1; level < levels; ++level) addFilterPass(index, level);
	}

	void publishProbeData() {
		for (const auto& candidate: candidates) {
			const auto& probe = scene.m_registry.get<component::ReflectionProbe>(candidate.handle);
			const auto& state = self.m_probeStates[candidate.handle];
			if (!state.cube || !state.captured)
				continue;
			const bool sphere = probe.shape == component::ReflectionProbe::Shape::Sphere;
			self.m_probeData.push_back({.position = state.position,
										.extents = probe.extents,
										.sphereRadius = sphere ? std::max(probe.radius, 0.01f) : 0.f,
										.blendDistance = probe.blendDistance,
										.parallax = probe.parallax,
										.intensity = probe.intensity,
										.captureExposure = state.captureExposure,
										.cube = state.cube});
		}
	}
};

void SceneRenderer::recordReflectionProbePasses(renderer::RenderGraph& ioGraph) {
	m_probeData.clear();
	m_probeCaptures.clear();
	std::erase_if(m_probeStates, [this](const auto& iEntry) -> bool {
		return !m_scene.m_registry.valid(iEntry.first) ||
			   !m_scene.m_registry.all_of<component::ReflectionProbe>(iEntry.first);
	});
	if (!rendering().getReflectionProbes().isReady())
		return;
	ProbePassRecorder recorder{.scene = m_scene, .self = *this, .graph = ioGraph, .candidates = {}};
	if (!recorder.drawsThreeD())
		return;
	recorder.collectCandidates();
	++m_probeFrame;
	const float exposure = rendering().get3D().getExposure();
	for (const auto handle: recorder.chooseCaptures()) recorder.recordCapture(handle, exposure);
	recorder.publishProbeData();
}

void SceneRenderer::renderProbeFace(const renderer::Camera& iCamera, const uint32_t iFaceSize) {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	if (m_drawsSky) {
		rendering().get3D().beginScene(iCamera);
		rendering().get3D().drawSky();
		rendering().get3D().endScene();
	}
	const auto& layers = rendering().getRenderStack().getLayers();
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		const std::string_view type{layer->getTypeKey()};
		if ((type != "RendererVoxel" && type != "RendererMesh") || !layerHasContent(layer->getName()))
			continue;
		layer->setViewport({iFaceSize, iFaceSize});
		layer->onBeginFrame(rendering(), iCamera);
		m_currentLayerName = layer->getName();
		m_currentLayerIsFirst = index == 0;
		mp_currentLayer = layer.get();
		if (type == "RendererVoxel")
			renderVoxelWorlds(editorMode);
		else
			renderMeshes(editorMode);
		layer->onEndFrame(rendering());
	}
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
}

void SceneRenderer::recordOcclusionPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	m_occlusionToken = {};
	m_occluderDepth = {};
	const auto& layers = rendering().getRenderStack().getLayers();
	float scale = 0.f;
	for (const auto& layer: layers) {
		const auto* meshLayer = dynamic_cast<const renderer::RendererMeshLayer*>(layer.get());
		if (meshLayer != nullptr && meshLayer->getConfig().occlusionCulling && layerHasContent(meshLayer->getName()))
			scale = std::max(scale, meshLayer->getConfig().occlusionScale);
	}
	if (scale <= 0.f)
		return;
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const math::vec2ui size{std::max(1u, static_cast<uint32_t>(static_cast<float>(frameSize.x()) * scale)),
							std::max(1u, static_cast<uint32_t>(static_cast<float>(frameSize.y()) * scale))};
	const Graph::Resource depth = ioGraph.createTarget("occluder depth", Graph::TargetFormat::Depth, size);
	m_occluderDepth = depth;
	ioGraph.addPass(
			"occluder depth", [depth](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(depth); },
			[this](const Graph::PassContext&) -> void { renderShadowCasters(*mp_renderCamera); });
	// The pyramid lives outside the graph: the 3D passes read this token target so the graph keeps and orders it.
	m_occlusionToken = ioGraph.createTarget("occlusion pyramid", Graph::TargetFormat::Depth, {1, 1});
	ioGraph.addPass(
			"occlusion pyramid",
			[depth, token = m_occlusionToken](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(depth);
				ioBuilder.write(token);
			},
			[this, depth, size](const Graph::PassContext& iContext) -> void {
				rendering().getMesh().buildOcclusion(iContext.getTexture(depth), size,
													 renderer::toDeviceClipSpace(rendering().getDevice(),
																				 *mp_renderCamera,
																				 mp_renderCamera->getViewProjection()));
			});
}

auto SceneRenderer::getEnvironmentBodies(const component::Environment& iEnvironment, const Entity& iEntity,
										 const float iIntensity) const -> renderer::SkyBodies {
	if ((iEnvironment.sunDisc <= 0.f && iEnvironment.stars <= 0.f) || iIntensity <= 0.f)
		return {};
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	// The sun of the first planet with an atmosphere; an entity without a planet gives the brightest directional light.
	Entity sunOwner = iEntity;
	for (const auto [handle, planet]: m_scene.m_registry.view<component::Planet>().each()) {
		if (planet.settings.atmosphere && m_scene.isEffectivelyVisible(Entity{handle, &m_scene}, editorMode)) {
			sunOwner = Entity{handle, &m_scene};
			break;
		}
	}
	renderer::SkyBodies bodies;
	bodies.everywhere = true;
	bodies.starRadiance = iEnvironment.stars;
	const Entity sun = component::getPlanetSun(sunOwner, editorMode);
	if (!sun || iEnvironment.sunDisc <= 0.f) {
		bodies.discRadius = 0.f;
		return bodies;
	}
	const auto& light = sun.getComponent<component::Light>();
	const math::vec4 eye4 = mp_renderCamera != nullptr
									? inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f}
									: math::vec4{0.f, 0.f, 0.f, 1.f};
	const auto seen =
			component::getStarLight(sun, getViewOrigin() + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()}));
	bodies.sunDirection = toFloatVector(seen.toLight);
	bodies.discRadius = iEnvironment.sunDisc * 0.5f * std::numbers::pi_v<float> / 180.f;
	// The disc radiance gives the illuminance of the light over its solid angle, against the luminance of the sky.
	const float solidAngle = std::numbers::pi_v<float> * bodies.discRadius * bodies.discRadius;
	bodies.sunRadiance = light.intensity * starFalloff(sun, seen) *
						 getSunVisibility(bodies.sunDirection, seen.angularRadius) / (solidAngle * iIntensity);
	return bodies;
}

void SceneRenderer::recordEnvironmentPass(renderer::RenderGraph& ioGraph,
										  const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const component::Environment* environment = nullptr;
	const component::ProceduralSky* sky = nullptr;
	Entity environmentEntity;
	m_drawsSky = false;
	for (const auto [handle, candidate]: m_scene.m_registry.view<component::Environment>().each()) {
		if (m_scene.isEffectivelyVisible(Entity{handle, &m_scene}, editorMode)) {
			environment = &candidate;
			environmentEntity = Entity{handle, &m_scene};
			if (const auto* procedural = m_scene.m_registry.try_get<component::ProceduralSky>(handle);
				procedural != nullptr && procedural->enabled)
				sky = procedural;
			break;
		}
	}
	if (environment == nullptr) {
		rendering().get3D().setEnvironment({});
		return;
	}
	const auto& color = environment->ambient;
	renderer::EnvironmentLighting constantSky;
	constantSky.intensity = std::max(environment->intensity, 0.f) * m_scene.getSkyBlend();
	constantSky.ambient =
			math::vec3{renderer::ColorEncoder::srgbToLinear(color.x()), renderer::ColorEncoder::srgbToLinear(color.y()),
					   renderer::ColorEncoder::srgbToLinear(color.z())};
	auto& state = m_environment;
	if (sky != nullptr) {
		requestProceduralSky(*sky);
	} else if (environment->hdri.empty()) {
		m_environment = {};
		rendering().get3D().setEnvironment(constantSky);
		return;
	} else if (state.procedural || state.hdri != environment->hdri) {
		state = {};
		state.hdri = environment->hdri;
		const auto key = app::Application::instanced() ? environmentKey(rendering(), state.hdri, false, state.skyKey)
													   : std::string{};
		auto [result, task, loading] = requestEnvironment(
				key,
				[path = state.hdri, levels = environmentLevelCount(rendering())](
						const std::function<bool()>& iCancelled) -> std::optional<renderer::EnvironmentMap> {
					if (const auto image = renderer::loadHdrAsset(path); image)
						return renderer::EnvironmentMap::build(*image, levels, 64, iCancelled);
					return std::nullopt;
				});
		state.result = std::move(result);
		state.task = task;
		state.loading = loading;
	}
	if (state.loading && app::Application::instanced() &&
		app::Application::get().getTaskScheduler().isTaskFinished(state.task))
		state.loading = false;
	if (!state.loading && state.result && state.result->has_value()) {
		const auto& map = **state.result;
		state.lighting.levelCount = static_cast<uint32_t>(std::min(map.levels.size(), state.lighting.levels.size()));
		for (uint32_t level = 0; level < state.lighting.levelCount; ++level) {
			const auto& image = map.levels[level];
			std::vector<float> pixels;
			pixels.reserve(image.pixels.size() * 4);
			for (const auto& pixel: image.pixels) pixels.insert(pixels.end(), {pixel.x(), pixel.y(), pixel.z(), 1.f});
			auto texture = renderer::gpu::Texture2D::create(
					rendering().getDevice(),
					renderer::gpu::Texture2D::Specification{.size = image.size,
															.format = renderer::gpu::ImageFormat::Rgba32F});
			texture->setData(pixels.data(), static_cast<uint32_t>(pixels.size() * sizeof(float)));
			state.lighting.levels[level] = std::move(texture);
		}
		state.lighting.irradiance = map.irradiance;
		if (app::Application::instanced())
			keepEnvironment(environmentKey(rendering(), state.hdri, state.procedural, state.skyKey), state.result);
		state.result.reset();
		m_scene.requestReflectionProbeCapture();
	}
	if (state.lighting.levelCount == 0) {
		rendering().get3D().setEnvironment(constantSky);
		return;
	}
	state.lighting.intensity = std::max(environment->intensity, 0.f) * m_scene.getSkyBlend();
	state.lighting.rotation = environment->rotation;
	state.lighting.bodies = sky != nullptr
									? renderer::skyBodiesOf({.sunDirection = sky->sunDirection,
															 .nightBrightness = sky->nightBrightness,
															 .stars = sky->stars,
															 .discSize = sky->discSize})
									: getEnvironmentBodies(*environment, environmentEntity, state.lighting.intensity);
	state.lighting.filteredSky = environment->filterSky;
	rendering().get3D().setEnvironment(state.lighting);
	if (!environment->showSky)
		return;
	m_drawsSky = true;
	ioGraph.addPass(
			"environment sky", [iSceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iSceneColor); },
			[this](const Graph::PassContext&) -> void {
				rendering().get3D().beginScene(*mp_renderCamera);
				rendering().get3D().drawSky();
				rendering().get3D().endScene();
			});
}

void SceneRenderer::requestProceduralSky(const component::ProceduralSky& iSky) {
	auto& state = m_environment;
	if (!state.procedural) {
		state = {};
		state.procedural = true;
	}
	if (state.loading)
		return;
	const auto quantise = [](const float iValue, const float iStep) -> float { return std::round(iValue / iStep); };
	constexpr float directionStep = 0.008f;
	constexpr float valueStep = 0.002f;
	const std::array<float, 16> key{quantise(iSky.sunDirection.x(), directionStep),
									quantise(iSky.sunDirection.y(), directionStep),
									quantise(iSky.sunDirection.z(), directionStep),
									quantise(iSky.turbidity, valueStep),
									quantise(iSky.groundColor.x(), valueStep),
									quantise(iSky.groundColor.y(), valueStep),
									quantise(iSky.groundColor.z(), valueStep),
									quantise(iSky.nightColor.x(), valueStep),
									quantise(iSky.nightColor.y(), valueStep),
									quantise(iSky.nightColor.z(), valueStep),
									quantise(iSky.nightBrightness, valueStep * 0.01f),
									quantise(iSky.stars, valueStep),
									quantise(iSky.discSize, valueStep),
									static_cast<float>(iSky.resolution),
									1.f,
									0.f};
	if (state.levelsReady() && key == state.skyKey)
		return;
	state.skyKey = key;
	const auto linear = [](const math::vec3& iColor) -> math::vec3 {
		return {renderer::ColorEncoder::srgbToLinear(iColor.x()), renderer::ColorEncoder::srgbToLinear(iColor.y()),
				renderer::ColorEncoder::srgbToLinear(iColor.z())};
	};
	const renderer::SkyParameters parameters{.sunDirection = iSky.sunDirection,
											 .turbidity = iSky.turbidity,
											 .groundColor = linear(iSky.groundColor),
											 .nightColor = linear(iSky.nightColor),
											 .nightBrightness = iSky.nightBrightness,
											 .stars = iSky.stars,
											 .discSize = iSky.discSize};
	const uint32_t levels = environmentLevelCount(rendering());
	const uint32_t width = levels == 1 ? std::min(iSky.resolution, g_headlessSkyWidth) : iSky.resolution;
	const math::vec2ui size{width, std::max(width / 2, 1u)};
	auto [result, task, loading] = requestEnvironment(
			environmentKey(rendering(), {}, true, key),
			[parameters, size,
			 levels](const std::function<bool()>& iCancelled) -> std::optional<renderer::EnvironmentMap> {
				return renderer::EnvironmentMap::build(renderer::renderProceduralSky(parameters, size), levels, 64,
													   iCancelled);
			});
	state.result = std::move(result);
	state.task = task;
	state.loading = loading;
}

void SceneRenderer::useShadowMaps(const renderer::RenderGraph::PassContext& iContext) {
	rendering().get3D().setReflectionProbes(m_probeData);
	if (!m_localShadows.spots.empty() || !m_localShadows.points.empty()) {
		for (size_t index = 0; index < m_localShadows.spots.size(); ++index)
			m_localShadows.spots[index].map = iContext.getTexture(m_spotShadowTargets[index]);
		rendering().get3D().setLocalShadows(m_localShadows);
	}
	if (m_shadowSettings.cascadeCount == 0)
		return;
	for (uint32_t index = 0; index < m_shadowSettings.cascadeCount; ++index)
		m_shadowSettings.maps[index] = iContext.getTexture(m_shadowTargets[index]);
	rendering().get3D().setShadow(m_shadowSettings);
}

void SceneRenderer::recordOutlinePasses(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iTarget) {
	using Graph = renderer::RenderGraph;
	std::vector<Scene::Outline> wanted;
	if (m_scene.m_outline)
		wanted.push_back(*m_scene.m_outline);
	wanted.insert(wanted.end(), m_scene.m_outlines.begin(), m_scene.m_outlines.end());
	const auto meshes = m_scene.m_registry.view<component::MeshRenderer>();
	std::vector<std::pair<entt::entity, math::vec4>> drawn;
	for (const auto& outline: wanted) {
		const Entity root = m_scene.findEntityByUUID(outline.root);
		if (!root)
			continue;
		const auto rootHandle = static_cast<entt::entity>(root);
		if (std::ranges::none_of(meshes,
								 [&](const auto iHandle) -> bool { return m_scene.isInSubtree(iHandle, rootHandle); }))
			continue;
		drawn.emplace_back(rootHandle, outline.color);
	}
	if (drawn.empty())
		return;
	// The occluder depth of the frame, when the occlusion culling made one, spares a depth pass of the whole scene.
	const Graph::Resource known = m_postDepth.isValid() ? m_postDepth : m_occluderDepth;
	const bool reuse = known.isValid();
	const Graph::Resource depth =
			reuse ? known : ioGraph.createTarget("outline scene depth", Graph::TargetFormat::Depth);
	if (!reuse)
		ioGraph.addPass(
				"outline scene depth", [depth](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(depth); },
				[this](const Graph::PassContext&) -> void { renderShadowCasters(*mp_renderCamera); });
	for (const auto& [rootHandle, color]: drawn) {
		const Graph::Resource mask = ioGraph.createTarget("outline mask", Graph::TargetFormat::Depth);
		ioGraph.addPass(
				"outline mask", [mask](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(mask); },
				[this, rootHandle](const Graph::PassContext&) -> void {
					m_meshFilterRoot = rootHandle;
					renderShadowCasters(*mp_renderCamera, true);
					m_meshFilterRoot = entt::null;
				});
		ioGraph.addPass(
				"outline",
				[mask, depth, iTarget](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(mask);
					ioBuilder.read(depth);
					ioBuilder.write(iTarget);
				},
				[this, mask, depth, color](const Graph::PassContext& iContext) -> void {
					rendering().getOutline().draw({.mask = iContext.getTexture(mask),
												   .sceneDepth = iContext.getTexture(depth),
												   .color = color,
												   .frameSize = iContext.getSize()});
				});
	}
}

void SceneRenderer::renderShadowCasters(const renderer::Camera& iCamera, const bool iMeshesOnly) {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	rendering().get3D().setShadowPass(true);
	const auto& layers = rendering().getRenderStack().getLayers();
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		const std::string_view type{layer->getTypeKey()};
		if ((type != "RendererVoxel" && type != "RendererMesh") || (iMeshesOnly && type != "RendererMesh") ||
			!layerHasContent(layer->getName()))
			continue;
		layer->onBeginFrame(rendering(), iCamera);
		m_currentLayerName = layer->getName();
		m_currentLayerIsFirst = index == 0;
		mp_currentLayer = layer.get();
		if (type == "RendererVoxel")
			renderVoxelWorlds(editorMode);
		else
			renderMeshes(editorMode);
		layer->onEndFrame(rendering());
	}
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
	rendering().get3D().setShadowPass(false);
}

void SceneRenderer::renderParticleShadows(const renderer::Camera& iCamera) {
	const auto view = m_scene.m_registry.view<component::ParticleEmitter>();
	const auto casts = [&view](const entt::entity iHandle) -> bool {
		const auto& emitter = view.get<component::ParticleEmitter>(iHandle);
		return emitter.m_slot.system && emitter.settings.castShadows &&
			   emitter.settings.blend == renderer::ParticleBlend::Alpha;
	};
	if (std::ranges::none_of(view, casts) || !rendering().getParticles().isReady())
		return;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	rendering().get3D().setShadowPass(true);
	rendering().getParticles().beginScene(iCamera);
	for (const auto handle: view) {
		const Entity entity{handle, &m_scene};
		if (!casts(handle) || !m_scene.isEffectivelyVisible(entity, editorMode))
			continue;
		const auto& emitter = view.get<component::ParticleEmitter>(handle);
		rendering().getParticles().drawSystem(*emitter.m_slot.system, emitter.settings, -1);
	}
	rendering().getParticles().endScene();
	rendering().get3D().setShadowPass(false);
}

void SceneRenderer::renderVolumeShadows(const renderer::Camera& iCamera) {
	const auto view = m_scene.m_registry.view<component::Transform, component::Volume>();
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const auto casts = [this, &view, editorMode](const entt::entity iHandle) -> bool {
		const auto& volume = view.get<component::Volume>(iHandle);
		return volume.enabled && volume.castShadows &&
			   m_scene.isEffectivelyVisible(Entity{iHandle, &m_scene}, editorMode);
	};
	if (std::ranges::none_of(view, casts))
		return;
	auto& pass = rendering().getVolume();
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_scene.m_viewportSize;
	const math::mat4 inverseViewProjection =
			inverse(renderer::toDeviceClipSpace(rendering().getDevice(), iCamera, iCamera.getViewProjection()));
	pass.setSteps(rendering().getQuality().clamped().volumeSteps);
	pass.begin(nullptr, inverseViewProjection, math::vec3{0.f, 0.f, 0.f}, frameSize);
	for (const auto handle: view) {
		if (!casts(handle))
			continue;
		const auto& volume = view.get<component::Volume>(handle);
		pass.queue({.look = &volume.look,
					.model = drawnWorld(Entity{handle, &m_scene})(),
					.noiseOffset = volume.m_runtime.drift,
					.texture = volume.texture,
					.grid = volume.m_runtime.grid.get(),
					.entityId = -1});
	}
	pass.flushShadows();
}

}// namespace owl::scene::render
