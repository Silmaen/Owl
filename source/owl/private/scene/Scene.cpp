/**
 * @file Scene.cpp
 * @author Silmaen
 * @date 22/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "SceneAudio.h"
#include "math/elementaryFunctions.h"

#include "scene/Scene.h"

#include "data/voxel/TerrainGenerator.h"
#include "math/Frustum.h"
#include "platform/FileUtils.h"
#include "renderer/AreaLights.h"
#include "renderer/BackgroundRenderer.h"
#include "renderer/CameraOrtho.h"
#include "renderer/ClipSpace.h"
#include "renderer/ColorEncoder.h"
#include "renderer/ColorVision.h"
#include "renderer/IsometricObjects.h"
#include "renderer/MaterialLibrary.h"
#include "renderer/MeshCache.h"
#include "renderer/OutlinePass.h"
#include "renderer/PixelArt.h"
#include "renderer/PostProcess.h"
#include "renderer/ProceduralSky.h"
#include "renderer/ReflectionProbes.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2D.h"
#include "renderer/Renderer2DLayer.h"
#include "renderer/RendererIsometric.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererMesh.h"
#include "renderer/RendererMeshLayer.h"
#include "renderer/RendererParticles.h"
#include "renderer/RendererPlanet.h"
#include "renderer/RendererPlanetLayer.h"
#include "renderer/RendererRaycast.h"
#include "renderer/RendererRaycastLayer.h"
#include "renderer/RendererTilemap.h"
#include "renderer/RendererVoxel.h"
#include "renderer/gpu/Framebuffer.h"
#include "renderer/gpu/RenderCommand.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/utils/Billboards.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/WorldStreamer.h"
#include "scene/nav/NavDebugDraw.h"
#include "scene/nav/NavWorld.h"
#include "systems/EngineSystems.h"

#include "ScriptLoader.h"
#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "data/voxel/Chunk.h"
#include "input/Input.h"
#include "physics/PhysicCommand.h"
#include "scene/HudLibrary.h"
#include "scene/HudTheme.h"
#include "scene/HudThemeLibrary.h"
#include "scene/ScreenTransition.h"
#include "scene/component/components.h"
#include "scene/ui/HudPass.h"
#include "script/ScriptEngine.h"
#include "script/ScriptInstance.h"
#include "sound/SoundCommand.h"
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

namespace owl::scene {

// One worker-generated chunk (entity id, coord, parameters it was generated with, filled chunk) awaiting installation.
struct CompletedVoxelChunk {
	int entityId;
	math::vec3i coord;
	data::voxel::TerrainParams params;
	shared<data::voxel::Chunk> chunk;
};

// Async voxel generation sink: workers push completed chunks under the mutex, the main thread drains them.
struct VoxelStreamState {
	std::mutex mutex;
	std::vector<CompletedVoxelChunk> completed;
};

namespace {

template<typename T, typename Pred>
auto anyInView(const entt::registry& iRegistry, Pred&& iPredicate) -> bool {
	return std::ranges::any_of(iRegistry.view<T>(), [&](const entt::entity e) -> bool { return iPredicate(e); });
}

auto isWorldLayerType(const std::string_view iType) -> bool {
	return iType == "RendererVoxel" || iType == "RendererMesh" || iType == "RendererParticles" ||
		   iType == "RendererPlanet";
}

// Clear a shadow target between two faces drawn into it: depth to the far plane, no entity.
void clearShadowFace(renderer::gpu::Framebuffer& ioTarget) {
	const math::vec4 clearColor = renderer::gpu::RenderCommand::getClearColor();
	renderer::gpu::RenderCommand::setClearColor(
			{renderer::g_farDepth, renderer::g_farDepth, renderer::g_farDepth, renderer::g_farDepth});
	renderer::gpu::RenderCommand::clear();
	renderer::gpu::RenderCommand::setClearColor(clearColor);
	ioTarget.clearAttachment(1, -1);
}

// Clear a probe face between two faces drawn into it, as the graph clears a linear target.
void clearProbeFace(renderer::gpu::Framebuffer& ioTarget) {
	const math::vec4 clearColor = renderer::gpu::RenderCommand::getClearColor();
	renderer::gpu::RenderCommand::setClearColor({renderer::ColorEncoder::srgbToLinear(clearColor.r()),
												 renderer::ColorEncoder::srgbToLinear(clearColor.g()),
												 renderer::ColorEncoder::srgbToLinear(clearColor.b()), clearColor.a()});
	renderer::gpu::RenderCommand::clear();
	renderer::gpu::RenderCommand::setClearColor(clearColor);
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

// Entities of one chunk handed to a worker: below it the dispatch costs more than the work it spreads.
constexpr size_t g_ParallelChunkEntities = 1024;

// Roots below which the subtrees are too few to share between workers.
constexpr size_t g_ParallelMinRoots = 16;

// Largest procedural sky rendered for the Null backend, which never samples it.
constexpr uint32_t g_headlessSkyWidth = 64;

// Prefiltered levels an environment builds: the Null backend never samples the GGX ones (a CPU minute in Debug).
auto environmentLevelCount() -> uint32_t {
	return renderer::gpu::RenderCommand::getApi() == renderer::gpu::RenderAPI::Type::Null ? 1u : 6u;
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
auto environmentKey(const std::filesystem::path& iHdri, const bool iProcedural, const std::array<float, 16>& iSky)
		-> std::string {
	std::string key = std::format("{}:", environmentLevelCount());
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

void copyCopiableComponents(Entity& oDst, const Entity& iSrc) {
	for (const auto& desc: ComponentRegistry::getAll())
		if (desc.copiable)
			desc.copy(oDst, iSrc);
}

// A world-space string takes its em height from the Y scale: the X scale does not squeeze the glyphs.
auto uniformTextTransform(math::Transform iTransform) -> math::Transform {
	iTransform.scale().x() = std::copysign(iTransform.scale().y(), iTransform.scale().x());
	return iTransform;
}

auto collectSubtree(const Scene& iScene, const Entity& iRoot) -> std::vector<Entity> {
	std::vector<Entity> subtree{iRoot};
	for (size_t i = 0; i < subtree.size(); ++i) {
		for (const auto childId: subtree[i].getComponent<component::Hierarchy>().childrenIds) {
			if (const Entity child = iScene.findEntityByUUID(childId); child)
				subtree.push_back(child);
		}
	}
	return subtree;
}

void releaseLuaScript(entt::registry& ioRegistry, const entt::entity iEntity) {
	// Taken out first: `on_destroy` may grow the storages and move the component.
	if (const auto instance = std::move(ioRegistry.get<component::LuaScript>(iEntity).instance);
		instance && instance->isValid())
		instance->onDestroy();
}

void releaseNativeScript(entt::registry& ioRegistry, const entt::entity iEntity) {
	if (auto& nsc = ioRegistry.get<component::NativeScript>(iEntity); nsc.instance != nullptr) {
		nsc.instance->onDestroy();
		if (nsc.destroyScript != nullptr)
			nsc.destroyScript(&nsc);
		nsc.instance = nullptr;
	}
}

void releaseSoundSource(entt::registry& ioRegistry, const entt::entity iEntity) {
	auto& soundComp = ioRegistry.get<component::SoundSource>(iEntity).sound;
	if (soundComp.runtimeHandle != sound::invalidSoundHandle)
		sound::SoundCommand::stop(soundComp.runtimeHandle);
	soundComp.runtimeHandle = sound::invalidSoundHandle;
}

void releaseAdaptiveMusic(entt::registry& ioRegistry, const entt::entity iEntity) {
	auto& music = ioRegistry.get<component::AdaptiveMusic>(iEntity);
	if (auto* mixer = sound::SoundCommand::getMixer(); music.runtimePlayer && mixer != nullptr)
		music.runtimePlayer->stop(*mixer, 0.f);
	music.runtimePlayer.reset();
}

void releaseRuntimeResources(const Entity& iEntity) {
	auto& registry = iEntity.getScene()->registry;
	const auto handle = static_cast<entt::entity>(iEntity);
	if (registry.all_of<component::LuaScript>(handle))
		releaseLuaScript(registry, handle);
	if (registry.all_of<component::NativeScript>(handle))
		releaseNativeScript(registry, handle);
	physics::PhysicCommand::destroyBody(iEntity);
	if (registry.all_of<component::SoundSource>(handle))
		releaseSoundSource(registry, handle);
	if (registry.all_of<component::AdaptiveMusic>(handle))
		releaseAdaptiveMusic(registry, handle);
}

void connectRuntimeHooks(entt::registry& ioRegistry) {
	ioRegistry.on_destroy<component::LuaScript>().connect<&releaseLuaScript>();
	ioRegistry.on_destroy<component::NativeScript>().connect<&releaseNativeScript>();
	ioRegistry.on_destroy<component::SoundSource>().connect<&releaseSoundSource>();
	ioRegistry.on_destroy<component::AdaptiveMusic>().connect<&releaseAdaptiveMusic>();
}

void disconnectRuntimeHooks(entt::registry& ioRegistry) {
	ioRegistry.on_destroy<component::LuaScript>().disconnect<&releaseLuaScript>();
	ioRegistry.on_destroy<component::NativeScript>().disconnect<&releaseNativeScript>();
	ioRegistry.on_destroy<component::SoundSource>().disconnect<&releaseSoundSource>();
	ioRegistry.on_destroy<component::AdaptiveMusic>().disconnect<&releaseAdaptiveMusic>();
}

// Entities drawn only by one layer type: a tagged one on its layer, an untagged one on the first layer of the type.
auto isRoutedToLayer(const Entity& iEntity, const std::string& iLayerName, const std::string_view iTypeKey) -> bool {
	if (iEntity.hasComponent<component::RendererTag>())
		return iEntity.getComponent<component::RendererTag>().rendererName == iLayerName;
	for (const auto& layer: renderer::Renderer::getRenderStack().getLayers()) {
		if (std::string_view{layer->getTypeKey()} == iTypeKey)
			return layer->getName() == iLayerName;
	}
	return false;
}

// Particles and trails draw only on a particle layer: untagged ones go to the first one of the stack.
auto isEffectOfLayer(const Entity& iEntity, const std::string& iLayerName) -> bool {
	return isRoutedToLayer(iEntity, iLayerName, "RendererParticles");
}

// Planets draw only on a planet layer: untagged ones go to the first one of the stack.
auto isPlanetOfLayer(const Entity& iEntity, const std::string& iLayerName) -> bool {
	return isRoutedToLayer(iEntity, iLayerName, "RendererPlanet");
}

auto hasPlanetLayer() -> bool {
	return std::ranges::any_of(renderer::Renderer::getRenderStack().getLayers(), [](const auto& iLayer) -> bool {
		return std::string_view{iLayer->getTypeKey()} == "RendererPlanet";
	});
}

auto toDoubleVector(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

}// namespace

Scene::Scene()
	: m_systems{SystemSchedule::getDefault()},
	  mp_engineContext{app::Application::instanced() ? &app::Application::get().getEngineContext() : nullptr},
	  mp_taskScheduler{app::Application::instanced() ? &app::Application::get().getTaskScheduler() : nullptr} {
	registry.on_construct<component::Transform>().connect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_destroy<component::Transform>().connect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_construct<component::Hierarchy>().connect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_destroy<component::Hierarchy>().connect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_construct<component::SpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_update<component::SpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_destroy<component::SpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_construct<component::AnimatedSpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_update<component::AnimatedSpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_destroy<component::AnimatedSpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_construct<component::MeshRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_update<component::MeshRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_destroy<component::MeshRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
}

Scene::~Scene() {
	registry.on_construct<component::Transform>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_destroy<component::Transform>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_construct<component::Hierarchy>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_destroy<component::Hierarchy>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	registry.on_construct<component::SpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_update<component::SpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_destroy<component::SpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_construct<component::AnimatedSpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_update<component::AnimatedSpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_destroy<component::AnimatedSpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_construct<component::MeshRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_update<component::MeshRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	registry.on_destroy<component::MeshRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	disconnectRuntimeHooks(registry);
	physics::PhysicCommand::destroy(*this);
}

auto Scene::getNavigation() const -> nav::NavWorld& {
	if (m_navigation == nullptr)
		m_navigation = mkUniq<nav::NavWorld>();
	return *m_navigation;
}

auto Scene::copy(const shared<Scene>& iOther) -> shared<Scene> {
	shared<Scene> newScene = mkShared<Scene>();

	newScene->m_viewportSize = iOther->m_viewportSize;
	newScene->m_gameState = iOther->m_gameState;
	newScene->m_enabledRenderers = iOther->m_enabledRenderers;
	newScene->m_physicsSettings = iOther->m_physicsSettings;
	newScene->m_floatingOriginSettings = iOther->m_floatingOriginSettings;
	newScene->m_mixSettings = iOther->m_mixSettings;
	newScene->m_worldPartitionSettings = iOther->m_worldPartitionSettings;
	newScene->m_worldOrigin = iOther->m_worldOrigin;
	newScene->m_randomSeed = iOther->m_randomSeed;
	newScene->m_hudPath = iOther->m_hudPath;
	newScene->m_hudThemePath = iOther->m_hudThemePath;
	newScene->m_sceneScript = iOther->m_sceneScript;
	newScene->m_documentKind = iOther->m_documentKind;
	newScene->m_simulationClock.setSettings(iOther->m_simulationClock.getSettings());
	newScene->m_systems = iOther->m_systems;
	newScene->mp_engineContext = iOther->mp_engineContext;
	newScene->mp_taskScheduler = iOther->mp_taskScheduler;
	newScene->m_parallelMinEntities = iOther->m_parallelMinEntities;

	auto& srcSceneRegistry = iOther->registry;
	auto& dstSceneRegistry = newScene->registry;
	std::unordered_map<core::UUID, entt::entity> enttMap;

	// Created in the source's order (a view walks the storage backwards): the copy simulates as the source does.
	for (const auto e:
		 std::views::reverse(static_cast<const entt::sparse_set&>(srcSceneRegistry.storage<component::ID>()))) {
		const core::UUID uuid = srcSceneRegistry.get<component::ID>(e).id;
		const auto& name = srcSceneRegistry.get<component::Tag>(e).tag;
		const Entity newEntity = newScene->createEntityWithUUID(uuid, name);
		enttMap[uuid] = static_cast<entt::entity>(newEntity);
	}

	// Copy components (except IDComponent and TagComponent)
	for (const auto& desc: ComponentRegistry::getAll())
		if (desc.copiable)
			desc.copyAll(dstSceneRegistry, srcSceneRegistry, enttMap);
	// In-flight streaming jobs belong to the source scene: the copy must queue its own.
	for (const auto view = dstSceneRegistry.view<component::VoxelWorld>(); const auto entity: view)
		view.get<component::VoxelWorld>(entity).pendingChunks.clear();

	return newScene;
}

auto Scene::getEffectiveHudPath() const -> const std::string& {
	static const std::string noHud;
	if (m_hudPath)
		return *m_hudPath;
	return mp_engineContext != nullptr ? mp_engineContext->getDefaultHud() : noHud;
}

auto Scene::getHud() const -> shared<Scene> {
	if (mp_engineContext == nullptr)
		return nullptr;
	const auto& path = getEffectiveHudPath();
	return path.empty() ? nullptr : mp_engineContext->getHudLibrary().get(path);
}

auto Scene::getEffectiveHudThemePath() const -> const std::string& {
	static const std::string noTheme;
	if (m_hudThemePath)
		return *m_hudThemePath;
	return mp_engineContext != nullptr ? mp_engineContext->getDefaultHudTheme() : noTheme;
}

auto Scene::getHudTheme() const -> shared<const HudTheme> {
	if (mp_engineContext == nullptr)
		return nullptr;
	const auto& path = getEffectiveHudThemePath();
	return path.empty() ? nullptr : mp_engineContext->getHudThemeLibrary().get(path);
}

auto Scene::createEntity(const std::string& iName) -> Entity {
	return createEntityWithUUID(generateEntityUUID(), iName);
}

auto Scene::generateEntityUUID() -> core::UUID {
	if (status != Status::Playing)
		return core::UUID{};
	auto& stream = getRandomStream("owl.entity");
	uint64_t uuid = stream.nextU64();
	while (uuid == 0 || m_uuidIndex.contains(core::UUID{uuid})) uuid = stream.nextU64();
	return core::UUID{uuid};
}

void Scene::setRandomSeed(const uint64_t iSeed) {
	m_randomSeed = iSeed;
	m_randomStreams.clear();
}

auto Scene::getRandomStream(const std::string_view iName) -> math::RandomStream& {
	if (const auto found = m_randomStreams.find(iName); found != m_randomStreams.end())
		return found->second;
	return m_randomStreams.emplace(std::string{iName}, math::RandomStream{m_randomSeed, iName}).first->second;
}

auto Scene::createEntityWithUUID(const core::UUID iUuid, const std::string& iName) -> Entity {
	Entity entity = {registry.create(), this};
	entity.addComponent<component::Transform>();
	auto& [id] = entity.addComponent<component::ID>();
	id = iUuid;
	auto& [tag] = entity.addComponent<component::Tag>();
	tag = iName.empty() ? "Entity" : iName;
	entity.addComponent<component::Visibility>();
	entity.addComponent<component::Hierarchy>();
	m_uuidIndex.insert_or_assign(iUuid, entity.m_entityHandle);
	return entity;
}

void Scene::destroyEntity(Entity& ioEntity) {
	releaseRuntimeResources(ioEntity);
	const core::UUID uuid = ioEntity.getUUID();
	const auto [grandParentId, childrenIds] = ioEntity.getComponent<component::Hierarchy>();
	const Entity grandParent = grandParentId != core::UUID{0} ? findEntityByUUID(grandParentId) : Entity{};
	const math::mat4 toGrandParent =
			grandParent ? math::inverse(getWorldTransform(grandParent)()) : math::identity<float, 4>();
	std::vector<core::UUID> adopted;
	for (const auto childId: childrenIds) {
		const Entity child = findEntityByUUID(childId);
		if (!child)
			continue;
		const math::Transform childWorld = getWorldTransform(child);
		child.getComponent<component::Hierarchy>().parentId = grandParent ? grandParentId : core::UUID{0};
		child.getComponent<component::Transform>().transform = math::Transform{toGrandParent * childWorld()};
		adopted.push_back(childId);
	}
	// The children take the deleted entity's slot among the grandparent's children, keeping sibling order.
	if (grandParent) {
		auto& siblings = grandParent.getComponent<component::Hierarchy>().childrenIds;
		auto slot = std::ranges::find(siblings, uuid);
		if (slot != siblings.end())
			slot = siblings.erase(slot);
		siblings.insert(slot, adopted.begin(), adopted.end());
	}
	if (m_primaryPlayerCache == ioEntity.m_entityHandle)
		m_primaryPlayerCache = entt::null;
	m_uuidIndex.erase(ioEntity.getUUID());
	registry.destroy(ioEntity.m_entityHandle);
	ioEntity.m_entityHandle = entt::null;
}

auto Scene::getActionMap() const -> shared<const input::ActionMap> {
	return mp_engineContext != nullptr ? mp_engineContext->getActionMap() : input::ActionMap::getDefault();
}

void Scene::onStartRuntime() {
	OWL_PROFILE_FUNCTION()

	status = Status::Playing;
	if (mp_engineContext != nullptr)
		m_simulationClock.setSettings(mp_engineContext->getSimulationSettings());
	m_simulationClock.reset();
	m_randomStreams.clear();
	m_runtimeSeconds = 0.0;
	m_timeScale = 1.f;
	m_railsFactor = 1.0;
	m_paused = false;
	m_pendingSpawns.clear();
	if (mp_engineContext != nullptr) {
		if (auto hook = mp_engineContext->getNetworkHook(); hook != nullptr)
			m_networkHook = std::move(hook);
	}
	if (m_networkHook != nullptr)
		m_networkHook->onRuntimeStart(*this);
	syncWorldPositions();
	const auto heldInput = startReplay();
	m_frameInput.reset(heldInput);
	m_tickInput.reset(heldInput);
	m_inputSampler.reset(heldInput);
	m_frameActions.update(getActionMap(), m_frameInput);
	m_tickActions.update(getActionMap(), m_tickInput);

	using clk = std::chrono::steady_clock;
	const auto runtimeStart = clk::now();
	const auto ms = [](const clk::duration iDur) -> double {
		return std::chrono::duration<double, std::milli>{iDur}.count();
	};
	OWL_CORE_DEBUG("Scene: Runtime starting.")

	const auto tilesetStart = clk::now();
	resolveAllTilemapAssets();
	detachSharedTilemapAssets();
	OWL_CORE_DEBUG("Scene: Runtime start, tilesets resolved in {:.1f} ms.", ms(clk::now() - tilesetStart))

	const auto linksStart = clk::now();
	resolveAllEntityLinks();
	OWL_CORE_DEBUG("Scene: Runtime start, entity links resolved in {:.1f} ms.", ms(clk::now() - linksStart))

	const auto physicsStart = clk::now();
	physics::PhysicCommand::init(*this);
	OWL_CORE_DEBUG("Scene: Runtime start, physics initialized in {:.1f} ms.", ms(clk::now() - physicsStart))

	const auto soundStart = clk::now();
	// Initialize sound listener from primary SoundListener entity
	for (const auto view = registry.view<component::Transform, component::SoundListener>(); const auto entity: view) {
		if (const auto& [transform, listener] = view.get<component::Transform, component::SoundListener>(entity);
			listener.primary) {
			const Entity ent{entity, this};
			const auto wt = getWorldTransform(ent);

			sound::SoundCommand::setListenerPosition(
					{wt.translation().x(), wt.translation().y(), wt.translation().z()});
			// Derive forward/up from rotation (Z-axis rotation for 2D)
			const float rotZ = wt.rotation().z();

			sound::SoundCommand::setListenerOrientation({math::sin(rotZ), math::cos(rotZ), 0.0f}, {0.0f, 0.0f, 1.0f});
			break;
		}
	}
	// Start sounds with playOnStart
	if (sound::SoundSystem::getState() == sound::SoundSystem::State::Running ||

		sound::SoundSystem::getState() == sound::SoundSystem::State::Error) {
		for (const auto view = registry.view<component::Transform, component::SoundSource>(); const auto entity: view)
			if (const auto& [soundComp] = view.get<component::SoundSource>(entity); soundComp.playOnStart)
				std::ignore = sound::SoundHelper::playEntitySound(Entity{entity, this});
	}
	if (auto* mixer = sound::SoundCommand::getMixer(); mixer != nullptr) {
		mixer->setMix(m_mixSettings);
		mixer->setEnvironment({});
		startAdaptiveMusic(*this, *mixer);
	}

	OWL_CORE_DEBUG("Scene: Runtime start, sound initialized in {:.1f} ms.", ms(clk::now() - soundStart))

	const auto hudStart = clk::now();
	// Loaded before the scripts: its fonts would otherwise count against the time quota of the first one reaching it.
	const auto hud = getHud();
	if (hud)
		OWL_CORE_DEBUG("Scene: Runtime start, HUD loaded in {:.1f} ms.", ms(clk::now() - hudStart))

	const auto luaStart = clk::now();
	size_t luaCount = 0;
	if (!m_sceneScript.scriptPath.empty()) {
		m_sceneScript.instance = loadScriptInstance(*this, m_sceneScript, 0, "scene");
		if (m_sceneScript.instance)
			m_sceneScript.instance->onCreate();
		++luaCount;
	}
	m_hudScript = hud ? hud->getSceneScript() : component::LuaScript{};
	if (!m_hudScript.scriptPath.empty()) {
		m_hudScript.instance = loadScriptInstance(*this, m_hudScript, 0, "hud");
		if (m_hudScript.instance)
			m_hudScript.instance->onCreate();
		++luaCount;
	}
	m_modScripts = loadModScripts(*this);
	for (const auto& modScript: m_modScripts) modScript.instance->onCreate();
	luaCount += m_modScripts.size();
	// Initialize Lua scripting
	for (const auto view = registry.view<component::LuaScript>(); const auto entity: view) {
		auto& luaScript = view.get<component::LuaScript>(entity);
		if (luaScript.scriptPath.empty())
			continue;
		const auto uuid = static_cast<uint64_t>(registry.get<component::ID>(entity).id);
		const auto* tag = registry.try_get<component::Tag>(entity);
		luaScript.instance = loadScriptInstance(*this, luaScript, uuid, tag != nullptr ? tag->tag : std::string{});
		if (luaScript.instance)
			luaScript.instance->onCreate();
		++luaCount;
	}
	OWL_CORE_DEBUG("Scene: Runtime start, {} Lua scripts compiled and created in {:.1f} ms.", luaCount,
				   ms(clk::now() - luaStart))
	notifyModScripts("on_scene_load");

	// Reset animated sprites
	for (const auto view = registry.view<component::AnimatedSpriteRenderer>(); const auto entity: view) {
		auto& anim = view.get<component::AnimatedSpriteRenderer>(entity);
		anim.m_currentFrame = anim.firstFrame;
		anim.m_elapsedTime = 0.0f;
		anim.m_playing = true;
	}
	// Start timer triggers and reset overlap state.
	for (const auto view = registry.view<component::Trigger>(); const auto ent: view) {
		auto& trigger = view.get<component::Trigger>(ent).trigger;
		trigger.setOverlapping(false);
		if (trigger.type == SceneTrigger::TriggerType::Timer)
			trigger.startTimer();
	}
	// Drop cached voxel meshes from a previous run; renderWithStack() rebuilds them on the next rendered frame.
	if (mp_engineContext != nullptr)
		mp_engineContext->getVoxelMeshCache().clear();
	// Generation requested by the scene this one was copied from completes into that scene, not this one.
	for (const auto view = registry.view<component::VoxelWorld>(); const auto entity: view)
		view.get<component::VoxelWorld>(entity).pendingChunks.clear();
	connectRuntimeHooks(registry);
	checkReplayStart();
	OWL_CORE_DEBUG("Scene: Runtime started in {:.1f} ms.", ms(clk::now() - runtimeStart))
}

void Scene::onEndRuntime() {
	OWL_PROFILE_FUNCTION()

	flushPendingDestructions();
	disconnectRuntimeHooks(registry);
	m_cursorHidden = false;
	// Stop all active sounds (both component-based and Lua-created).
	sound::SoundCommand::stopAll();
	for (auto&& [entity, music]: registry.view<component::AdaptiveMusic>().each()) music.runtimePlayer.reset();

	// Destroy Lua scripts
	if (m_sceneScript.instance && m_sceneScript.instance->isValid())
		m_sceneScript.instance->onDestroy();
	m_sceneScript.instance.reset();
	if (m_hudScript.instance && m_hudScript.instance->isValid())
		m_hudScript.instance->onDestroy();
	m_hudScript = component::LuaScript{};
	for (const auto view = registry.view<component::LuaScript>(); const auto entity: view) {
		auto& luaScript = view.get<component::LuaScript>(entity);
		if (luaScript.instance && luaScript.instance->isValid())
			luaScript.instance->onDestroy();
		luaScript.instance.reset();
	}
	// Destroyed last: a mod outlives the entities it watches.
	for (auto& modScript: std::views::reverse(m_modScripts))
		if (modScript.instance && modScript.instance->isValid())
			modScript.instance->onDestroy();
	m_modScripts.clear();

	physics::PhysicCommand::destroy(*this);
	status = Status::Editing;
}

void Scene::onUpdateRuntime(const core::Timestep& iTimeStep, const bool iRender) {
	OWL_PROFILE_FUNCTION()

	using clock = std::chrono::steady_clock;
	const bool timed = m_runtimeTimingsEnabled;
	const auto now = [timed]() -> clock::time_point { return timed ? clock::now() : clock::time_point{}; };
	const auto elapsedMs = [](const clock::time_point& iFrom, const clock::time_point& iTo) -> double {
		return std::chrono::duration<double, std::milli>(iTo - iFrom).count();
	};
	const auto tStart = now();
	m_lastRuntimeTimings = {};
	input::InputState frameInput;
	const core::Timestep& frameStep = beginReplayFrame(iTimeStep, frameInput) ? m_replayTimeStep : iTimeStep;
	m_toastTimer = std::max(0.f, m_toastTimer - frameStep.getSeconds());
	m_realFrameSeconds = frameStep.getSeconds();
	updateScaledTimeStep(frameStep);
	const core::Timestep& sceneStep = m_scaledTimeStep;
	m_runtimeSeconds += static_cast<double>(sceneStep.getSeconds());
	m_materialSeconds += static_cast<double>(sceneStep.getSeconds());
	m_inUpdatePass = false;
	m_worldTransformCacheActive = false;
	m_frameInput.advance(frameInput);
	m_inputSampler.observe(frameInput);
	if (mp_engineContext != nullptr)
		std::ignore = mp_engineContext->updateRebind(frameInput);
	m_frameActions.update(getActionMap(), m_frameInput);
	// A script may open the game's session while the scene plays: the scene reports to it from then on.
	if (m_networkHook == nullptr && mp_engineContext != nullptr && mp_engineContext->hasNetworkSession()) {
		m_networkHook = mp_engineContext->getNetworkHook();
		m_networkHook->onRuntimeStart(*this);
	}
	if (m_networkHook != nullptr)
		m_networkHook->onFrameBegin(*this, frameStep);
	if (status == Status::Victory || status == Status::Death) {
		m_systems.run(SystemPhase::Ended, *this, {.timeStep = frameStep, .render = iRender});
		endReplayFrame();
		return;
	}
	const uint32_t ticks = m_simulationClock.advance(m_railsFactor > 1.0 ? m_clockTimeStep : sceneStep);
	const SystemContext context{.timeStep = sceneStep,
								.render = iRender,
								.tickCount = ticks,
								.alpha = m_simulationClock.getAlpha()};
	const auto tScripts = now();
	flushPendingSpawns();
	m_systems.run(SystemPhase::Scripts, *this, context);
	flushPendingSpawns();
	const auto tScriptsEnd = now();
	m_systems.run(SystemPhase::PrePhysics, *this, context);
	const auto tPhysics = now();
	runSimulationTicks(context);
	m_systems.run(SystemPhase::Physics, *this, context);
	const auto tPhysicsEnd = now();
	m_systems.run(SystemPhase::PostPhysics, *this, context);
	// Every mutating phase (scripts, physics, links, trigger callbacks) is done: arm the per-pass caches.
	m_layerContentCacheFirst.clear();
	m_layerContentCacheNotFirst.clear();
	m_inUpdatePass = true;
	m_worldTransformCacheActive = true;
	prepareWorldTransforms();
	m_systems.run(SystemPhase::Late, *this, context);
	if (m_networkHook != nullptr)
		m_networkHook->onFrameEnd(*this);

	const auto tRender = now();
	if (iRender)
		renderRuntimeFrame(frameStep);
	// Disarm per-pass caches; the next tick repopulates from scratch.
	m_inUpdatePass = false;
	m_worldTransformCacheActive = false;
	if (timed) {
		const auto tEnd = clock::now();
		m_lastRuntimeTimings = {.scriptsMs = elapsedMs(tScripts, tScriptsEnd),
								.physicsMs = elapsedMs(tPhysics, tPhysicsEnd),
								.renderMs = elapsedMs(tRender, tEnd),
								.totalMs = elapsedMs(tStart, tEnd)};
	}
	flushPendingDestructions();
	endReplayFrame();
}

void Scene::updateScaledTimeStep(const core::Timestep& iTimeStep) {
	const auto scaled = [&iTimeStep](core::Timestep& ioStep, const double iScale) -> void {
		// Assigned into a member: the time step's buffers are reused instead of allocated every frame.
		ioStep = iTimeStep;
		if (iScale < 1.0 || iScale > 1.0)
			ioStep.forceUpdate(std::chrono::duration_cast<core::Timestep::duration>(
					std::chrono::duration<double>(static_cast<double>(iTimeStep.getSeconds()) * iScale)));
	};
	const auto scale = static_cast<double>(getEffectiveTimeScale());
	scaled(m_scaledTimeStep, scale);
	const auto railsScale = static_cast<double>(m_physicsSettings.clamped().railsTimeScale);
	m_railsFactor = scale > railsScale ? scale / railsScale : 1.0;
	if (m_railsFactor <= 1.0)
		return;
	// The ticks run at the rails scale at most; each one stands for a longer stretch of the scene time.
	scaled(m_clockTimeStep, railsScale);
	m_warpedTickStep = m_simulationClock.getStepTimestep();
	m_warpedTickStep.forceUpdate(std::chrono::duration_cast<core::Timestep::duration>(
			std::chrono::duration<double>(m_simulationClock.getStepSeconds() * m_railsFactor)));
}

void Scene::setTimeScale(const float iScale) {
	if (!std::isfinite(iScale)) {
		OWL_CORE_WARN("Scene: Time scale {} ignored, not a finite number.", iScale)
		return;
	}
	m_timeScale = std::clamp(iScale, 0.f, maxTimeScale);
}

void Scene::startSpawnedSubtree(const Entity& iRoot) {
	if (iRoot)
		m_pendingSpawns.push_back(iRoot.getUUID());
}

void Scene::flushPendingSpawns() {
	if (m_pendingSpawns.empty() || status != Status::Playing)
		return;
	for (const auto uuid: std::exchange(m_pendingSpawns, {})) {
		const Entity root = findEntityByUUID(uuid);
		if (!root || isPendingDestructionInTree(root))
			continue;
		for (const auto& member: collectSubtree(*this, root)) startSpawnedEntity(member);
		notifyModScripts("on_entity_spawn", uuid);
	}
}

void Scene::notifyModScripts(const std::string& iEvent, const core::UUID iEntity) const {
	for (const auto& modScript: m_modScripts) {
		const auto* instance = modScript.instance.get();
		if (instance == nullptr || !instance->isValid() || !instance->hasFunction(iEvent))
			continue;
		if (iEntity == core::UUID{0})
			std::ignore = instance->callFunction(iEvent);
		else
			std::ignore = instance->callFunction(iEvent, static_cast<uint64_t>(iEntity));
	}
}

void Scene::startSpawnedEntity(const Entity& iEntity) {
	if (iEntity.hasComponent<component::AnimatedSpriteRenderer>()) {
		auto& anim = iEntity.getComponent<component::AnimatedSpriteRenderer>();
		anim.m_currentFrame = anim.firstFrame;
		anim.m_elapsedTime = 0.0f;
		anim.m_playing = true;
	}
	if (iEntity.hasComponent<component::SoundSource>() &&
		iEntity.getComponent<component::SoundSource>().sound.playOnStart &&
		sound::SoundSystem::getState() == sound::SoundSystem::State::Running)
		std::ignore = sound::SoundHelper::playEntitySound(iEntity);
	if (iEntity.hasComponent<component::Trigger>()) {
		auto& trigger = iEntity.getComponent<component::Trigger>().trigger;
		trigger.setOverlapping(false);
		if (trigger.type == SceneTrigger::TriggerType::Timer)
			trigger.startTimer();
	}
	if (!iEntity.hasComponent<component::LuaScript>())
		return;
	auto& luaScript = iEntity.getComponent<component::LuaScript>();
	if (luaScript.scriptPath.empty() || luaScript.instance)
		return;
	luaScript.instance =
			loadScriptInstance(*this, luaScript, static_cast<uint64_t>(iEntity.getUUID()), iEntity.getName());
	if (luaScript.instance)
		luaScript.instance->onCreate();
}

void Scene::runSimulationTicks(const SystemContext& iFrame) {
	if (iFrame.tickCount == 0)
		return;
	// Assigned into a member: the time step's buffers are reused instead of allocated every frame.
	m_tickContext.timeStep = m_railsFactor > 1.0 ? m_warpedTickStep : m_simulationClock.getStepTimestep();
	m_tickContext.render = iFrame.render;
	m_tickContext.tickCount = iFrame.tickCount;
	m_tickContext.alpha = iFrame.alpha;
	m_inTick = true;
	const uint64_t firstTick = m_simulationClock.getTotalTickCount() - iFrame.tickCount;
	for (uint32_t index = 0; index < iFrame.tickCount; ++index) {
		m_tickContext.tickIndex = index;
		m_tickInput.advance(m_inputSampler.take());
		m_tickActions.update(getActionMap(), m_tickInput);
		if (m_networkHook != nullptr)
			m_networkHook->onTick(*this, firstTick + index);
		for (const auto phase:
			 {SystemPhase::Scripts, SystemPhase::PrePhysics, SystemPhase::Physics, SystemPhase::PostPhysics})
			m_systems.runTick(phase, *this, m_tickContext);
	}
	m_inTick = false;
}

void Scene::renderRuntimeFrame(const core::Timestep& iTimeStep) {
	renderer::Camera* mainCamera = nullptr;
	math::Transform camTransform;
	for (const auto view = registry.view<component::Transform, component::Camera>(); const auto entity: view) {
		if (auto& camera = view.get<component::Camera>(entity); camera.primary) {
			mainCamera = &camera.camera;
			camTransform = getWorldTransform(Entity{entity, this});
			break;
		}
	}
	if (mainCamera == nullptr)
		return;
	updateVoxelStreaming(camTransform.translation());
	mainCamera->setTransform(camTransform());
	// Compute inverse(projection * viewRotation) for skybox (includes FOV/aspect ratio)
	math::mat4 viewRotation = mainCamera->getView();

	viewRotation(0, 3) = 0.0f;

	viewRotation(1, 3) = 0.0f;

	viewRotation(2, 3) = 0.0f;
	m_inverseViewRotation = inverse(mainCamera->getProjection() * viewRotation);

	renderTargets();
	renderWithStack(*mainCamera);

	if (mp_engineContext == nullptr)
		return;
	auto& transition = mp_engineContext->getScreenTransition();
	transition.update(iTimeStep.getSeconds());
	transition.render(static_cast<float>(m_viewportSize.x()), static_cast<float>(m_viewportSize.y()));
}

void Scene::onRenderRuntime() {
	OWL_PROFILE_FUNCTION()

	m_worldTransformCacheActive = true;
	prepareWorldTransforms();

	// find camera
	renderer::Camera* mainCamera = nullptr;
	math::mat4 cameraTransform;
	math::Transform camTransform;
	for (const auto view = registry.view<component::Transform, component::Camera>(); const auto entity: view) {
		auto [transform, camera] = view.get<component::Transform, component::Camera>(entity);
		if (camera.primary) {
			mainCamera = &camera.camera;
			const Entity camEntity{entity, this};
			camTransform = getWorldTransform(camEntity);
			cameraTransform = camTransform();
			break;
		}
	}

	if (status == Status::Victory) {
		if (mainCamera != nullptr) {
			const auto font = app::Application::get().getFontLibrary().getDefaultFont();
			math::Transform textTransform = camTransform;
			textTransform.translation().z() = 0;
			textTransform.scale().x() = 3.f;
			mainCamera->setTransform(cameraTransform);
			renderer::Renderer2D::resetStats();
			renderer::Renderer2D::beginScene(*mainCamera);
			renderer::Renderer2D::drawString({.transform = textTransform,
											  .text = "Victory!",
											  .font = font,
											  .color = {1, 1, 1, 1},
											  .entityId = 0});
			renderer::Renderer2D::endScene();
		}
		return;
	}
	if (status == Status::Death) {
		if (mainCamera != nullptr) {
			const auto font = app::Application::get().getFontLibrary().getDefaultFont();
			math::Transform textTransform = camTransform;
			textTransform.translation().z() = 0;
			textTransform.scale().x() = 3.f;
			mainCamera->setTransform(cameraTransform);
			renderer::Renderer2D::resetStats();
			renderer::Renderer2D::beginScene(*mainCamera);
			renderer::Renderer2D::drawString({.transform = textTransform,
											  .text = "You loose!",
											  .font = font,
											  .color = {1, 1, 1, 1},
											  .entityId = 0});
			renderer::Renderer2D::endScene();
		}
		return;
	}

	// Render 2D
	if (mainCamera != nullptr) {
		mainCamera->setTransform(cameraTransform);
		// Compute inverse(projection * viewRotation) for skybox (includes FOV/aspect ratio)
		math::mat4 viewRotation = mainCamera->getView();
		viewRotation(0, 3) = 0.0f;
		viewRotation(1, 3) = 0.0f;
		viewRotation(2, 3) = 0.0f;
		m_inverseViewRotation = inverse(mainCamera->getProjection() * viewRotation);
		renderTargets();
		renderWithStack(*mainCamera);
		if (mp_engineContext != nullptr)
			mp_engineContext->getScreenTransition().render(static_cast<float>(m_viewportSize.x()),
														   static_cast<float>(m_viewportSize.y()));
	}
	m_worldTransformCacheActive = false;
}

void Scene::onUpdateEditor(const core::Timestep& iTimeStep, const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	m_toastTimer = std::max(0.f, m_toastTimer - iTimeStep.getSeconds());
	m_materialSeconds += static_cast<double>(iTimeStep.getSeconds());
	syncWorldPositions();
	// Stream procedural voxel terrain around the editor camera (its world position is the inverse-view translation).
	const math::mat4 camToWorld = inverse(iCamera.getView());
	updateVoxelStreaming(math::vec3{camToWorld(0, 3), camToWorld(1, 3), camToWorld(2, 3)});
	systems::applyDayNightCycles(*this);
	updateAnimators(iTimeStep.getSeconds(), true);
	updateSocketAttachments();
	systems::advanceEffects(*this, iTimeStep.getSeconds(), true);
	renderTargets();
	renderEditorView(iCamera);
}

void Scene::renderEditorView(const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	m_layerContentCacheFirst.clear();
	m_layerContentCacheNotFirst.clear();
	m_inUpdatePass = true;
	m_worldTransformCacheActive = true;
	prepareWorldTransforms();

	// Compute inverse(projection * viewRotation) for skybox (includes FOV/aspect ratio)
	math::mat4 viewRotation = iCamera.getView();
	viewRotation(0, 3) = 0.0f;
	viewRotation(1, 3) = 0.0f;
	viewRotation(2, 3) = 0.0f;
	m_inverseViewRotation = inverse(iCamera.getProjection() * viewRotation);
	renderWithStack(iCamera);
	// Disarm per-pass caches; the next tick repopulates from scratch.
	m_inUpdatePass = false;
	m_worldTransformCacheActive = false;
}

auto Scene::hasDepthTested2DLayer() -> bool {
	return std::ranges::any_of(renderer::Renderer::getRenderStack().getLayers(), [](const auto& iLayer) -> bool {
		const auto* const layer2D = dynamic_cast<const renderer::Renderer2DLayer*>(iLayer.get());
		return layer2D != nullptr && layer2D->getSpace() == renderer::Renderer2DLayer::Space::World &&
			   (layer2D->isDepthTested() || layer2D->getBillboard() != renderer::Renderer2DLayer::Billboard::None);
	});
}

auto Scene::layerAccepts(const Entity& iEntity) const -> bool {
	if (m_currentLayerName.empty())
		return true;// single pass without a stack — every entity is drawn.
	if (!iEntity.hasComponent<component::RendererTag>())
		return m_currentLayerIsFirst;// untagged entities default to the first layer.
	return iEntity.getComponent<component::RendererTag>().rendererName == m_currentLayerName;
}

auto Scene::getSelfDrawnLayer() const -> shared<renderer::RenderLayer> {
	const auto& layers = renderer::Renderer::getRenderStack().getLayers();
	for (size_t index = 0; index < layers.size(); ++index) {
		if (layers[index]->drawsOwnEntities() && layerHasContent(layers[index]->getName(), index == 0))
			return layers[index];
	}
	return nullptr;
}

auto Scene::projectToViewport(const Entity& iEntity, const math::vec3& iWorld, const math::vec2ui& iViewport) const
		-> std::optional<renderer::ViewportPoint> {
	if (mp_renderCamera == nullptr)
		return std::nullopt;
	const auto& layers = renderer::Renderer::getRenderStack().getLayers();
	const auto* tag =
			iEntity.hasComponent<component::RendererTag>() ? &iEntity.getComponent<component::RendererTag>() : nullptr;
	for (size_t index = 0; index < layers.size(); ++index) {
		if (tag == nullptr ? index == 0 : layers[index]->getName() == tag->rendererName)
			return layers[index]->projectToViewport(*mp_renderCamera, iViewport, iWorld);
	}
	return renderer::projectToViewport(mp_renderCamera->getViewProjection(), iViewport, iWorld,
									   renderer::getActiveClipSpace());
}

auto Scene::getViewerPosition() const -> std::optional<math::vec3> {
	if (const auto player = getPrimaryPlayer())
		return getWorldTransform(player).translation();
	if (mp_renderCamera == nullptr)
		return std::nullopt;
	const math::vec4 eye = math::inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	return math::vec3{eye.x(), eye.y(), eye.z()};
}

auto Scene::layerHasContent(const std::string& iLayerName, const bool iIsFirst) const -> bool {
	OWL_PROFILE_FUNCTION()

	auto& cache = iIsFirst ? m_layerContentCacheFirst : m_layerContentCacheNotFirst;
	if (m_inUpdatePass) {
		if (const auto it = cache.find(iLayerName); it != cache.end())
			return it->second;
	}

	auto* self = const_cast<Scene*>(this);
	const auto matches = [&](const entt::entity e) -> bool {
		const Entity ent{e, self};
		if (!isEffectivelyVisible(ent, /*iEditorMode=*/false))
			return false;
		if (!ent.hasComponent<component::RendererTag>())
			return iIsFirst;
		return ent.getComponent<component::RendererTag>().rendererName == iLayerName;
	};
	const auto matchesEffect = [&](const entt::entity e) -> bool {
		const Entity ent{e, self};
		return isEffectivelyVisible(ent, /*iEditorMode=*/false) && isEffectOfLayer(ent, iLayerName);
	};
	const auto matchesPlanet = [&](const entt::entity e) -> bool {
		const Entity ent{e, self};
		return isEffectivelyVisible(ent, /*iEditorMode=*/false) && isPlanetOfLayer(ent, iLayerName);
	};
	const auto scan = [&]() -> bool {
		if (anyInView<component::Tilemap>(registry, matches) ||
			anyInView<component::SpriteRenderer>(registry, matches) ||
			anyInView<component::AnimatedSpriteRenderer>(registry, matches) ||
			anyInView<component::CircleRenderer>(registry, matches) || anyInView<component::Text>(registry, matches) ||
			anyInView<component::VoxelWorld>(registry, matches) ||
			anyInView<component::MeshRenderer>(registry, matches))
			return true;
		if (anyInView<component::ParticleEmitter>(registry, matchesEffect) ||
			anyInView<component::Trail>(registry, matchesEffect) ||
			anyInView<component::Planet>(registry, matchesPlanet))
			return true;
		// Backgrounds always sit behind every layer — they only contribute to the first one.
		return iIsFirst && anyInView<component::BackgroundTexture>(registry, matches);
	};
	const bool result = scan();
	if (m_inUpdatePass)
		cache.emplace(iLayerName, result);
	return result;
}

auto Scene::getAccessibility() const -> Accessibility {
	if (mp_engineContext == nullptr)
		return {};
	return Accessibility::read(mp_engineContext->getSettings());
}

auto Scene::getColorVisionFilter() const -> renderer::ColorVisionFilter {
	if (m_colorVisionPreview.isActive())
		return m_colorVisionPreview;
	if (status == Status::Editing)
		return {};
	return getAccessibility().getColorVisionFilter();
}

void Scene::renderWithStack(const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	prepareVoxelRenderData();
	prepareTilemapRenderData();
	prepareMeshRenderData();
	renderer::Renderer3D::setTime(static_cast<float>(std::fmod(m_materialSeconds, 3600.0)));
	updateSpatialIndex();
	renderer::RendererMesh::clearOcclusion();
	mp_renderCamera = &iCamera;
	m_frameAccessibility = getAccessibility();
	prepareParticleRenderData();
	preparePlanetRenderData();
	using Graph = renderer::RenderGraph;
	auto& graph = renderer::Renderer::getRenderGraph();
	graph.reset();
	const Graph::Resource display = graph.importTarget("target");
	const renderer::ColorVisionFilter vision =
			m_drawingRenderTarget ? renderer::ColorVisionFilter{} : getColorVisionFilter();
	// The colour vision filter reads the whole frame, HUD included: the frame is then drawn into a target of its own.
	const Graph::Resource target =
			vision.isActive() ? graph.createTarget("filtered frame", Graph::TargetFormat::Display) : display;
	const Graph::Resource sceneColor = graph.createTarget("scene colour", Graph::TargetFormat::Linear);
	// The first write of the scene colour clears it, even when no layer has anything to draw.
	graph.addPass(
			"scene clear", [sceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(sceneColor); },
			[](const Graph::PassContext&) -> void {});
	recordLightPasses(graph);
	recordOcclusionPasses(graph);
	recordEnvironmentPass(graph, sceneColor);
	recordReflectionProbePasses(graph);
	recordWorldPasses(graph, sceneColor);
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_viewportSize;
	const auto& post = iCamera.getPostProcess();
	const Graph::Resource postColor = recordDepthEffects(graph, sceneColor, frameSize);
	m_postTargets.sceneColor = postColor;
	m_postTargets.exposure = renderer::PostProcess::recordExposure(graph, postColor, post, frameSize);
	m_postTargets.bloom = renderer::PostProcess::recordBloom(graph, postColor, post, frameSize, m_postTargets.exposure);
	const auto encodeSetup = [sceneColor, target](Graph::PassBuilder& ioBuilder) -> void {
		ioBuilder.read(sceneColor);
		ioBuilder.write(target);
	};
	graph.addPass(
			"colour encode",
			[targets = m_postTargets, target](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(targets.sceneColor);
				if (targets.bloom.isValid())
					ioBuilder.read(targets.bloom);
				if (targets.exposure.isValid())
					ioBuilder.read(targets.exposure);
				ioBuilder.write(target);
			},
			[this](const Graph::PassContext& iContext) -> void {
				const auto& targets = m_postTargets;
				const auto& settings = mp_renderCamera->getPostProcess();
				const auto lut = renderer::PostProcess::getLut(settings.lut);
				renderer::ColorEncoder::draw(
						iContext.getTexture(targets.sceneColor), mp_renderCamera->getToneMapping(),
						{.settings = &settings,
						 .bloom = targets.bloom.isValid() ? iContext.getTexture(targets.bloom) : nullptr,
						 .lut = lut.texture,
						 .lutSize = lut.size,
						 .frameSize = iContext.getSize(),
						 .exposure = targets.exposure.isValid() ? iContext.getTexture(targets.exposure) : nullptr,
						 .staticGrain = m_frameAccessibility.reducedMotion});
			});
	if (!m_drawingRenderTarget)
		recordOutlinePasses(graph, target);
	// The display target takes the entity ids and the depth of the world, for picking and the depth-tested overlays.
	graph.addPass("entity ids and depth", encodeSetup,
				  [sceneColor, target](const Graph::PassContext& iContext) -> void {
					  auto* const source = iContext.getFramebuffer(sceneColor);
					  auto* const destination = iContext.getFramebuffer(target);
					  if (source == nullptr || destination == nullptr)
						  return;
					  source->copyAttachment(1, *destination);
					  source->copyAttachment(2, *destination);
				  });
	graph.addPass(
			"overlays and HUD", [target](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(target); },
			[this](const Graph::PassContext&) -> void {
				if (m_drawingRenderTarget)
					return;
				renderOverlays(*mp_renderCamera);
				if (status != Status::Editing || m_editorHudVisible)
					ui::HudPass::render(*this, m_viewportSize, status == Status::Editing);
				renderToast();
			});
	if (vision.isActive()) {
		graph.addPass(
				"colour vision",
				[target, display](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(target);
					ioBuilder.write(display);
				},
				[target, display, vision](const Graph::PassContext& iContext) -> void {
					renderer::ColorVision::draw(iContext.getTexture(target), vision, iContext.getSize());
					auto* const source = iContext.getFramebuffer(target);
					auto* const destination = iContext.getFramebuffer(display);
					if (source == nullptr || destination == nullptr)
						return;
					source->copyAttachment(1, *destination);
					source->copyAttachment(2, *destination);
				});
	}
	if (graph.compile()) {
		graph.execute(frameSize);
	}
	// Renderer3D is shared: a mesh preview drawn later in the frame must not see this scene's lights.
	renderer::Renderer3D::setSceneLights({});
	renderer::Renderer3D::setLayerSun(true);
	renderer::Renderer3D::setEditorAmbient({});
	renderer::Renderer3D::setExposure(renderer::Renderer3D::exposureOf(renderer::Renderer3D::g_defaultEv100));
	renderer::Renderer3D::setShadow({});
	renderer::Renderer3D::setLocalShadows({});
	renderer::Renderer3D::setReflectionProbes({});
	renderer::Renderer3D::setEnvironment({});
	mp_renderCamera = nullptr;
}

void Scene::renderTargets() {
	OWL_PROFILE_FUNCTION()

	auto* const previous = renderer::gpu::Framebuffer::getBound();
	const math::mat4 mainInverseViewRotation = m_inverseViewRotation;
	bool drawn = false;
	for (const auto view = registry.view<component::RenderTarget, component::Camera>(); const auto handle: view) {
		auto& target = view.get<component::RenderTarget>(handle);
		if (!target.enabled || target.targetName.empty())
			continue;
		if (!target.m_framebuffer) {
			using Attachment = renderer::gpu::AttachmentSpecification;
			target.m_framebuffer = renderer::gpu::Framebuffer::create(
					{.size = target.size,
					 .attachments = {{.format = Attachment::Format::Surface, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::RedInteger, .tiling = Attachment::Tiling::Optimal},
									 {.format = Attachment::Format::Depth32F, .tiling = Attachment::Tiling::Optimal}},
					 .samples = 1,
					 .swapChainTarget = false,
					 .debugName = "render_target"});
		} else if (target.m_framebuffer->getSpecification().size != target.size) {
			target.m_framebuffer->resize(target.size);
		}
		auto& camera = view.get<component::Camera>(handle).camera;
		camera.setViewportSize(target.size);
		camera.setTransform(getWorldTransform(Entity{handle, this})());
		target.m_framebuffer->bind();
		renderer::gpu::RenderCommand::setClearColor(target.clearColor);
		renderer::gpu::RenderCommand::clear();
		target.m_framebuffer->clearAttachment(1, -1);
		math::mat4 viewRotation = camera.getView();
		viewRotation(0, 3) = 0.0f;
		viewRotation(1, 3) = 0.0f;
		viewRotation(2, 3) = 0.0f;
		m_inverseViewRotation = inverse(camera.getProjection() * viewRotation);
		m_drawingRenderTarget = true;
		mp_drawnTarget = &target;
		renderWithStack(camera);
		mp_drawnTarget = nullptr;
		m_drawingRenderTarget = false;
		target.m_framebuffer->unbind();
		drawn = true;
	}
	m_inverseViewRotation = mainInverseViewRotation;
	if (drawn && previous != nullptr)
		previous->bind();
}

auto Scene::getRenderTarget(const std::string& iName) const -> shared<renderer::gpu::Framebuffer> {
	for (const auto view = registry.view<const component::RenderTarget>(); const auto handle: view) {
		if (const auto& target = view.get<const component::RenderTarget>(handle); target.targetName == iName)
			return target.m_framebuffer;
	}
	return nullptr;
}

namespace {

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

}// namespace

void Scene::recordLightPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	const bool editorMode = status == Status::Editing;
	m_gpuLights.clear();
	m_shadowSettings = {};
	m_shadowCandidates.clear();
	m_localCasters.clear();
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
	renderer::Renderer3D::setExposure(renderer::Renderer3D::exposureOf(mp_renderCamera->getPostProcess().ev100));
	m_shadowCascades.count = 0;
	const component::Light* shadowLight = nullptr;
	math::vec3 shadowDirection{0.f, -1.f, 0.f};
	for (const auto [handle, light]: registry.view<component::Light>().each()) {
		if (m_gpuLights.size() >= renderer::Renderer3D::g_maxLights)
			break;
		const Entity entity{handle, this};
		if (!light.enabled || !isEffectivelyVisible(entity, editorMode))
			continue;
		const math::Transform world = getWorldTransform(entity);
		const math::vec4 forward = world() * math::vec4{0.f, 0.f, -1.f, 0.f};
		const math::vec3 direction = math::vec3{forward.x(), forward.y(), forward.z()}.normalized();
		const math::vec3& position = world.translation();
		const auto [strength, area] = lightEmission(light, world);
		const math::vec3 color = math::vec3{renderer::ColorEncoder::srgbToLinear(light.color.x()),
											renderer::ColorEncoder::srgbToLinear(light.color.y()),
											renderer::ColorEncoder::srgbToLinear(light.color.z())} *
								 strength;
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
			m_localCasters[lightIndex] = {.position = position,
										  .direction = direction,
										  .outerAngle = std::max(light.outerAngle, light.innerAngle),
										  .range = std::max(light.range, 0.01f),
										  .resolution = light.shadowResolution,
										  .bias = light.shadowBias,
										  .lightSize = area.w(),
										  .point = light.type != component::Light::Type::Spot};
			const auto* visibility = registry.try_get<component::Visibility>(handle);
			m_shadowCandidates.push_back({.lightIndex = lightIndex,
										  .distance = renderer::distanceToLightRange(eye, position, light.range),
										  .intensity = strength,
										  .gameplay = visibility != nullptr && visibility->gameplay});
		}
		if (shadowLight == nullptr && light.type == component::Light::Type::Directional && light.castShadows) {
			shadowLight = &light;
			shadowDirection = direction;
			m_shadowSettings.lightIndex = static_cast<int32_t>(m_gpuLights.size() - 1);
		}
	}
	renderer::Renderer3D::setSceneLights(m_gpuLights);
	// The layer sun stands in for a scene that has no light at all, never for lights switched off.
	renderer::Renderer3D::setLayerSun(registry.view<component::Light>().empty());
	renderer::Renderer3D::setEditorAmbient(editorMode ? m_editorAmbient : math::vec3{0.f, 0.f, 0.f});
	recordLocalShadowPasses(ioGraph);
	if (shadowLight == nullptr)
		return;
	m_shadowCascades = renderer::computeShadowCascades(*mp_renderCamera, {.lightDirection = shadowDirection,
																		  .shadowDistance = shadowLight->shadowDistance,
																		  .cascadeCount = shadowLight->cascadeCount,
																		  .resolution = shadowLight->shadowResolution});
	m_shadowSettings.cascadeCount = m_shadowCascades.count;
	m_shadowSettings.bias = shadowLight->shadowBias;
	m_shadowSettings.tanAngularRadius =
			math::tan(std::clamp(shadowLight->angularRadius, 0.f, component::g_maxAngularRadius));
	m_shadowSettings.resolution = shadowLight->shadowResolution;
	m_shadowSettings.viewDepthRow = mp_renderCamera->getView().row(2);
	const math::vec2ui mapSize{shadowLight->shadowResolution, shadowLight->shadowResolution};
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
				});
	}
}

void Scene::recordLocalShadowPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	m_localShadows.spots.clear();
	m_localShadows.points.clear();
	m_spotShadowTargets.clear();
	m_pointFaceTargets.clear();
	m_spotShadowCameras.clear();
	m_pointShadowFaces.clear();
	if (m_shadowCandidates.empty())
		return;
	const auto budget = renderer::getLocalShadowBudget();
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
			cube = renderer::gpu::TextureCube::create({.size = {caster.resolution, caster.resolution},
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
						clearShadowFace(*face);
						renderShadowCasters(m_pointShadowFaces[index].cameras[side]);
						static_cast<void>(face->copyAttachmentToCube(0, *shadow.cube, side, 0));
					}
				});
	}
}

auto Scene::recordDepthEffects(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iSceneColor,
							   const math::vec2ui& iFrameSize) -> renderer::RenderGraph::Resource {
	using Graph = renderer::RenderGraph;
	// A camera moving further than this in one frame jumped (a teleport, a floating-origin shift): no blur then.
	constexpr float jump = 50.f;
	m_postDepth = {};
	const auto& camera = *mp_renderCamera;
	const auto& post = camera.getPostProcess();
	const bool tracked = status != Status::Editing && !m_drawingRenderTarget;
	std::optional<math::mat4> reprojection;
	if (tracked && post.motionBlur && !m_frameAccessibility.reducedMotion && m_previousView) {
		const math::vec4 eye = inverse(camera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
		const math::vec4 previousEye = inverse(m_previousView->view) * math::vec4{0.f, 0.f, 0.f, 1.f};
		if ((eye - previousEye).normSq() < jump * jump)
			reprojection = renderer::PostProcess::getReprojection(camera.getProjection(), camera.getView(),
																  m_previousView->projection, m_previousView->view);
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
	if (const auto focused = renderer::PostProcess::recordDepthOfField(ioGraph, color, m_postDepth, post,
																	   camera.getProjection(), iFrameSize);
		focused.isValid())
		color = focused;
	if (reprojection) {
		if (const auto blurred = renderer::PostProcess::recordMotionBlur(ioGraph, color, m_postDepth, post,
																		 *reprojection, iFrameSize);
			blurred.isValid())
			color = blurred;
	}
	if (flares > 0) {
		if (const auto flared =
					renderer::LensFlare::recordLensFlares(ioGraph, color, m_postDepth, post, camera.getViewProjection(),
														  std::span{m_flareSources.data(), flares}, iFrameSize);
			flared.isValid())
			color = flared;
	}
	return color;
}

auto Scene::collectFlareSources() -> size_t {
	const bool editorMode = status == Status::Editing;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
	const float exposure = renderer::Renderer3D::getExposure();
	std::array<float, renderer::LensFlare::g_maxSources> brightness{};
	size_t count = 0;
	for (const auto [handle, light]: registry.view<component::Light>().each()) {
		const Entity entity{handle, this};
		if (!light.enabled || light.flare <= 0.f || !isEffectivelyVisible(entity, editorMode))
			continue;
		const math::Transform world = getWorldTransform(entity);
		const bool directional = light.type == component::Light::Type::Directional;
		renderer::LensFlareSource source{.position = world.translation(), .directional = directional, .color = {}};
		float candela = light.intensity / (4.f * std::numbers::pi_v<float>);
		float distance = (world.translation() - eye).norm();
		if (directional) {
			const math::vec4 forward = world() * math::vec4{0.f, 0.f, -1.f, 0.f};
			source.position = math::vec3{-forward.x(), -forward.y(), -forward.z()}.normalized();
			candela = light.intensity;
			distance = 0.f;
		} else if (light.type == component::Light::Type::Spot) {
			candela = light.intensity / std::numbers::pi_v<float>;
		}
		const float value = renderer::LensFlare::brightnessOf(candela, distance, exposure, light.flare);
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

void Scene::prepareParticleRenderData() {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr)
		return;
	for (const auto [handle, emitter]: registry.view<component::ParticleEmitter>().each()) {
		if (emitter.m_slot.system)
			renderer::RendererParticles::prepare(*emitter.m_slot.system, emitter.settings, *mp_renderCamera);
	}
}

void Scene::renderParticles(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const auto acceptsEffect = [this](const Entity& iEntity) -> bool {
		return m_currentLayerName.empty() || isEffectOfLayer(iEntity, m_currentLayerName);
	};
	for (const auto view = registry.view<component::Transform, component::ParticleEmitter>(); const auto handle: view) {
		const Entity entity{handle, this};
		auto& emitter = view.get<component::ParticleEmitter>(handle);
		if (!emitter.m_slot.system || !isEffectivelyVisible(entity, iEditorMode) || !acceptsEffect(entity))
			continue;
		renderer::RendererParticles::drawSystem(*emitter.m_slot.system, emitter.settings, static_cast<int32_t>(handle));
	}
	for (const auto view = registry.view<component::Transform, component::Trail>(); const auto handle: view) {
		const Entity entity{handle, this};
		auto& trail = view.get<component::Trail>(handle);
		if (!trail.enabled || trail.m_points.size() < 2 || !isEffectivelyVisible(entity, iEditorMode) ||
			!acceptsEffect(entity))
			continue;
		trail.m_tables = trail.bakeTables();
		renderer::RendererParticles::drawTrail(
				trail.m_points,
				{.tables = &trail.m_tables, .width = trail.width, .emissive = trail.emissive, .blend = trail.blend},
				static_cast<int32_t>(handle));
	}
}

auto Scene::getWorldStreamer() -> WorldStreamer& {
	if (!mp_worldStreamer)
		mp_worldStreamer = mkShared<WorldStreamer>();
	return *mp_worldStreamer;
}

void Scene::preparePlanetRenderData() {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr || registry.view<component::Planet>().empty() || !hasPlanetLayer())
		return;
	const bool editorMode = status == Status::Editing;
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eye = m_worldOrigin + toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	for (const auto [handle, planet]: registry.view<component::Planet>().each()) {
		const Entity entity{handle, this};
		if (!isEffectivelyVisible(entity, editorMode))
			continue;
		const math::vec3d center = getEntityWorldPosition(entity);
		const auto placement = renderer::placePlanet(planet.settings, center - eye);
		planet.getTerrain().update(eye - center, placement.scaledSpace, mp_taskScheduler);
	}
}

auto Scene::getEntityWorldPosition(const Entity& iEntity) const -> math::vec3d {
	if (iEntity.hasComponent<component::WorldPosition>() && iEntity.hasComponent<component::Hierarchy>() &&
		iEntity.getComponent<component::Hierarchy>().parentId == core::UUID{0})
		return iEntity.getComponent<component::WorldPosition>().position;
	return m_worldOrigin + toDoubleVector(getWorldTransform(iEntity).translation());
}

void Scene::renderPlanets(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (mp_renderCamera == nullptr)
		return;
	renderer::PlanetSun sun;
	bool lit = false;
	for (const auto [handle, light]: registry.view<component::Light>().each()) {
		const Entity entity{handle, this};
		if (!light.enabled || light.type != component::Light::Type::Directional ||
			!isEffectivelyVisible(entity, iEditorMode))
			continue;
		const math::vec4 forward = getWorldTransform(entity)() * math::vec4{0.f, 0.f, -1.f, 0.f};
		sun.toSun = math::vec3{-forward.x(), -forward.y(), -forward.z()};
		sun.illuminance = math::vec3{renderer::ColorEncoder::srgbToLinear(light.color.x()),
									 renderer::ColorEncoder::srgbToLinear(light.color.y()),
									 renderer::ColorEncoder::srgbToLinear(light.color.z())} *
						  light.intensity;
		lit = true;
		break;
	}
	if (!lit) {
		if (const auto* layer = dynamic_cast<const renderer::RendererPlanetLayer*>(mp_currentLayer); layer != nullptr) {
			const auto& config = layer->getConfig();
			sun.toSun = config.sunDirection * -1.f;
			sun.illuminance = math::vec3{1.f, 1.f, 1.f} * config.sunIlluminance;
		}
	}
	renderer::RendererPlanet::setSun(sun);
	const math::vec4 eye4 = inverse(mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3d eyeLocal = toDoubleVector(math::vec3{eye4.x(), eye4.y(), eye4.z()});
	const math::vec3d eye = m_worldOrigin + eyeLocal;
	for (const auto [handle, planet]: registry.view<component::Planet>().each()) {
		const Entity entity{handle, this};
		if (!isEffectivelyVisible(entity, iEditorMode) ||
			(!m_currentLayerName.empty() && !isPlanetOfLayer(entity, m_currentLayerName)) || !planet.m_runtime.terrain)
			continue;
		const auto placement = renderer::placePlanet(planet.settings, getEntityWorldPosition(entity) - eye);
		renderer::RendererPlanet::drawPlanet(*planet.m_runtime.terrain,
											 {.settings = &planet.m_runtime.terrain->getSurface()->getSettings(),
											  .placement = placement,
											  .eye = eyeLocal,
											  .entityId = static_cast<int32_t>(handle)});
	}
}

void Scene::readShadowTargets(renderer::RenderGraph::PassBuilder& ioBuilder) const {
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

struct Scene::ProbePassRecorder {
	using Graph = renderer::RenderGraph;

	Scene& scene;
	Graph& graph;
	std::vector<ProbeCandidate> candidates;

	[[nodiscard]] auto drawsThreeD() const -> bool {
		const auto& layers = renderer::Renderer::getRenderStack().getLayers();
		bool drawsThreeD = false;
		for (size_t index = 0; index < layers.size() && !drawsThreeD; ++index) {
			const std::string_view type{layers[index]->getTypeKey()};
			drawsThreeD = (type == "RendererVoxel" || type == "RendererMesh") &&
						  scene.layerHasContent(layers[index]->getName(), index == 0);
		}
		return drawsThreeD;
	}

	void collectCandidates() {
		const bool editorMode = scene.status == Status::Editing;
		const math::vec4 eye4 = inverse(scene.mp_renderCamera->getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
		const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
		for (const auto [handle, probe]: scene.registry.view<component::ReflectionProbe>().each()) {
			const Entity entity{handle, &scene};
			if (!scene.isEffectivelyVisible(entity, editorMode))
				continue;
			const math::vec3 position = scene.getWorldTransform(entity).translation();
			candidates.push_back(
					{.handle = handle, .position = position, .distance = distanceToProbe(eye, position, probe)});
		}
		const auto kept = std::min<size_t>(candidates.size(), renderer::getLocalShadowBudget().point);
		std::ranges::partial_sort(candidates, candidates.begin() + static_cast<std::ptrdiff_t>(kept),
								  [](const ProbeCandidate& iFirst, const ProbeCandidate& iSecond) -> bool {
									  return std::tuple{iFirst.distance, iFirst.handle} <
											 std::tuple{iSecond.distance, iSecond.handle};
								  });
		candidates.resize(kept);
	}

	// Create the cube of a probe when missing or of another size.
	static void ensureCubes(ProbeState& ioState, const component::ReflectionProbe& iProbe) {
		const uint32_t levels = renderer::getProbeLevelCount(iProbe.resolution);
		if (ioState.cube && ioState.cube->getFaceSize(0) == iProbe.resolution &&
			ioState.cube->getLevelCount() == levels)
			return;
		const renderer::gpu::Texture::Specification spec{.size = {iProbe.resolution, iProbe.resolution},
														 .format = renderer::gpu::ImageFormat::Rgba16F,
														 .levelCount = levels};
		ioState.cube = renderer::gpu::TextureCube::create(spec);
		ioState.capture = renderer::gpu::TextureCube::create(spec);
		ioState.captured = false;
	}

	// Handles of the probes to capture this frame: the stale ones, plus the realtime one captured the longest ago.
	[[nodiscard]] auto chooseCaptures() -> std::vector<entt::entity> {
		std::vector<entt::entity> captured;
		entt::entity realtime = entt::null;
		uint64_t realtimeFrame = std::numeric_limits<uint64_t>::max();
		for (const auto& candidate: candidates) {
			const auto& probe = scene.registry.get<component::ReflectionProbe>(candidate.handle);
			auto& state = scene.m_probeStates[candidate.handle];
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
		Scene* const self = &scene;
		graph.addPass(
				"probe capture",
				[self, iIndex](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.write(self->m_probeCaptures[iIndex].chainTargets.front());
					self->readShadowTargets(ioBuilder);
				},
				[self, iIndex](const Graph::PassContext& iContext) -> void {
					const auto& probeCapture = self->m_probeCaptures[iIndex];
					auto* const face = iContext.getFramebuffer(probeCapture.chainTargets.front());
					if (face == nullptr)
						return;
					self->useShadowMaps(iContext);
					renderer::Renderer3D::setReflectionProbes({});
					const uint32_t size = probeCapture.cube->getFaceSize(0);
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						clearProbeFace(*face);
						self->renderProbeFace(probeCapture.faces.cameras[side], size);
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.capture, side, 0));
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.cube, side, 0));
					}
				});
	}

	void addChainPass(const size_t iIndex, const uint32_t iLevel) {
		Scene* const self = &scene;
		graph.addPass(
				"probe chain",
				[self, iIndex, iLevel](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.write(self->m_probeCaptures[iIndex].chainTargets[iLevel]);
					ioBuilder.read(self->m_probeCaptures[iIndex].chainTargets[iLevel - 1]);
				},
				[self, iIndex, iLevel](const Graph::PassContext& iContext) -> void {
					const auto& probeCapture = self->m_probeCaptures[iIndex];
					auto* const face = iContext.getFramebuffer(probeCapture.chainTargets[iLevel]);
					if (face == nullptr)
						return;
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						renderer::ReflectionProbes::drawDownsampledFace(probeCapture.capture, side, iLevel);
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.capture, side, iLevel));
					}
				});
	}

	void addFilterPass(const size_t iIndex, const uint32_t iLevel) {
		Scene* const self = &scene;
		graph.addPass(
				"probe filter",
				[self, iIndex, iLevel](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.write(self->m_probeCaptures[iIndex].filterTargets[iLevel - 1]);
					ioBuilder.read(self->m_probeCaptures[iIndex].chainTargets.back());
				},
				[self, iIndex, iLevel](const Graph::PassContext& iContext) -> void {
					const auto& probeCapture = self->m_probeCaptures[iIndex];
					auto* const face = iContext.getFramebuffer(probeCapture.filterTargets[iLevel - 1]);
					if (face == nullptr)
						return;
					for (uint32_t side = 0; side < renderer::gpu::TextureCube::g_faceCount; ++side) {
						renderer::ReflectionProbes::drawFilteredFace(probeCapture.capture, side, iLevel);
						static_cast<void>(face->copyAttachmentToCube(0, *probeCapture.cube, side, iLevel));
					}
				});
	}

	void recordCapture(const entt::entity iHandle, const float iExposure) {
		const auto& probe = scene.registry.get<component::ReflectionProbe>(iHandle);
		auto& state = scene.m_probeStates[iHandle];
		const auto found = std::ranges::find(candidates, iHandle, &ProbeCandidate::handle);
		state.position = found->position;
		state.captureExposure = iExposure;
		state.generation = scene.m_probeGeneration;
		state.request = probe.captureRequest;
		state.frame = scene.m_probeFrame;
		state.captured = true;
		++scene.m_probeCaptureCount;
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
		scene.m_probeCaptures.push_back(std::move(capture));
		const size_t index = scene.m_probeCaptures.size() - 1;
		addCapturePass(index);
		for (uint32_t level = 1; level < levels; ++level) addChainPass(index, level);
		for (uint32_t level = 1; level < levels; ++level) addFilterPass(index, level);
	}

	void publishProbeData() {
		for (const auto& candidate: candidates) {
			const auto& probe = scene.registry.get<component::ReflectionProbe>(candidate.handle);
			const auto& state = scene.m_probeStates[candidate.handle];
			if (!state.cube || !state.captured)
				continue;
			const bool sphere = probe.shape == component::ReflectionProbe::Shape::Sphere;
			scene.m_probeData.push_back({.position = state.position,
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

void Scene::recordReflectionProbePasses(renderer::RenderGraph& ioGraph) {
	m_probeData.clear();
	m_probeCaptures.clear();
	std::erase_if(m_probeStates, [this](const auto& iEntry) -> bool {
		return !registry.valid(iEntry.first) || !registry.all_of<component::ReflectionProbe>(iEntry.first);
	});
	if (!renderer::ReflectionProbes::isReady())
		return;
	ProbePassRecorder recorder{.scene = *this, .graph = ioGraph, .candidates = {}};
	if (!recorder.drawsThreeD())
		return;
	recorder.collectCandidates();
	++m_probeFrame;
	const float exposure = renderer::Renderer3D::getExposure();
	for (const auto handle: recorder.chooseCaptures()) recorder.recordCapture(handle, exposure);
	recorder.publishProbeData();
}

void Scene::renderProbeFace(const renderer::Camera& iCamera, const uint32_t iFaceSize) {
	const bool editorMode = status == Status::Editing;
	if (m_drawsSky) {
		renderer::Renderer3D::beginScene(iCamera);
		renderer::Renderer3D::drawSky();
		renderer::Renderer3D::endScene();
	}
	const auto& layers = renderer::Renderer::getRenderStack().getLayers();
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		const std::string_view type{layer->getTypeKey()};
		if ((type != "RendererVoxel" && type != "RendererMesh") || !layerHasContent(layer->getName(), index == 0))
			continue;
		layer->setViewport({iFaceSize, iFaceSize});
		layer->onBeginFrame(iCamera);
		m_currentLayerName = layer->getName();
		m_currentLayerIsFirst = index == 0;
		mp_currentLayer = layer.get();
		if (type == "RendererVoxel")
			renderVoxelWorlds(editorMode);
		else
			renderMeshes(editorMode);
		layer->onEndFrame();
	}
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
}

void Scene::recordOcclusionPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	m_occlusionToken = {};
	m_occluderDepth = {};
	const auto& layers = renderer::Renderer::getRenderStack().getLayers();
	float scale = 0.f;
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto* meshLayer = dynamic_cast<const renderer::RendererMeshLayer*>(layers[index].get());
		if (meshLayer != nullptr && meshLayer->getConfig().occlusionCulling &&
			layerHasContent(meshLayer->getName(), index == 0))
			scale = std::max(scale, meshLayer->getConfig().occlusionScale);
	}
	if (scale <= 0.f)
		return;
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_viewportSize;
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
				renderer::RendererMesh::buildOcclusion(iContext.getTexture(depth), size,
													   mp_renderCamera->getViewProjection());
			});
}

void Scene::recordEnvironmentPass(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const bool editorMode = status == Status::Editing;
	const component::Environment* environment = nullptr;
	const component::ProceduralSky* sky = nullptr;
	m_drawsSky = false;
	for (const auto [handle, candidate]: registry.view<component::Environment>().each()) {
		if (isEffectivelyVisible(Entity{handle, this}, editorMode)) {
			environment = &candidate;
			if (const auto* procedural = registry.try_get<component::ProceduralSky>(handle);
				procedural != nullptr && procedural->enabled)
				sky = procedural;
			break;
		}
	}
	if (environment == nullptr) {
		renderer::Renderer3D::setEnvironment({});
		return;
	}
	const auto& color = environment->ambient;
	renderer::EnvironmentLighting constantSky;
	constantSky.intensity = std::max(environment->intensity, 0.f);
	constantSky.ambient =
			math::vec3{renderer::ColorEncoder::srgbToLinear(color.x()), renderer::ColorEncoder::srgbToLinear(color.y()),
					   renderer::ColorEncoder::srgbToLinear(color.z())};
	auto& state = m_environment;
	if (sky != nullptr) {
		requestProceduralSky(*sky);
	} else if (environment->hdri.empty()) {
		m_environment = {};
		renderer::Renderer3D::setEnvironment(constantSky);
		return;
	} else if (state.procedural || state.hdri != environment->hdri) {
		state = {};
		state.hdri = environment->hdri;
		const auto key =
				app::Application::instanced() ? environmentKey(state.hdri, false, state.skyKey) : std::string{};
		auto [result, task, loading] = requestEnvironment(
				key,
				[path = state.hdri, levels = environmentLevelCount()](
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
					renderer::gpu::Texture2D::Specification{.size = image.size,
															.format = renderer::gpu::ImageFormat::Rgba32F});
			texture->setData(pixels.data(), static_cast<uint32_t>(pixels.size() * sizeof(float)));
			state.lighting.levels[level] = std::move(texture);
		}
		state.lighting.irradiance = map.irradiance;
		if (app::Application::instanced())
			keepEnvironment(environmentKey(state.hdri, state.procedural, state.skyKey), state.result);
		state.result.reset();
		requestReflectionProbeCapture();
	}
	if (state.lighting.levelCount == 0) {
		renderer::Renderer3D::setEnvironment(constantSky);
		return;
	}
	state.lighting.intensity = std::max(environment->intensity, 0.f);
	state.lighting.rotation = environment->rotation;
	state.lighting.bodies = sky != nullptr ? renderer::skyBodiesOf({.sunDirection = sky->sunDirection,
																	.nightBrightness = sky->nightBrightness,
																	.stars = sky->stars,
																	.discSize = sky->discSize})
										   : renderer::SkyBodies{};
	renderer::Renderer3D::setEnvironment(state.lighting);
	if (!environment->showSky)
		return;
	m_drawsSky = true;
	ioGraph.addPass(
			"environment sky", [iSceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iSceneColor); },
			[this](const Graph::PassContext&) -> void {
				renderer::Renderer3D::beginScene(*mp_renderCamera);
				renderer::Renderer3D::drawSky();
				renderer::Renderer3D::endScene();
			});
}

void Scene::requestProceduralSky(const component::ProceduralSky& iSky) {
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
	const uint32_t levels = environmentLevelCount();
	const uint32_t width = levels == 1 ? std::min(iSky.resolution, g_headlessSkyWidth) : iSky.resolution;
	const math::vec2ui size{width, std::max(width / 2, 1u)};
	auto [result, task, loading] = requestEnvironment(
			environmentKey({}, true, key),
			[parameters, size,
			 levels](const std::function<bool()>& iCancelled) -> std::optional<renderer::EnvironmentMap> {
				return renderer::EnvironmentMap::build(renderer::renderProceduralSky(parameters, size), levels, 64,
													   iCancelled);
			});
	state.result = std::move(result);
	state.task = task;
	state.loading = loading;
}

void Scene::useShadowMaps(const renderer::RenderGraph::PassContext& iContext) {
	renderer::Renderer3D::setReflectionProbes(m_probeData);
	if (!m_localShadows.spots.empty() || !m_localShadows.points.empty()) {
		for (size_t index = 0; index < m_localShadows.spots.size(); ++index)
			m_localShadows.spots[index].map = iContext.getTexture(m_spotShadowTargets[index]);
		renderer::Renderer3D::setLocalShadows(m_localShadows);
	}
	if (m_shadowSettings.cascadeCount == 0)
		return;
	for (uint32_t index = 0; index < m_shadowSettings.cascadeCount; ++index)
		m_shadowSettings.maps[index] = iContext.getTexture(m_shadowTargets[index]);
	renderer::Renderer3D::setShadow(m_shadowSettings);
}

auto Scene::isInSubtree(entt::entity iHandle, const entt::entity iRoot) const -> bool {
	for (int depth = 0; depth < 64 && iHandle != entt::null; ++depth) {
		if (iHandle == iRoot)
			return true;
		const auto* hierarchy = registry.try_get<component::Hierarchy>(iHandle);
		if (hierarchy == nullptr || hierarchy->parentId == core::UUID{0})
			return false;
		iHandle = static_cast<entt::entity>(findEntityByUUID(hierarchy->parentId));
	}
	return false;
}

void Scene::recordOutlinePasses(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iTarget) {
	using Graph = renderer::RenderGraph;
	if (!m_outline)
		return;
	const Entity root = findEntityByUUID(m_outline->root);
	if (!root)
		return;
	const auto rootHandle = static_cast<entt::entity>(root);
	const auto meshes = registry.view<component::MeshRenderer>();
	if (std::ranges::none_of(meshes, [&](const auto iHandle) -> bool { return isInSubtree(iHandle, rootHandle); }))
		return;
	const Graph::Resource mask = ioGraph.createTarget("outline mask", Graph::TargetFormat::Depth);
	// The occluder depth of the frame, when the occlusion culling made one, spares a depth pass of the whole scene.
	const Graph::Resource known = m_postDepth.isValid() ? m_postDepth : m_occluderDepth;
	const bool reuse = known.isValid();
	const Graph::Resource depth =
			reuse ? known : ioGraph.createTarget("outline scene depth", Graph::TargetFormat::Depth);
	ioGraph.addPass(
			"outline mask", [mask](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(mask); },
			[this, rootHandle](const Graph::PassContext&) -> void {
				m_meshFilterRoot = rootHandle;
				renderShadowCasters(*mp_renderCamera, true);
				m_meshFilterRoot = entt::null;
			});
	if (!reuse)
		ioGraph.addPass(
				"outline scene depth", [depth](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(depth); },
				[this](const Graph::PassContext&) -> void { renderShadowCasters(*mp_renderCamera); });
	ioGraph.addPass(
			"outline",
			[mask, depth, iTarget](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(mask);
				ioBuilder.read(depth);
				ioBuilder.write(iTarget);
			},
			[this, mask, depth](const Graph::PassContext& iContext) -> void {
				renderer::OutlinePass::draw({.mask = iContext.getTexture(mask),
											 .sceneDepth = iContext.getTexture(depth),
											 .color = m_outline ? m_outline->color : math::vec4{1.f, 0.8f, 0.35f, 1.f},
											 .frameSize = iContext.getSize()});
			});
}

void Scene::renderShadowCasters(const renderer::Camera& iCamera, const bool iMeshesOnly) {
	const bool editorMode = status == Status::Editing;
	renderer::Renderer3D::setShadowPass(true);
	const auto& layers = renderer::Renderer::getRenderStack().getLayers();
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		const std::string_view type{layer->getTypeKey()};
		if ((type != "RendererVoxel" && type != "RendererMesh") || (iMeshesOnly && type != "RendererMesh") ||
			!layerHasContent(layer->getName(), index == 0))
			continue;
		layer->onBeginFrame(iCamera);
		m_currentLayerName = layer->getName();
		m_currentLayerIsFirst = index == 0;
		mp_currentLayer = layer.get();
		if (type == "RendererVoxel")
			renderVoxelWorlds(editorMode);
		else
			renderMeshes(editorMode);
		layer->onEndFrame();
	}
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
	renderer::Renderer3D::setShadowPass(false);
}

void Scene::readWorldInputs(renderer::RenderGraph::PassBuilder& ioBuilder) const {
	readShadowTargets(ioBuilder);
	for (const auto& capture: m_probeCaptures) {
		ioBuilder.read(capture.chainTargets.front());
		for (const auto& target: capture.filterTargets) ioBuilder.read(target);
	}
	if (m_occlusionToken.isValid())
		ioBuilder.read(m_occlusionToken);
}

void Scene::recordWorldPasses(renderer::RenderGraph& ioGraph, const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const auto writeScene = [iSceneColor](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(iSceneColor); };
	const auto writeSceneReadShadows = [this, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
		ioBuilder.write(iSceneColor);
		readWorldInputs(ioBuilder);
	};
	const auto& layers = renderer::Renderer::getRenderStack().getLayers();
	const bool editorMode = status == Status::Editing;
	if (layers.empty() || (editorMode && getSelfDrawnLayer() == nullptr && !hasDepthTested2DLayer())) {
		// The editor composite is one world-space 2D pass drawing every entity.
		ioGraph.addPass("editor composite", writeScene, [this](const Graph::PassContext&) -> void {
			renderer::Renderer2DLayer composite{"editor"};
			m_currentLayerName.clear();
			m_currentLayerIsFirst = true;
			mp_currentLayer = nullptr;
			composite.onBeginFrame(*mp_renderCamera);
			composite.onRender(*this);
			render();
			composite.onEndFrame();
		});
		if (!editorMode)
			return;
		// The editor composite above is 2D-only: the 3D voxel and mesh layers draw as passes of their own.
		for (size_t index = 0; index < layers.size(); ++index) {
			const auto& layer = layers[index];
			const std::string_view type{layer->getTypeKey()};
			if (!isWorldLayerType(type) || !layerHasContent(layer->getName(), index == 0))
				continue;
			ioGraph.addPass(
					layer->getName(), writeSceneReadShadows, [this, index](const Graph::PassContext& iContext) -> void {
						useShadowMaps(iContext);
						const auto& stackLayer = renderer::Renderer::getRenderStack().getLayers()[index];
						stackLayer->setViewport(m_viewportSize);
						stackLayer->onBeginFrame(*mp_renderCamera);
						m_currentLayerName = stackLayer->getName();
						m_currentLayerIsFirst = index == 0;
						mp_currentLayer = stackLayer.get();
						if (const std::string_view layerType{stackLayer->getTypeKey()}; layerType == "RendererVoxel")
							renderVoxelWorlds(true);
						else if (layerType == "RendererParticles")
							renderParticles(true);
						else if (layerType == "RendererPlanet")
							renderPlanets(true);
						else
							renderMeshes(true);
						stackLayer->onEndFrame();
						m_currentLayerName.clear();
						m_currentLayerIsFirst = true;
						mp_currentLayer = nullptr;
					});
		}
		return;
	}
	renderer::Renderer2D::resetStats();
	for (size_t index = 0; index < layers.size(); ++index) {
		const auto& layer = layers[index];
		// The raycaster casts from the scene camera: the editor never draws it.
		if (editorMode && std::string_view{layer->getTypeKey()} == "RendererRaycast")
			continue;
		if (!layerHasContent(layer->getName(), index == 0))
			continue;
		if (mp_drawnTarget != nullptr && !mp_drawnTarget->drawsLayer(layer->getName()))
			continue;
		const std::string_view type{layer->getTypeKey()};
		const bool threeD = type == "RendererVoxel" || type == "RendererMesh" || type == "RendererPlanet";
		// Two pointer-sized captures at most: the body stays in the small buffer of `std::function`, no allocation.
		const auto body = [this, index](const Graph::PassContext& iContext) -> void {
			const auto& stackLayer = renderer::Renderer::getRenderStack().getLayers()[index];
			if (const std::string_view layerType{stackLayer->getTypeKey()};
				layerType == "RendererVoxel" || layerType == "RendererMesh" || layerType == "RendererPlanet")
				useShadowMaps(iContext);
			stackLayer->setViewport(m_viewportSize);
			stackLayer->onBeginFrame(*mp_renderCamera);
			m_currentLayerName = stackLayer->getName();
			m_currentLayerIsFirst = index == 0;
			mp_currentLayer = stackLayer.get();
			stackLayer->onRender(*this);
			if (!stackLayer->drawsOwnEntities())
				render();
			stackLayer->onEndFrame();
			m_currentLayerName.clear();
			m_currentLayerIsFirst = true;
			mp_currentLayer = nullptr;
		};
		if (threeD && !editorMode && layer->getPixelArt().isActive())
			recordPixelArtPasses(ioGraph, index, iSceneColor);
		else if (threeD)
			ioGraph.addPass(layer->getName(), writeSceneReadShadows, body);
		else
			ioGraph.addPass(layer->getName(), writeScene, body);
	}
}

void Scene::recordPixelArtPasses(renderer::RenderGraph& ioGraph, const size_t iIndex,
								 const renderer::RenderGraph::Resource iSceneColor) {
	using Graph = renderer::RenderGraph;
	const auto& layer = renderer::Renderer::getRenderStack().getLayers()[iIndex];
	const auto* const bound = renderer::gpu::Framebuffer::getBound();
	const math::vec2ui frameSize = bound != nullptr ? bound->getSpecification().size : m_viewportSize;
	const math::vec2ui size = layer->getPixelArt().getTargetSize(frameSize);
	if (m_pixelArtTargets.size() <= iIndex)
		m_pixelArtTargets.resize(iIndex + 1);
	auto& targets = m_pixelArtTargets[iIndex];
	targets.color = ioGraph.createTarget("pixel art colour", Graph::TargetFormat::Linear, size);
	targets.depth = ioGraph.createTarget("pixel art depth", Graph::TargetFormat::Depth, size);
	ioGraph.addPass(
			layer->getName(),
			[this, iIndex](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.write(m_pixelArtTargets[iIndex].color);
				readWorldInputs(ioBuilder);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				const auto& stackLayer = renderer::Renderer::getRenderStack().getLayers()[iIndex];
				useShadowMaps(iContext);
				stackLayer->setViewport(m_viewportSize);
				stackLayer->onBeginFrame(*mp_renderCamera);
				m_currentLayerName = stackLayer->getName();
				m_currentLayerIsFirst = iIndex == 0;
				mp_currentLayer = stackLayer.get();
				stackLayer->onRender(*this);
				if (!stackLayer->drawsOwnEntities())
					render();
				stackLayer->onEndFrame();
				m_currentLayerName.clear();
				m_currentLayerIsFirst = true;
				mp_currentLayer = nullptr;
			});
	ioGraph.addPass(
			"pixel art depth",
			[this, iIndex](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(m_pixelArtTargets[iIndex].depth); },
			[this, iIndex](const Graph::PassContext&) -> void { renderLayerDepth(iIndex); });
	ioGraph.addPass(
			"pixel art composite",
			[this, iIndex, iSceneColor](Graph::PassBuilder& ioBuilder) -> void {
				ioBuilder.read(m_pixelArtTargets[iIndex].color);
				ioBuilder.read(m_pixelArtTargets[iIndex].depth);
				ioBuilder.write(iSceneColor);
			},
			[this, iIndex](const Graph::PassContext& iContext) -> void {
				const auto settings = renderer::Renderer::getRenderStack().getLayers()[iIndex]->getPixelArt();
				const auto& layerTargets = m_pixelArtTargets[iIndex];
				renderer::PixelArtPass::draw({.color = iContext.getTexture(layerTargets.color),
											  .depth = iContext.getTexture(layerTargets.depth),
											  .size = settings.getTargetSize(iContext.getSize()),
											  .frameSize = iContext.getSize(),
											  .settings = settings});
			});
}

void Scene::renderLayerDepth(const size_t iIndex) {
	const auto& layer = renderer::Renderer::getRenderStack().getLayers()[iIndex];
	renderer::Renderer3D::setShadowPass(true);
	layer->onBeginFrame(*mp_renderCamera);
	m_currentLayerName = layer->getName();
	m_currentLayerIsFirst = iIndex == 0;
	mp_currentLayer = layer.get();
	renderMeshes(status == Status::Editing);
	layer->onEndFrame();
	m_currentLayerName.clear();
	m_currentLayerIsFirst = true;
	mp_currentLayer = nullptr;
	renderer::Renderer3D::setShadowPass(false);
}

void Scene::renderHud(const math::vec2ui& iViewport, const bool iEditorMode) {
	ui::HudPass::render(*this, iViewport, iEditorMode);
}

void Scene::applyLighting2D(const bool iEditorMode, const Layer2DLighting& iLayer) {
	OWL_PROFILE_FUNCTION()

	auto& lighting = m_lighting2D;
	lighting.lights.clear();
	lighting.occluders.clear();
	lighting.ambient = math::vec3{0.f, 0.f, 0.f};
	lighting.groundPlane = iLayer.groundPlane;
	lighting.inScene3D = iLayer.inScene3D;
	lighting.exposureScale = iLayer.inScene3D && mp_renderCamera != nullptr
									 ? std::exp2(-mp_renderCamera->getPostProcess().exposure)
									 : 1.f;
	// On the ground plane the second axis of the lights is the world z.
	const size_t planeRow = iLayer.groundPlane ? 2 : 1;
	bool anyLight = false;
	bool anyAmbient = false;
	const auto toLinear = [](const math::vec3& iColor, const float iIntensity) -> math::vec3 {
		return math::vec3{renderer::ColorEncoder::srgbToLinear(iColor.x()),
						  renderer::ColorEncoder::srgbToLinear(iColor.y()),
						  renderer::ColorEncoder::srgbToLinear(iColor.z())} *
			   iIntensity;
	};
	bool anyShadow = false;
	for (const auto view = registry.view<component::Light2D>(); const auto entity: view) {
		const auto& light = view.get<component::Light2D>(entity);
		const Entity ent{entity, this};
		if (!light.enabled || !isEffectivelyVisible(ent, iEditorMode))
			continue;
		anyLight = true;
		if (light.type == component::Light2D::Type::Ambient) {
			anyAmbient = true;
			lighting.ambient += toLinear(light.color, light.intensity);
			continue;
		}
		if (lighting.lights.size() >= renderer::g_maxLights2D)
			continue;
		const math::mat4 world = getWorldTransform(ent)();
		math::vec2 direction{world(0, 0), world(planeRow, 0)};
		direction = direction.normSq() > 1e-12f ? direction.normalized() : math::vec2{1.f, 0.f};
		const bool spot = light.type == component::Light2D::Type::Spot;
		lighting.lights.push_back({.position = {world(0, 3), world(planeRow, 3)},
								   .height = light.height,
								   .radius = light.radius,
								   .color = toLinear(light.color, light.intensity),
								   .falloff = light.falloff,
								   .direction = direction,
								   .cosInner = spot ? math::cos(light.innerAngle) : 1.f,
								   .cosOuter = spot ? math::cos(std::max(light.outerAngle, light.innerAngle)) : -2.f,
								   .castShadows = light.castShadows,
								   .shadowSoftness = light.shadowSoftness});
		anyShadow = anyShadow || light.castShadows;
	}
	if (!anyLight && !iLayer.inScene3D) {
		renderer::Renderer2D::clearLighting();
		return;
	}
	if (!anyAmbient)
		lighting.ambient = math::vec3{1.f, 1.f, 1.f};
	if (iLayer.inScene3D) {
		const math::vec3 scene = renderer::Renderer3D::getSurfaceLight(math::vec3{0.f, 1.f, 0.f});
		lighting.ambient = math::vec3{lighting.ambient.x() * scene.x(), lighting.ambient.y() * scene.y(),
									  lighting.ambient.z() * scene.z()};
	}
	if (anyShadow && !iLayer.groundPlane) {
		for (const auto view = registry.view<component::SpriteRenderer>(); const auto entity: view) {
			const Entity ent{entity, this};
			if (!view.get<component::SpriteRenderer>(entity).castShadows || !isEffectivelyVisible(ent, iEditorMode) ||
				!layerAccepts(ent))
				continue;
			const math::mat4 world = getWorldTransform(ent)();
			std::array<math::vec2, 4> corners{};
			constexpr std::array<math::vec2, 4> g_unitCorners{math::vec2{-0.5f, -0.5f}, math::vec2{0.5f, -0.5f},
															  math::vec2{0.5f, 0.5f}, math::vec2{-0.5f, 0.5f}};
			for (size_t corner = 0; corner < corners.size(); ++corner) {
				const auto& unit = g_unitCorners[corner];
				corners[corner] = {world(0, 0) * unit.x() + world(0, 1) * unit.y() + world(0, 3),
								   world(1, 0) * unit.x() + world(1, 1) * unit.y() + world(1, 3)};
			}
			for (size_t corner = 0; corner < corners.size(); ++corner)
				lighting.occluders.push_back({.start = corners[corner], .end = corners[(corner + 1) % corners.size()]});
		}
	}
	renderer::Renderer2D::setLighting(lighting);
}

void Scene::render() {
	OWL_PROFILE_FUNCTION()

	const bool editorMode = status == Status::Editing;
	const bool raycastLayer =
			mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererRaycast";
	const bool voxelLayer =
			mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererVoxel";
	const bool meshLayer =
			mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererMesh";
	if (mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererParticles") {
		renderParticles(editorMode);
		return;
	}
	if (mp_currentLayer != nullptr && std::string_view{mp_currentLayer->getTypeKey()} == "RendererPlanet") {
		renderPlanets(editorMode);
		return;
	}

	if (m_currentLayerIsFirst && !raycastLayer && !voxelLayer) {
		if (const auto bgView = registry.view<component::BackgroundTexture>(); !bgView.empty()) {
			if (const auto bgEntity = bgView.front(); isEffectivelyVisible(Entity{bgEntity, this}, editorMode)) {
				const auto& [mode, type, color, topColor, texture] = bgView.get<component::BackgroundTexture>(bgEntity);
				const int i_mode = mode == component::BackgroundTexture::Mode::Skybox ? 3 : static_cast<int>(type);

				renderer::BackgroundRenderer::drawBackground({.mode = i_mode,
															  .color = color,
															  .topColor = topColor,
															  .inverseViewRotation = m_inverseViewRotation,
															  .texture = texture});
			}
		}
	}

	if (voxelLayer) {
		renderVoxelWorlds(editorMode);
		return;
	}

	if (meshLayer) {
		renderMeshes(editorMode);
		return;
	}

	if (raycastLayer) {
		renderRaycastDynamicWalls(editorMode);
		renderRaycastSprites(editorMode);
		return;
	}

	render2D(editorMode);
}

struct Scene::Render2DContext {
	Scene& scene;
	bool editorMode;
	bool turned;
	bool viewSorted;
	renderer::utils::BillboardFrame facing;

	// Sort key of a 2D primitive: its world z (larger is nearer); equal keys keep the submission order.
	[[nodiscard]] auto sortDepthOf(const Entity& iEntity, const int32_t iWorldIndex) const -> float {
		const math::vec3 position = iWorldIndex >= 0
											? math::vec3{scene.m_worldMatrices[static_cast<size_t>(iWorldIndex)](0, 3),
														 scene.m_worldMatrices[static_cast<size_t>(iWorldIndex)](1, 3),
														 scene.m_worldMatrices[static_cast<size_t>(iWorldIndex)](2, 3)}
											: scene.getWorldTransform(iEntity).translation();
		return viewSorted ? renderer::utils::viewSortKey(facing, position) : position.z();
	}

	// The world transform of a primitive of a turned layer faces the camera, keeping its size and its own z rotation.
	[[nodiscard]] auto turnedTransform(const Entity& iEntity) const -> math::Transform {
		const math::Transform world = scene.getWorldTransform(iEntity);
		return math::Transform{renderer::utils::billboardMatrix(
				facing, world.translation(), world.scale(),
				iEntity.getComponent<component::Transform>().transform.rotation().z())};
	}

	// A primitive drawn from the GPU world matrices takes an empty transform; the others give theirs.
	[[nodiscard]] auto drawTransform(const Entity& iEntity, const int32_t iWorldIndex) const -> math::Transform {
		if (turned)
			return turnedTransform(iEntity);
		return iWorldIndex < 0 ? scene.getWorldTransform(iEntity) : math::Transform{};
	}

	[[nodiscard]] auto worldIndexOf(const Entity& iEntity) const -> int32_t {
		return turned ? -1 : static_cast<int32_t>(scene.getWorldIndex(iEntity));
	}

	[[nodiscard]] auto accepts(const Entity& iEntity) const -> bool {
		return scene.isEffectivelyVisible(iEntity, editorMode) && scene.layerAccepts(iEntity);
	}

	void drawSprites() const {
		for (const auto group = scene.registry.group<component::Transform>(entt::get<component::SpriteRenderer>);
			 auto entity: group) {
			if (!isMarkedVisible(scene.m_spriteVisible, entity))
				continue;
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, sprite] = group.get<component::Transform, component::SpriteRenderer>(entity);
			const auto worldIndex = worldIndexOf(ent);

			renderer::Renderer2D::drawQuad({.transform = drawTransform(ent, worldIndex),
											.worldIndex = worldIndex,
											.color = sprite.color,
											.texture = sprite.texture,
											.tilingFactor = sprite.tilingFactor,
											.entityId = static_cast<int>(entity),
											.depth = sortDepthOf(ent, worldIndex),
											.normalMap = sprite.normalMap,
											.lit = sprite.lit,
											.shadowCaster = sprite.castShadows});
		}
	}

	void drawAnimatedSprites() const {
		for (const auto view = scene.registry.view<component::Transform, component::AnimatedSpriteRenderer>();
			 auto entity: view) {
			if (!isMarkedVisible(scene.m_spriteVisible, entity))
				continue;
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, anim] = view.get<component::Transform, component::AnimatedSpriteRenderer>(entity);
			const auto worldIndex = worldIndexOf(ent);
			const uint32_t safeCols = std::max(anim.columns, 1u);
			const uint32_t safeRows = std::max(anim.rows, 1u);
			const uint32_t frame = std::clamp(anim.m_currentFrame, anim.firstFrame, anim.lastFrame);
			const uint32_t col = frame % safeCols;
			const uint32_t row = frame / safeCols;
			const float uMin = static_cast<float>(col) / static_cast<float>(safeCols);
			const float uMax = static_cast<float>(col + 1) / static_cast<float>(safeCols);
			const float vMax = 1.0f - static_cast<float>(row) / static_cast<float>(safeRows);
			const float vMin = 1.0f - static_cast<float>(row + 1) / static_cast<float>(safeRows);

			renderer::Renderer2D::drawQuad({.transform = drawTransform(ent, worldIndex),
											.worldIndex = worldIndex,
											.color = anim.color,
											.texture = anim.texture,
											.textureCoords = {math::vec2{uMin, vMin}, math::vec2{uMax, vMin},
															  math::vec2{uMax, vMax}, math::vec2{uMin, vMax}},
											.entityId = static_cast<int>(entity),
											.depth = sortDepthOf(ent, worldIndex),
											.lit = anim.lit});
		}
	}

	void drawCircles() const {
		for (const auto view = scene.registry.view<component::Transform, component::CircleRenderer>();
			 auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, circle] = view.get<component::Transform, component::CircleRenderer>(entity);
			const auto worldIndex = worldIndexOf(ent);

			renderer::Renderer2D::drawCircle({.transform = drawTransform(ent, worldIndex),
											  .worldIndex = worldIndex,
											  .color = circle.color,
											  .thickness = circle.thickness,
											  .fade = circle.fade,
											  .entityId = static_cast<int>(entity),
											  .depth = sortDepthOf(ent, worldIndex)});
		}
	}

	// drawString always uses the transient buffer (per-glyph local matrices), so worldIndex is left default.
	void drawTexts() const {
		for (const auto view = scene.registry.view<component::Transform, component::Text>(); auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			auto [transform, text] = view.get<component::Transform, component::Text>(entity);
			const math::Transform worldTransform = turned ? turnedTransform(ent) : scene.getWorldTransform(ent);

			renderer::Renderer2D::drawString(
					{.transform = uniformTextTransform(worldTransform),
					 .text = text.text,
					 .font = text.font,
					 .color = text.color,
					 .layout = {.kerning = text.kerning, .lineSpacing = text.lineSpacing},
					 .entityId = static_cast<int>(entity),
					 .depth = viewSorted ? renderer::utils::viewSortKey(facing, worldTransform.translation())
										 : worldTransform.translation().z(),
					 .outlineColor = text.outlineColor,
					 .outlineWidth = text.outlineWidth,
					 .backgroundColor = text.backgroundColor,
					 .backgroundPadding = text.backgroundPadding});
		}
	}

	// Pushwall plates override the entity's scale to a 1-cell square, so the cached world matrix doesn't match.
	void drawPushWalls() const {
		for (const auto view = scene.registry.view<component::Transform, component::RaycastPushWall>();
			 auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			const auto& push = view.get<component::RaycastPushWall>(entity);
			if (!push.tileset || !push.tileset->texture)
				continue;
			math::Transform worldTransform = scene.getWorldTransform(ent);
			worldTransform.scale().x() = 1.f;
			worldTransform.scale().y() = 1.f;
			const auto corners = push.tileset->getTileUv(push.tileIndex);
			renderer::Renderer2D::drawQuad({.transform = worldTransform,
											.color = math::vec4{1.f, 1.f, 1.f, 1.f},
											.texture = push.tileset->texture,
											.textureCoords = corners,
											.entityId = static_cast<int>(entity)});
		}
	}

	// Door plates use a non-uniform scale baked in CPU-side, so they keep the transient path.
	void drawDoors() const {
		for (const auto view = scene.registry.view<component::Transform, component::RaycastDoor>(); auto entity: view) {
			const Entity ent{entity, &scene};
			if (!accepts(ent))
				continue;
			const auto& door = view.get<component::RaycastDoor>(entity);
			if (!door.tileset || !door.tileset->texture)
				continue;
			const auto worldTransform = scene.getWorldTransform(ent);
			const float cx = worldTransform.translation().x();
			const float cy = worldTransform.translation().y();
			const float cz = worldTransform.translation().z();
			using OD = component::RaycastDoor::OpeningDirection;
			const bool slideAlongY = (door.openingDirection == OD::North || door.openingDirection == OD::South);
			constexpr float kPlateSpriteThickness = 0.18f;
			math::Transform plateTr;
			plateTr.translation() = math::vec3{cx, cy, cz};
			plateTr.scale() = math::vec3{slideAlongY ? kPlateSpriteThickness : 1.f,
										 slideAlongY ? 1.f : kPlateSpriteThickness, 1.f};
			const auto corners = door.tileset->getTileUv(door.faceTileIndex);
			renderer::Renderer2D::drawQuad({.transform = plateTr,
											.color = math::vec4{1.f, 1.f, 1.f, 1.f},
											.texture = door.tileset->texture,
											.textureCoords = corners,
											.entityId = static_cast<int>(entity)});
		}
	}
};

void Scene::render2D(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const auto* const layer2D = dynamic_cast<const renderer::Renderer2DLayer*>(mp_currentLayer);
	const auto billboard = layer2D != nullptr && layer2D->getSpace() == renderer::Renderer2DLayer::Space::World
								   ? layer2D->getBillboard()
								   : renderer::Renderer2DLayer::Billboard::None;
	const bool turned = billboard != renderer::Renderer2DLayer::Billboard::None;
	// A depth-tested or turned layer is a 3D one: its primitives sort by their distance to the camera.
	const bool viewSorted = turned || (layer2D != nullptr && layer2D->isDepthTested());
	const renderer::utils::BillboardFrame facing =
			layer2D != nullptr ? renderer::utils::makeBillboardFrame(billboard, layer2D->getCameraWorld())
							   : renderer::utils::BillboardFrame{};
	applyLighting2D(iEditorMode, {.groundPlane = turned, .inScene3D = viewSorted});
	const Render2DContext context{*this, iEditorMode, turned, viewSorted, facing};
	m_cullingStats.spritesInFrustum =
			markVisible(m_spriteIndex, renderer::Renderer2D::getViewProjection(), m_spriteVisible);
	// Draw sprites; the first owning group sorts the `Transform` pool, which the world slots follow.
	m_worldLayoutDirty = m_worldLayoutDirty || !registry.owned<component::Transform>();
	context.drawSprites();
	context.drawAnimatedSprites();
	context.drawCircles();
	context.drawTexts();
	context.drawPushWalls();
	context.drawDoors();
}

void Scene::prepareTilemapRenderData() {
	OWL_PROFILE_FUNCTION()

	resolveAllTilemapAssets();
	renderer::RendererTilemap::beginPrepare();
	renderer::RendererIsometric::beginPrepare();
	const bool editorMode = status == Status::Editing;
	for (const auto view = registry.view<component::Tilemap>(); const auto entity: view) {
		const auto& asset = view.get<component::Tilemap>(entity).asset;
		if (!asset || !asset->tileset || !asset->tileset->texture)
			continue;
		if (!isEffectivelyVisible(Entity{entity, this}, editorMode))
			continue;
		// An isometric tileset is drawn by the isometric layer from its own chunk buffers.
		if (asset->tileset->kind == Tileset::Kind::Isometric)
			renderer::RendererIsometric::prepareTilemap(*asset);
		else
			renderer::RendererTilemap::prepareTilemap(*asset);
	}
}

void Scene::prepareVoxelRenderData() {
	OWL_PROFILE_FUNCTION()

	// Ensure tileset atlases are resolved before meshing (gated/cheap).
	resolveAllTilemapAssets();
	if (mp_engineContext == nullptr)
		return;
	auto& cache = mp_engineContext->getVoxelMeshCache();
	renderer::RendererVoxel::beginPrepare(cache);
	for (const auto view = registry.view<component::VoxelWorld>(); const auto entity: view)
		renderer::RendererVoxel::prepareWorld(cache, view.get<component::VoxelWorld>(entity), static_cast<int>(entity));
}

void Scene::prepareMeshRenderData() {
	OWL_PROFILE_FUNCTION()

	if (mp_engineContext == nullptr)
		return;
	auto& cache = mp_engineContext->getMeshCache();
	auto& library = mp_engineContext->getMaterialLibrary();
	for (const auto view = registry.view<component::MeshRenderer>(); const auto entity: view) {
		auto& meshRenderer = view.get<component::MeshRenderer>(entity);
		if (meshRenderer.mesh && meshRenderer.mesh->isStale()) {
			meshRenderer.mesh.reset();
			m_spatialDirty = true;
			for (auto& slot: meshRenderer.materials) slot.invalidate();
		}
		if (!meshRenderer.mesh) {
			meshRenderer.mesh = cache.get(meshRenderer.meshPath);
			m_spatialDirty = m_spatialDirty || meshRenderer.mesh != nullptr;
		}
		if (!meshRenderer.mesh)
			continue;
		const auto& submeshes = meshRenderer.mesh->getSubmeshes();
		if (meshRenderer.materials.size() < submeshes.size())
			meshRenderer.materials.resize(submeshes.size());
		for (size_t index = 0; index < submeshes.size(); ++index) {
			auto& slot = meshRenderer.materials[index];
			if (!slot.resolved || slot.generation != library.getGeneration())
				resolveMaterialSlot(meshRenderer, index, library);
			std::ignore = meshRenderer.mesh->getSubmeshMesh(index, slot.resolved->isBlended());
		}
	}
}

namespace {
// Local box of a sprite quad: the unit square centred on its origin, flat.
const math::box3f g_spriteLocalBox{math::vec3{-0.5f, -0.5f, 0.f}, math::vec3{0.5f, 0.5f, 0.f}};

}// namespace

void Scene::onSpatialComponentChanged([[maybe_unused]] entt::registry& ioRegistry,
									  [[maybe_unused]] const entt::entity iEntity) {
	m_spatialDirty = true;
	// The sprite pass owns the `Transform` pool through a group: it reorders the pool when a sprite comes or goes.
	m_worldLayoutDirty = true;
}

void Scene::onWorldLayoutChanged([[maybe_unused]] entt::registry& ioRegistry,
								 [[maybe_unused]] const entt::entity iEntity) {
	m_worldLayoutDirty = true;
}

void Scene::updateSpatialIndex() {
	OWL_PROFILE_FUNCTION()

	// Nothing added, removed, replaced nor moved since the last update: the indexes are current.
	if (!m_spatialDirty && !m_worldMoved)
		return;
	m_spatialDirty = false;
	m_worldMoved = false;
	++m_spatialPass;
	m_spatialJobs.clear();
	const auto refile = [this](std::vector<SpatialEntry>& ioEntries, data::geometry::LooseOctree& ioIndex,
							   const entt::entity iEntity, const void* iSource, const math::box3f& iLocalBox) -> void {
		const auto index = static_cast<uint32_t>(entt::to_entity(iEntity));
		// The nodes `prepareWorldTransforms` checked this pass are current: no walk up the hierarchy again.
		const WorldNode* node = index < m_worldNodes.size() && m_worldNodes[index].handle == iEntity &&
												m_worldNodes[index].checkedPass == m_worldPass
										? &m_worldNodes[index]
										: resolveWorldNode(iEntity, core::UUID{0});
		if (node == nullptr)
			return;
		if (index >= ioEntries.size())
			ioEntries.resize(std::max<size_t>(index + 1, ioEntries.size() * 2));
		auto& entry = ioEntries[index];
		if (entry.handle != iEntity || entry.stamp != node->stamp || entry.source != iSource) {
			m_spatialJobs.push_back({.tree = &ioIndex, .index = index, .localBox = iLocalBox});
			entry.handle = iEntity;
			entry.stamp = node->stamp;
			entry.source = iSource;
		}
		entry.pass = m_spatialPass;
	};
	for (const auto view = registry.view<component::Transform, component::MeshRenderer>(); const auto entity: view) {
		const auto& meshRenderer = view.get<component::MeshRenderer>(entity);
		if (!meshRenderer.mesh)
			continue;
		const auto& geometry = meshRenderer.mesh->getGeometry();
		refile(m_meshEntries, m_meshIndex, entity, meshRenderer.mesh.get(),
			   math::box3f{geometry.boundsMin, geometry.boundsMax});
	}
	for (const auto entity: registry.view<component::Transform, component::SpriteRenderer>())
		refile(m_spriteEntries, m_spriteIndex, entity, nullptr, g_spriteLocalBox);
	for (const auto entity: registry.view<component::Transform, component::AnimatedSpriteRenderer>())
		refile(m_spriteEntries, m_spriteIndex, entity, nullptr, g_spriteLocalBox);
	// The boxes are independent of one another; the octree is filed serially, in the walk order.
	m_spatialBoxes.resize(m_spatialJobs.size());
	const auto computeBoxes = [this](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t i = iBegin; i < iEnd; ++i)
			m_spatialBoxes[i] =
					math::transformBox(m_worldNodes[m_spatialJobs[i].index].world, m_spatialJobs[i].localBox);
	};
	if (mp_taskScheduler != nullptr && m_spatialJobs.size() >= m_parallelMinEntities)
		mp_taskScheduler->parallelFor(m_spatialJobs.size(), g_ParallelChunkEntities, computeBoxes);
	else
		computeBoxes(0, m_spatialJobs.size());
	for (size_t i = 0; i < m_spatialJobs.size(); ++i)
		m_spatialJobs[i].tree->insert(m_spatialJobs[i].index, m_spatialBoxes[i]);
	const auto sweep = [this](std::vector<SpatialEntry>& ioEntries, data::geometry::LooseOctree& ioIndex) -> void {
		for (size_t index = 0; index < ioEntries.size(); ++index) {
			if (auto& entry = ioEntries[index]; entry.handle != entt::null && entry.pass != m_spatialPass) {
				ioIndex.remove(static_cast<uint32_t>(index));
				entry = {};
			}
		}
	};
	sweep(m_meshEntries, m_meshIndex);
	sweep(m_spriteEntries, m_spriteIndex);
	m_cullingStats.meshesIndexed = static_cast<uint32_t>(m_meshIndex.size());
	m_cullingStats.spritesIndexed = static_cast<uint32_t>(m_spriteIndex.size());
}

auto Scene::markVisible(const data::geometry::LooseOctree& iIndex, const math::mat4& iViewProjection, VisibleSet& ioSet)
		-> uint32_t {
	OWL_PROFILE_FUNCTION()

	if (ioSet.valid && ioSet.generation == iIndex.getGeneration() && ioSet.viewProjection == iViewProjection)
		return ioSet.all ? static_cast<uint32_t>(iIndex.size()) : static_cast<uint32_t>(ioSet.ids.size());
	if (!ioSet.all) {
		for (const uint32_t id: ioSet.ids) ioSet.marks[id] = 0;
	}
	ioSet.ids.clear();
	ioSet.valid = true;
	ioSet.generation = iIndex.getGeneration();
	ioSet.viewProjection = iViewProjection;
	const auto frustum = math::Frustum::fromViewProjection(iViewProjection);
	// Everything filed is in view (a 2D scene on one screen): no box to test, no mark to set.
	ioSet.all = iIndex.size() == 0 || frustum.classify(iIndex.getContentBounds()) == math::Containment::Inside;
	if (ioSet.all)
		return static_cast<uint32_t>(iIndex.size());
	iIndex.query(frustum, ioSet.ids);
	ioSet.all = ioSet.ids.size() == iIndex.size();
	if (ioSet.all)
		return static_cast<uint32_t>(ioSet.ids.size());
	for (const uint32_t id: ioSet.ids) {
		if (id >= ioSet.marks.size())
			ioSet.marks.resize(std::max<size_t>(id + 1, ioSet.marks.size() * 2), 0);
		ioSet.marks[id] = 1;
	}
	return static_cast<uint32_t>(ioSet.ids.size());
}

auto Scene::isMarkedVisible(const VisibleSet& iSet, const entt::entity iEntity) -> bool {
	if (iSet.all)
		return true;
	const auto index = static_cast<size_t>(entt::to_entity(iEntity));
	return index < iSet.marks.size() && iSet.marks[index] != 0;
}

void Scene::resolveMaterialSlot(component::MeshRenderer& ioMeshRenderer, const size_t iSlot,
								renderer::MaterialLibrary& ioLibrary) {
	auto& slot = ioMeshRenderer.materials[iSlot];
	shared<const renderer::Material> base = slot.material.empty() ? nullptr : ioLibrary.get(slot.material);
	if (!base)
		base = ioMeshRenderer.mesh->getFileMaterial(iSlot);
	renderer::MaterialOverrides overrides = slot.overrides;
	if (ioMeshRenderer.transparent && !overrides.has(renderer::MaterialField::AlphaMode)) {
		overrides.values.alphaMode = renderer::AlphaMode::Blend;
		overrides.set(renderer::MaterialField::AlphaMode);
	}
	const bool ownTexture = ioMeshRenderer.texture && !slot.overrides.has(renderer::MaterialField::BaseColorMap);
	slot.generation = ioLibrary.getGeneration();
	// A slot that changes nothing shares its material: the mesh pass instances the entities drawing the same one.
	if (overrides.isEmpty() && !ownTexture) {
		slot.resolved = base;
		return;
	}
	auto material = overrides.isEmpty() ? *base : base->withOverrides(overrides);
	if (ownTexture)
		material = material.withTexture(renderer::MaterialMap::BaseColor, ioMeshRenderer.texture);
	slot.resolved = mkShared<const renderer::Material>(std::move(material));
}

auto Scene::getScreenSize(const renderer::MeshResource& iMesh, const math::mat4& iModel) const -> float {
	const auto& geometry = iMesh.getGeometry();
	float scale = 0.f;
	for (size_t col = 0; col < 3; ++col)
		scale = std::max(scale, math::vec3{iModel(0, col), iModel(1, col), iModel(2, col)}.norm());
	const float radius = (geometry.boundsMax - geometry.boundsMin).norm() * 0.5f * scale;
	const math::vec3 centre = (geometry.boundsMin + geometry.boundsMax) * 0.5f;
	const math::vec4 world = iModel * math::vec4{centre.x(), centre.y(), centre.z(), 1.f};
	const math::vec4 clip = m_lodViewProjection * world;
	const float rowScale =
			math::vec3{m_lodViewProjection(1, 0), m_lodViewProjection(1, 1), m_lodViewProjection(1, 2)}.norm();
	const float depth = std::max(clip.w(), 1e-4f);
	return radius * rowScale / depth;
}

void Scene::renderMeshes(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (!renderer::Renderer3D::isShadowPass())
		m_lodViewProjection = renderer::Renderer3D::getViewProjection();
	m_cullingStats.meshesInFrustum = markVisible(m_meshIndex, renderer::Renderer3D::getViewProjection(), m_meshVisible);
	// An agent of a depth-sorted area (or its child) is drawn flat at the depth of its feet: hidden whole or not at all.
	const auto flatInDepth = [this](const entt::entity iEntity) -> bool {
		const auto* agent = registry.try_get<component::WalkAgent>(iEntity);
		if (agent == nullptr) {
			const auto* hierarchy = registry.try_get<component::Hierarchy>(iEntity);
			if (hierarchy == nullptr || hierarchy->parentId == core::UUID{0})
				return false;
			const Entity parent = findEntityByUUID(hierarchy->parentId);
			agent = parent ? registry.try_get<component::WalkAgent>(static_cast<entt::entity>(parent)) : nullptr;
		}
		if (agent == nullptr)
			return false;
		const Entity area = findEntityByUUID(agent->area);
		return area && area.hasComponent<component::WalkArea>() && area.getComponent<component::WalkArea>().depthSort;
	};
	for (const auto view = registry.view<component::Transform, component::MeshRenderer>(); const auto entity: view) {
		if (!isMarkedVisible(m_meshVisible, entity))
			continue;
		const Entity ent{entity, this};
		if (!isEffectivelyVisible(ent, iEditorMode) || !layerAccepts(ent))
			continue;
		if (m_meshFilterRoot != entt::null && !isInSubtree(entity, m_meshFilterRoot))
			continue;
		auto& meshRenderer = view.get<component::MeshRenderer>(entity);
		if (!meshRenderer.mesh)
			continue;
		const math::mat4 model = getWorldTransform(ent)();
		auto& mesh = *meshRenderer.mesh;
		const size_t lod = mesh.getLodCount() > 0 ? mesh.selectLod(getScreenSize(mesh, model)) : 0;
		const auto* animator = registry.try_get<component::Animator>(entity);
		const bool skinned =
				mesh.isSkinned() && animator != nullptr && animator->hasPose(mesh.getSkeleton()->getBoneCount());
		const uint32_t firstMatrix = skinned ? renderer::RendererMesh::pushSkin(animator->skinMatrices) : 0;
		const bool flat = flatInDepth(entity);
		const auto submeshCount = std::min(mesh.getSubmeshes().size(), meshRenderer.materials.size());
		for (size_t index = 0; index < submeshCount; ++index) {
			const auto& slot = meshRenderer.materials[index];
			if (!slot.resolved)
				continue;
			const renderer::MeshDrawParams params{.tint = meshRenderer.color,
												  .entityId = static_cast<int>(entity),
												  .material = slot.resolved.get(),
												  .flatDepth = flat};
			if (skinned)
				renderer::RendererMesh::drawSkinnedSubmesh(mesh, index, lod, model, firstMatrix, params);
			else
				renderer::RendererMesh::drawSubmesh(mesh, index, lod, model, params);
		}
	}
}

void Scene::renderVoxelWorlds(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	if (mp_engineContext == nullptr)
		return;
	for (const auto view = registry.view<component::Transform, component::VoxelWorld>(); const auto entity: view) {
		const Entity ent{entity, this};
		if (!isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		auto& voxelWorld = view.get<component::VoxelWorld>(entity);
		const math::Transform worldTransform = getWorldTransform(ent);
		renderer::RendererVoxel::drawVoxelWorld(mp_engineContext->getVoxelMeshCache(), voxelWorld, worldTransform,
												static_cast<int>(entity));
	}
}

namespace {

auto hasProceduralVoxelWorld(const entt::registry& iRegistry) -> bool {
	return std::ranges::any_of(iRegistry.view<component::VoxelWorld>(), [&](const entt::entity iEntity) -> bool {
		return iRegistry.get<component::VoxelWorld>(iEntity).proceduralTerrain;
	});
}

// Install chunks finished on worker threads (main thread; the worlds are only mutated here).
void installFinishedVoxelChunks(entt::registry& ioRegistry, VoxelStreamState& ioStream) {
	const auto key = &component::VoxelWorld::chunkKey;
	std::vector<CompletedVoxelChunk> done;
	{
		const std::lock_guard<std::mutex> lock{ioStream.mutex};
		done.swap(ioStream.completed);
	}
	for (auto& finished: done) {
		const auto entity = static_cast<entt::entity>(finished.entityId);
		if (!ioRegistry.valid(entity) || !ioRegistry.any_of<component::VoxelWorld>(entity))
			continue;
		auto& vw = ioRegistry.get<component::VoxelWorld>(entity);
		// Not pending any more (streamed out or regenerated) or generated with older parameters: stale, drop it.
		if (vw.pendingChunks.erase(key(finished.coord)) == 0 || !vw.proceduralTerrain || !finished.chunk ||
			finished.params != vw.terrain)
			continue;
		vw.world.insertChunk(finished.coord, std::move(*finished.chunk));
	}
}

// Queue missing chunks for async generation (budgeted; pendingChunks avoids re-queuing in-flight ones).
void queueMissingVoxelChunks(component::VoxelWorld& ioWorld, const int iEntityId, const math::vec3i& iCamChunk,
							 const int32_t iRadius, const int32_t iHeight, int32_t& ioBudget,
							 const shared<VoxelStreamState>& iSink) {
	const auto key = &component::VoxelWorld::chunkKey;
	auto& scheduler = app::Application::get().getTaskScheduler();
	for (int32_t dy = -iHeight; dy <= iHeight && ioBudget > 0; ++dy) {
		for (int32_t dz = -iRadius; dz <= iRadius && ioBudget > 0; ++dz) {
			for (int32_t dx = -iRadius; dx <= iRadius && ioBudget > 0; ++dx) {
				const math::vec3i coord{iCamChunk.x() + dx, iCamChunk.y() + dy, iCamChunk.z() + dz};
				const uint64_t k = key(coord);
				if (ioWorld.world.getChunk(coord) || ioWorld.pendingChunks.contains(k))
					continue;
				ioWorld.pendingChunks.insert(k);
				--ioBudget;
				const data::voxel::TerrainParams params = ioWorld.terrain;
				scheduler.pushTask(core::task::Task{[params, coord, sink = iSink, iEntityId]() -> void {
					auto chunk = mkShared<data::voxel::Chunk>(coord);
					data::voxel::TerrainGenerator{params}.generateChunk(*chunk, coord);
					const std::lock_guard<std::mutex> lock{sink->mutex};
					sink->completed.push_back(CompletedVoxelChunk{.entityId = iEntityId,
																  .coord = coord,
																  .params = params,
																  .chunk = chunk});
				}});
			}
		}
	}
}

// Unload chunks (and forget pending ones) that drifted outside the radius (+1 chunk of hysteresis), edited ones kept.
void unloadFarVoxelChunks(component::VoxelWorld& ioWorld, const math::vec3i& iCamChunk, const int32_t iRadius,
						  const int32_t iHeight) {
	const auto key = &component::VoxelWorld::chunkKey;
	const auto outside = [&](const math::vec3i& iCoord) -> bool {
		return std::abs(iCoord.x() - iCamChunk.x()) > iRadius + 1 ||
			   std::abs(iCoord.z() - iCamChunk.z()) > iRadius + 1 || std::abs(iCoord.y() - iCamChunk.y()) > iHeight + 1;
	};
	for (const auto& coord: ioWorld.world.chunkCoordinates()) {
		if (outside(coord) && !ioWorld.editedChunks.contains(key(coord)))
			ioWorld.world.removeChunk(coord);
	}
	std::erase_if(ioWorld.pendingChunks,
				  [&](const uint64_t iKey) -> bool { return outside(component::VoxelWorld::chunkCoordinate(iKey)); });
}

}// namespace

void Scene::updateVoxelStreaming(const math::vec3& iCameraWorldPos) {
	OWL_PROFILE_FUNCTION()

	if (!hasProceduralVoxelWorld(registry))
		return;
	if (!m_voxelStream)
		m_voxelStream = mkShared<VoxelStreamState>();
	installFinishedVoxelChunks(registry, *m_voxelStream);

	constexpr int32_t kMaxPushPerFrame = 16;
	int32_t budget = kMaxPushPerFrame;
	const math::vec3i camBlock{static_cast<int32_t>(std::floor(iCameraWorldPos.x())),
							   static_cast<int32_t>(std::floor(iCameraWorldPos.y())),
							   static_cast<int32_t>(std::floor(iCameraWorldPos.z()))};
	for (const auto view = registry.view<component::VoxelWorld>(); const auto entity: view) {
		auto& vw = view.get<component::VoxelWorld>(entity);
		if (!vw.proceduralTerrain)
			continue;
		const bool editorMode = status == Status::Editing;
		const int32_t r = std::max(0, editorMode ? vw.editorStreamRadius : vw.streamRadius);
		const int32_t h = std::max(0, editorMode ? vw.editorStreamHeight : vw.streamHeight);
		const math::vec3i camChunk = data::voxel::worldToChunk(camBlock);
		queueMissingVoxelChunks(vw, static_cast<int>(entity), camChunk, r, h, budget, m_voxelStream);
		unloadFarVoxelChunks(vw, camChunk, r, h);
	}
}

void Scene::setShowCrosshair(const bool iShow) { m_showCrosshair = iShow; }

void Scene::showToast(const std::string& iMessage, const float iSeconds) {
	m_toastMessage = iMessage;
	m_toastTimer = iSeconds;
}

void Scene::renderOverlays(const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	const bool navigationDebug = m_navigation != nullptr && m_navigation->isDebugVisible();
	if (navigationDebug) {
		// The graph lies on the ground of the isometric view: the lines go through the camera the isometric layer draws with.
		std::optional<renderer::IsometricCamera> isometricCamera;
		for (const auto& layer: renderer::Renderer::getRenderStack().getLayers()) {
			if (const auto* isometric = dynamic_cast<const renderer::RendererIsometricLayer*>(layer.get());
				isometric != nullptr) {
				isometricCamera = isometric->makeCamera(iCamera);
				break;
			}
		}
		renderer::Renderer2D::beginScene(isometricCamera.has_value() ? *isometricCamera : iCamera);
		nav::drawNavigationGraph(*this);
		nav::drawNavigationRoutes(*this);
		nav::drawWalkAreas(*this);
		nav::drawNavMeshes(*this);
		renderer::Renderer2D::endScene();
	}
	if (!m_hasVoxelHighlight && !m_showCrosshair && !m_interactionHighlight)
		return;
	const math::vec4 cameraPos4 = inverse(iCamera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 cameraPos{cameraPos4.x(), cameraPos4.y(), cameraPos4.z()};
	renderer::Renderer2D::beginScene(iCamera);

	if (m_hasVoxelHighlight) {
		constexpr float pad = 0.004f;
		const float lx = static_cast<float>(m_voxelHighlightBlock.x()) - pad;
		const float ly = static_cast<float>(m_voxelHighlightBlock.y()) - pad;
		const float lz = static_cast<float>(m_voxelHighlightBlock.z()) - pad;
		const float hx = lx + 1.f + 2.f * pad;
		const float hy = ly + 1.f + 2.f * pad;
		const float hz = lz + 1.f + 2.f * pad;
		const std::array<math::vec3, 8> c{math::vec3{lx, ly, lz}, math::vec3{hx, ly, lz}, math::vec3{hx, hy, lz},
										  math::vec3{lx, hy, lz}, math::vec3{lx, ly, hz}, math::vec3{hx, ly, hz},
										  math::vec3{hx, hy, hz}, math::vec3{lx, hy, hz}};
		struct Face {
			math::vec3i normal;
			std::array<int, 4> corners;
		};
		constexpr std::array<Face, 6> faces{Face{{0, 0, -1}, {0, 1, 2, 3}}, Face{{0, 0, 1}, {4, 5, 6, 7}},
											Face{{0, -1, 0}, {0, 1, 5, 4}}, Face{{0, 1, 0}, {3, 2, 6, 7}},
											Face{{-1, 0, 0}, {0, 3, 7, 4}}, Face{{1, 0, 0}, {1, 2, 6, 5}}};
		const math::vec4 color{0.96f, 0.96f, 1.f, 0.9f};
		// Outline only the face the ray hit (its outward normal matches the recorded hit normal).
		for (const auto& face: faces) {
			if (face.normal != m_voxelHighlightNormal)
				continue;
			for (size_t e = 0; e < 4; ++e)
				renderer::Renderer2D::drawLine({.point1 = c[static_cast<size_t>(face.corners[e])],
												.point2 = c[static_cast<size_t>(face.corners[(e + 1) % 4])],
												.color = color});
		}
	}

	if (m_interactionHighlight) {
		constexpr float pad = 0.01f;
		const math::vec3 low = m_interactionHighlight->min() - math::vec3{pad, pad, pad};
		const math::vec3 high = m_interactionHighlight->max() + math::vec3{pad, pad, pad};
		const std::array<math::vec3, 8> corner{
				math::vec3{low.x(), low.y(), low.z()},    math::vec3{high.x(), low.y(), low.z()},
				math::vec3{high.x(), high.y(), low.z()},  math::vec3{low.x(), high.y(), low.z()},
				math::vec3{low.x(), low.y(), high.z()},   math::vec3{high.x(), low.y(), high.z()},
				math::vec3{high.x(), high.y(), high.z()}, math::vec3{low.x(), high.y(), high.z()}};
		constexpr std::array<std::pair<size_t, size_t>, 12> edges{
				{{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}}};
		const math::vec4 color{1.f, 0.82f, 0.4f, 0.95f};
		for (const auto& [from, to]: edges)
			renderer::Renderer2D::drawLine({.point1 = corner[from], .point2 = corner[to], .color = color});
	}

	if (m_showCrosshair) {
		const math::mat4 invView = inverse(iCamera.getView());
		const auto toWorldDir = [&](const float iX, const float iY, const float iZ) -> math::vec3 {
			const math::vec4 v = invView * math::vec4{iX, iY, iZ, 0.f};
			return math::vec3{v.x(), v.y(), v.z()}.normalized();
		};
		const math::vec3 right = toWorldDir(1.f, 0.f, 0.f);
		const math::vec3 up = toWorldDir(0.f, 1.f, 0.f);
		const math::vec3 forward = toWorldDir(0.f, 0.f, -1.f);
		// Size the cross from the vertical FOV so it keeps a constant on-screen size at the fixed placement distance.
		const float proj11 = iCamera.getProjection()(1, 1);
		constexpr float distance = 1.f;
		const float halfHeight = proj11 > 0.001f ? distance / proj11 : distance * 0.4f;
		const float arm = halfHeight * 0.03f;
		const float gap = arm * 0.35f;
		const math::vec3 center = cameraPos + forward * distance;
		const math::vec4 color{1.f, 1.f, 1.f, 0.9f};
		renderer::Renderer2D::drawLine(
				{.point1 = center - right * arm, .point2 = center - right * gap, .color = color});
		renderer::Renderer2D::drawLine(
				{.point1 = center + right * gap, .point2 = center + right * arm, .color = color});
		renderer::Renderer2D::drawLine({.point1 = center - up * arm, .point2 = center - up * gap, .color = color});
		renderer::Renderer2D::drawLine({.point1 = center + up * gap, .point2 = center + up * arm, .color = color});
	}

	renderer::Renderer2D::endScene();
}

void Scene::renderToast() {
	OWL_PROFILE_FUNCTION()

	if (m_toastTimer <= 0.f || m_toastMessage.empty() || m_viewportSize.x() == 0 || m_viewportSize.y() == 0)
		return;
	const auto vpW = static_cast<float>(m_viewportSize.x());
	const auto vpH = static_cast<float>(m_viewportSize.y());
	const renderer::CameraOrtho overlay{0.f, vpW, 0.f, vpH};
	constexpr float kTextHeight = 28.f;
	math::Transform textTransform;
	textTransform.translation() = math::vec3{vpW * 0.5f, vpH - kTextHeight * 1.5f, 0.f};
	textTransform.scale() = math::vec3{kTextHeight, kTextHeight, 1.f};
	const auto font = app::Application::get().getFontLibrary().getDefaultFont();
	renderer::Renderer2D::beginScene(overlay);
	renderer::Renderer2D::drawString({.transform = textTransform,
									  .text = m_toastMessage,
									  .font = font,
									  .color = math::vec4{1.f, 1.f, 0.6f, 1.f},
									  .entityId = 0});
	renderer::Renderer2D::endScene();
}

void Scene::renderRaycastSprites(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const auto resolveSize = [](const math::vec2& iOverride, const math::vec3& iScale) -> math::vec2 {
		if (iOverride.x() > 0.f && iOverride.y() > 0.f)
			return iOverride;
		return {iScale.x(), iScale.y()};
	};
	thread_local std::vector<renderer::RaycastSpriteData> raycastSprites;
	raycastSprites.clear();
	for (const auto view = registry.view<component::Transform, component::SpriteRenderer>(); const auto entity: view) {
		const Entity ent{entity, this};
		if (!isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& sprite = view.get<component::SpriteRenderer>(entity);
		if (!sprite.texture)
			continue;
		const math::Transform worldTransform = getWorldTransform(ent);
		raycastSprites.push_back({.worldPosition = {worldTransform.translation().x(), worldTransform.translation().y()},
								  .worldZOffset = worldTransform.translation().z() + sprite.raycastZOffset,
								  .worldSize = resolveSize(sprite.raycastSize, worldTransform.scale()),
								  .tint = sprite.color,
								  .texture = sprite.texture,
								  .entityId = static_cast<int>(entity)});
	}
	for (const auto view = registry.view<component::Transform, component::AnimatedSpriteRenderer>();
		 const auto entity: view) {
		const Entity ent{entity, this};
		if (!isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& anim = view.get<component::AnimatedSpriteRenderer>(entity);
		if (!anim.texture)
			continue;
		const math::Transform worldTransform = getWorldTransform(ent);
		const uint32_t safeCols = std::max(anim.columns, 1u);
		const uint32_t safeRows = std::max(anim.rows, 1u);
		const uint32_t frame = std::clamp(anim.m_currentFrame, anim.firstFrame, anim.lastFrame);
		const uint32_t cellCol = frame % safeCols;
		const uint32_t cellRow = frame / safeCols;
		const float uMin = static_cast<float>(cellCol) / static_cast<float>(safeCols);
		const float uMax = static_cast<float>(cellCol + 1) / static_cast<float>(safeCols);
		const float vMax = 1.0f - static_cast<float>(cellRow) / static_cast<float>(safeRows);
		const float vMin = 1.0f - static_cast<float>(cellRow + 1) / static_cast<float>(safeRows);
		raycastSprites.push_back({.worldPosition = {worldTransform.translation().x(), worldTransform.translation().y()},
								  .worldZOffset = worldTransform.translation().z() + anim.raycastZOffset,
								  .worldSize = resolveSize(anim.raycastSize, worldTransform.scale()),
								  .tint = anim.color,
								  .texture = anim.texture,
								  .textureCoords = {math::vec2{uMin, vMin}, math::vec2{uMax, vMin},
													math::vec2{uMax, vMax}, math::vec2{uMin, vMax}},
								  .entityId = static_cast<int>(entity)});
	}
	renderer::RendererRaycast::drawSprites(raycastSprites);
	// The thread-local scratch must not keep textures alive past the frame (they would outlive the device).
	raycastSprites.clear();
}

namespace {
auto tileUvRectFromTileset(const Tileset& iTileset, const uint32_t iTileIndex) -> math::vec4 {
	const auto corners = iTileset.getTileUv(iTileIndex);
	return math::vec4{corners[0].x(), corners[0].y(), corners[2].x(), corners[2].y()};
}
}// namespace

void Scene::renderRaycastDynamicWalls(const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	thread_local std::vector<renderer::RaycastDynamicWallData> walls;
	walls.clear();
	for (const auto view = registry.view<component::Transform, component::RaycastPushWall>(); const auto entity: view) {
		const Entity ent{entity, this};
		if (!isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& push = view.get<component::RaycastPushWall>(entity);
		if (!push.tileset || !push.tileset->texture)
			continue;
		const math::Transform worldTransform = getWorldTransform(ent);
		walls.push_back({.worldCenter = {worldTransform.translation().x(), worldTransform.translation().y()},
						 .halfExtent = {std::max(1e-3f, worldTransform.scale().x() * 0.5f),
										std::max(1e-3f, worldTransform.scale().y() * 0.5f)},
						 .texture = push.tileset->texture,
						 .uvRect = tileUvRectFromTileset(*push.tileset, push.tileIndex),
						 .tint = math::vec4{1.f, 1.f, 1.f, 1.f},
						 .wallHeight = 1.f,
						 .entityId = static_cast<int>(entity)});
	}
	renderer::RendererRaycast::drawDynamicWalls(walls);
	walls.clear();

	// Doors — 2 static laterals + 1 moving plate per door cell, route to drawDoors.
	thread_local std::vector<renderer::RaycastDoorData> doors;
	doors.clear();
	for (const auto view = registry.view<component::Transform, component::RaycastDoor>(); const auto entity: view) {
		const Entity ent{entity, this};
		if (!isEffectivelyVisible(ent, iEditorMode))
			continue;
		if (!layerAccepts(ent))
			continue;
		const auto& door = view.get<component::RaycastDoor>(entity);
		if (!door.tileset || !door.tileset->texture)
			continue;
		const math::Transform worldTransform = getWorldTransform(ent);
		doors.push_back({.openingDirection = static_cast<uint8_t>(door.openingDirection),
						 .cellCenter = {worldTransform.translation().x(), worldTransform.translation().y()},
						 .plateOffset = door.currentOffset,
						 .faceTexture = door.tileset->texture,
						 .faceUvRect = tileUvRectFromTileset(*door.tileset, door.faceTileIndex),
						 .lateralTexture = door.tileset->texture,
						 .lateralUvRect = tileUvRectFromTileset(*door.tileset, door.lateralTileIndex),
						 .tint = math::vec4{1.f, 1.f, 1.f, 1.f},
						 .wallHeight = 1.f,
						 .entityId = static_cast<int>(entity)});
	}
	renderer::RendererRaycast::drawDoors(doors);
	doors.clear();
}

void Scene::detachSharedTilemapAssets() {
	// A Play copy shares the edit scene's tilemaps: the runtime edits its own copy so Stop finds the map untouched.
	std::unordered_map<const TilemapAsset*, shared<TilemapAsset>> detached;
	for (const auto view = registry.view<component::Tilemap>(); const auto entity: view) {
		auto& tilemap = view.get<component::Tilemap>(entity);
		if (!tilemap.asset)
			continue;
		const auto* original = tilemap.asset.get();
		if (const auto known = detached.find(original); known != detached.end()) {
			tilemap.asset = known->second;
		} else if (tilemap.asset.use_count() > 1) {
			auto copy = mkShared<TilemapAsset>(*tilemap.asset);
			detached.emplace(original, copy);
			tilemap.asset = std::move(copy);
		}
	}
}

auto Scene::setTilemapAsset(const Entity& iEntity, const std::filesystem::path& iPath) -> bool {
	if (!iEntity || !iEntity.hasComponent<component::Tilemap>()) {
		OWL_CORE_WARN("Scene: No Tilemap on the entity given '{}'.", iPath.generic_string())
		return false;
	}
	auto& tilemap = iEntity.getComponent<component::Tilemap>();
	const auto previousPath = std::exchange(tilemap.tilemapPath, iPath);
	auto previousAsset = std::exchange(tilemap.asset, nullptr);
	m_tilemapAssetsDirty = true;
	resolveAllTilemapAssets();
	if (!tilemap.asset) {
		OWL_CORE_WARN("Scene: Tilemap '{}' cannot be loaded, the entity keeps '{}'.", iPath.generic_string(),
					  previousPath.generic_string())
		tilemap.tilemapPath = previousPath;
		tilemap.asset = std::move(previousAsset);
		return false;
	}
	physics::PhysicCommand::rebuildTilemapBody(iEntity);
	return true;
}

namespace {

class TilemapAssetResolver {
public:
	explicit TilemapAssetResolver(const app::Application& iApp) : m_app{iApp} {}

	// Try the open pack first (packaged games have no loose files on disk), then the asset directories.
	template<typename FromBytes, typename FromFile>
	[[nodiscard]] auto loadAsset(const std::filesystem::path& iRelative, const FromBytes& iFromBytes,
								 const FromFile& iFromFile) const -> bool {
		if (loadPacked(iRelative, iFromBytes))
			return true;
		for (const auto& [title, assetsPath]: m_app.getAssetDirectories()) {
			if (const auto fullPath = assetsPath / iRelative; exists(fullPath)) {
				if (iFromFile(fullPath))
					return true;
			}
		}
		return exists(iRelative) && iFromFile(iRelative);
	}

	[[nodiscard]] auto resolveTileset(const std::filesystem::path& iPath) -> shared<Tileset> {
		if (iPath.empty())
			return nullptr;
		const std::string key = iPath.generic_string();
		if (const auto cached = m_tilesetCache.find(key); cached != m_tilesetCache.end())
			return cached->second;
		auto fresh = mkShared<Tileset>();
		const bool loaded = loadAsset(
				iPath, [&](const std::string_view iYaml) -> bool { return fresh->deserializeFromString(iYaml); },
				[&](const std::filesystem::path& iFullPath) -> bool { return fresh->loadFromFile(iFullPath); });
		if (!loaded) {
			OWL_CORE_WARN("Scene: Tileset '{}' not found.", key)
			m_tilesetCache.emplace(key, nullptr);
			return nullptr;
		}
		m_tilesetCache.emplace(key, fresh);
		return fresh;
	}

	[[nodiscard]] auto resolveObjectSet(const std::filesystem::path& iPath) -> shared<renderer::IsometricObjectSet> {
		const std::string key = iPath.generic_string();
		if (const auto cached = m_objectSetCache.find(key); cached != m_objectSetCache.end())
			return cached->second;
		auto fresh = mkShared<renderer::IsometricObjectSet>();
		const auto parse = [&fresh](const std::string_view iText) -> bool {
			auto parsed = renderer::IsometricObjectSet::parse(iText);
			if (!parsed)
				return false;
			*fresh = std::move(*parsed);
			return true;
		};
		const bool loaded = loadAsset(iPath, parse, [&parse](const std::filesystem::path& iFullPath) -> bool {
			return parse(platform::fileToString(iFullPath));
		});
		if (!loaded)
			OWL_CORE_WARN("Scene: Isometric object sheet '{}' not found or invalid.", key)
		else {
			const std::filesystem::path texturePath = std::filesystem::path{iPath}.replace_extension(".png");
			fresh->setTexture(renderer::gpu::Texture2D::createFromSerializedForDeserialize(
					(texturePath.is_absolute() ? "pat:" : "nam:") + texturePath.generic_string()));
		}
		m_objectSetCache.emplace(key, fresh);
		return fresh;
	}

	void resolveTilemaps(entt::registry& ioRegistry) const {
		for (const auto view = ioRegistry.view<component::Tilemap>(); const auto entity: view) {
			auto& tilemap = view.get<component::Tilemap>(entity);
			const auto& tilemapPath = tilemap.tilemapPath;
			if (tilemap.asset || tilemapPath.empty())
				continue;
			auto resolved = mkShared<TilemapAsset>();
			const bool loaded = loadAsset(
					tilemapPath,
					[&](const std::string_view iYaml) -> bool { return resolved->deserializeFromString(iYaml); },
					[&](const std::filesystem::path& iPath) -> bool { return resolved->loadFromFile(iPath); });
			if (!loaded) {
				OWL_CORE_WARN("Scene: Tilemap '{}' not found.", tilemapPath.generic_string())
				continue;
			}
			tilemap.asset = std::move(resolved);
		}
	}

	void resolveTilemapTilesets(entt::registry& ioRegistry) {
		for (const auto view = ioRegistry.view<component::Tilemap>(); auto entity: view) {
			auto& tilemap = view.get<component::Tilemap>(entity);
			if (!tilemap.asset || tilemap.asset->tileset || tilemap.asset->tilesetPath.empty())
				continue;
			if (auto resolved = resolveTileset(tilemap.asset->tilesetPath); resolved)
				tilemap.asset->tileset = std::move(resolved);
		}
	}

	void resolveIsometricObjects(entt::registry& ioRegistry) {
		for (const auto view = ioRegistry.view<component::IsometricObject>(); const auto entity: view) {
			auto& object = view.get<component::IsometricObject>(entity);
			if (!object.atlas && !object.atlasPath.empty())
				object.atlas = resolveObjectSet(object.atlasPath);
		}
	}

	template<typename Component>
	void resolveOwnTilesets(entt::registry& ioRegistry) {
		for (const auto view = ioRegistry.view<Component>(); auto entity: view) {
			auto& owner = view.template get<Component>(entity);
			if (owner.tileset || owner.tilesetPath.empty())
				continue;
			if (auto resolved = resolveTileset(owner.tilesetPath); resolved)
				owner.tileset = std::move(resolved);
		}
	}

private:
	template<typename FromBytes>
	[[nodiscard]] auto loadPacked(const std::filesystem::path& iRelative, const FromBytes& iFromBytes) const -> bool {
		const std::string rel = iRelative.generic_string();
		if (!m_app.hasPackedAssets() || !m_app.packContains(rel))
			return false;
		const auto data = m_app.loadFromPack(rel);
		if (!data)
			return false;
		const std::string text(data->begin(), data->end());
		return iFromBytes(text);
	}

	const app::Application& m_app;
	std::unordered_map<std::string, shared<Tileset>> m_tilesetCache;
	std::unordered_map<std::string, shared<renderer::IsometricObjectSet>> m_objectSetCache;
};

}// namespace

void Scene::resolveAllTilemapAssets() {
	const auto hasPendingObject = [this]() -> bool {
		return std::ranges::any_of(registry.view<component::IsometricObject>(), [this](const auto iEntity) -> bool {
			const auto& object = registry.get<component::IsometricObject>(iEntity);
			return !object.atlas && !object.atlasPath.empty();
		});
	};
	if (!m_tilemapAssetsDirty && !hasPendingObject())
		return;
	if (!app::Application::instanced())
		return;
	TilemapAssetResolver resolver{app::Application::get()};
	resolver.resolveTilemaps(registry);
	resolver.resolveTilemapTilesets(registry);
	resolver.resolveIsometricObjects(registry);
	resolver.resolveOwnTilesets<component::RaycastDoor>(registry);
	resolver.resolveOwnTilesets<component::RaycastPushWall>(registry);
	resolver.resolveOwnTilesets<component::VoxelWorld>(registry);

	m_tilemapAssetsDirty = false;
}

void Scene::resolveAllEntityLinks() {
	OWL_PROFILE_FUNCTION()

	std::unordered_map<std::string, entt::entity> tagIndex;
	const auto byName = [this, &tagIndex](const std::string& iName) -> Entity {
		if (tagIndex.empty())
			for (const auto view = registry.view<component::Tag>(); const auto entity: view)
				tagIndex.emplace(view.get<component::Tag>(entity).tag, entity);
		const auto it = tagIndex.find(iName);
		return it != tagIndex.end() ? Entity{it->second, this} : Entity{};
	};
	for (const auto view = registry.view<component::EntityLink>(); const auto entity: view) {
		auto& link = view.get<component::EntityLink>(entity);
		link.linkedEntity = {};
		if (link.linkedEntityId != core::UUID{0}) {
			if (const Entity target = findEntityByUUID(link.linkedEntityId); target) {
				link.linkedEntity = target;
				link.linkedEntityName = target.getName();
				link.wasUnresolvedReported = false;
				continue;
			}
		}
		if (link.linkedEntityName.empty())
			continue;
		if (const Entity target = byName(link.linkedEntityName); target) {
			link.linkedEntity = target;
			link.linkedEntityId = target.getUUID();
			link.wasUnresolvedReported = false;
			continue;
		}
		OWL_CORE_WARN("Scene: Entity link of '{}' targets missing entity '{}', link ignored.",
					  Entity(entity, this).getName(), link.linkedEntityName)
		link.wasUnresolvedReported = true;
	}
}

auto Scene::resolveEntityLink(component::EntityLink& ioLink) const -> bool {
	auto* self = const_cast<Scene*>(this);
	ioLink.linkedEntity = {};
	if (ioLink.linkedEntityId != core::UUID{0}) {
		if (const Entity target = findEntityByUUID(ioLink.linkedEntityId); target) {
			ioLink.linkedEntity = target;
			ioLink.linkedEntityName = target.getName();
			return true;
		}
	}
	if (ioLink.linkedEntityName.empty())
		return false;
	for (const auto view = registry.view<component::Tag>(); const auto entity: view) {
		if (view.get<component::Tag>(entity).tag == ioLink.linkedEntityName) {
			ioLink.linkedEntity = Entity{entity, self};
			ioLink.linkedEntityId = ioLink.linkedEntity.getUUID();
			return true;
		}
	}
	return false;
}

void Scene::assignEntityLinkIds() {
	const auto links = registry.view<component::EntityLink>();
	if (std::ranges::none_of(links, [&links](const entt::entity iEntity) -> bool {
			const auto& link = links.get<component::EntityLink>(iEntity);
			return link.linkedEntityId == core::UUID{0} && !link.linkedEntityName.empty();
		}))
		return;
	std::unordered_map<std::string, core::UUID> tagIndex;
	for (const auto view = registry.view<component::Tag, component::ID>(); const auto entity: view)
		tagIndex.emplace(view.get<component::Tag>(entity).tag, view.get<component::ID>(entity).id);
	for (const auto entity: links) {
		auto& link = links.get<component::EntityLink>(entity);
		if (link.linkedEntityId != core::UUID{0} || link.linkedEntityName.empty())
			continue;
		if (const auto it = tagIndex.find(link.linkedEntityName); it != tagIndex.end())
			link.linkedEntityId = it->second;
	}
}

void Scene::remapEntityLinks(const std::vector<Entity>& iEntities,
							 const std::unordered_map<core::UUID, core::UUID>& iRemap) {
	const auto remapped = [&iRemap](core::UUID& ioId) -> void {
		if (const auto it = iRemap.find(ioId); it != iRemap.end())
			ioId = it->second;
	};
	for (const auto& entity: iEntities) {
		if (!entity)
			continue;
		if (entity.hasComponent<component::EntityLink>()) {
			auto& link = entity.getComponent<component::EntityLink>();
			if (const auto it = iRemap.find(link.linkedEntityId); it != iRemap.end()) {
				link.linkedEntityId = it->second;
				link.linkedEntity = {};
			}
		}
		if (entity.hasComponent<component::UiFocus>()) {
			auto& focus = entity.getComponent<component::UiFocus>();
			for (auto* neighbour: {&focus.up, &focus.down, &focus.left, &focus.right}) remapped(*neighbour);
		}
	}
}

void Scene::onViewportResize(const math::vec2ui& iSize) {

	if (iSize.surface() == 0)
		return;
	m_viewportSize = iSize;
	// Resize our non-FixedAspectRatio cameras
	for (const auto view = registry.view<component::Camera>(); const auto entity: view) {
		if (auto& cameraComponent = view.get<component::Camera>(entity); !cameraComponent.fixedAspectRatio)
			cameraComponent.camera.setViewportSize(iSize);
	}
}

auto Scene::getAllEntities() const -> std::vector<Entity> {
	std::vector<Entity> entities;
	for (auto&& [e]: registry.storage<entt::entity>()->each()) { entities.emplace_back(e, const_cast<Scene*>(this)); }
	// EnTT walks its storage from the newest entity: creation order keeps a saved file in the order it was loaded.
	std::ranges::reverse(entities);
	return entities;
}

auto Scene::duplicateEntity(const Entity& iEntity) -> Entity {
	const std::string name = iEntity.getName();
	Entity newEntity = createEntity(name);
	copyCopiableComponents(newEntity, iEntity);
	// Reset hierarchy: duplicate is always a root entity with no children.
	auto& [parentId, childrenIds] = newEntity.getComponent<component::Hierarchy>();
	parentId = core::UUID{0};
	childrenIds.clear();
	return newEntity;
}

auto Scene::getPrimaryCamera() const -> Entity {
	auto* self = const_cast<Scene*>(this);
	for (const auto view = registry.view<component::Camera>(); const auto entity: view) {
		if (view.get<component::Camera>(entity).primary)
			return Entity{entity, self};
	}
	return {};
}

auto Scene::getPrimaryPlayer() const -> Entity {
	auto* self = const_cast<Scene*>(this);

	if (m_primaryPlayerCache != entt::null && registry.valid(m_primaryPlayerCache)) {
		if (const auto* player = registry.try_get<component::Player>(m_primaryPlayerCache);
			player != nullptr && player->primary)
			return Entity{m_primaryPlayerCache, self};
		// Cached entity is no longer a primary player — fall through to rescan.
		m_primaryPlayerCache = entt::null;
	}
	for (const auto view = registry.view<component::Player>(); const auto entity: view) {
		if (view.get<component::Player>(entity).primary) {
			m_primaryPlayerCache = entity;
			return Entity{entity, self};
		}
	}
	return {};
}

auto Scene::getEntityCount() const -> uint32_t {
	const auto* st = registry.storage<component::ID>();
	if (st == nullptr)
		return 0;
	return static_cast<uint32_t>(st->size());
}

auto Scene::findEntityByUUID(const core::UUID iUuid) const -> Entity {
	auto* self = const_cast<Scene*>(this);
	if (const auto it = m_uuidIndex.find(iUuid); it != m_uuidIndex.end()) {
		if (registry.valid(it->second) && registry.try_get<component::ID>(it->second) != nullptr &&
			registry.get<component::ID>(it->second).id == iUuid)
			return Entity{it->second, self};
		m_uuidIndex.erase(it);
	}
	for (const auto view = registry.view<component::ID>(); const auto entity: view) {
		if (view.get<component::ID>(entity).id == iUuid) {
			m_uuidIndex.insert_or_assign(iUuid, entity);
			return Entity{entity, self};
		}
	}
	return {};
}

auto Scene::getRootEntities() const -> std::vector<Entity> {
	std::vector<Entity> entities;
	for (auto&& [e]: registry.storage<entt::entity>()->each()) {
		if (const Entity entity{e, const_cast<Scene*>(this)};
			entity.getComponent<component::Hierarchy>().parentId == core::UUID{0})
			entities.push_back(entity);
	}
	return entities;
}

auto Scene::getChildren(const Entity& iEntity) const -> std::vector<Entity> {
	std::vector<Entity> children;
	const auto& [parentId, childrenIds] = iEntity.getComponent<component::Hierarchy>();
	children.reserve(childrenIds.size());
	for (const auto childId: childrenIds) {
		if (const Entity child = findEntityByUUID(childId); child)
			children.push_back(child);
	}
	return children;
}

namespace {
// Exact comparison of two transforms (a NaN or a signed zero only costs a recomposition).
auto sameTransform(const math::Transform& iLeft, const math::Transform& iRight) -> bool {
	return iLeft.translation() == iRight.translation() && iLeft.rotation() == iRight.rotation() &&
		   iLeft.scale() == iRight.scale();
}

// Index of an entity in the dense per-entity caches.
auto denseIndex(const entt::entity iHandle) -> size_t { return static_cast<size_t>(entt::to_entity(iHandle)); }

// Own visibility of an entity in game (0) and editor (1) mode; no `Visibility` component means visible.
auto selfVisibility(const entt::storage_for_t<const component::Visibility>* iStorage, const entt::entity iHandle)
		-> std::array<bool, 2> {
	if (iStorage == nullptr || !iStorage->contains(iHandle))
		return {true, true};
	const auto& vis = iStorage->get(iHandle);
	return {vis.gameVisible, vis.editorVisible};
}
}// namespace

auto Scene::parentOf(const entt::entity iEntity, const core::UUID iParentId) const -> entt::entity {
	if (const size_t index = denseIndex(iEntity); index < m_worldNodes.size()) {
		// A live handle keeps its UUID (never rewritten) and its mandatory Transform / Hierarchy.
		if (const auto& node = m_worldNodes[index];
			node.handle == iEntity && node.parentId == iParentId && registry.valid(node.parent))
			return node.parent;
	}
	const Entity parent = findEntityByUUID(iParentId);
	if (!parent || !registry.all_of<component::Transform, component::Hierarchy>(static_cast<entt::entity>(parent)))
		return entt::null;
	return static_cast<entt::entity>(parent);
}

auto Scene::resolveWorldNode(const entt::entity iEntity, const core::UUID iForbiddenAncestor) const -> WorldNode* {
	struct Link {
		entt::entity handle;
		entt::entity parent;
		core::UUID parentId;
	};
	// An entry checked in the current pass is trusted only while nothing can move: inside prepare and the armed tail.
	const bool trustPass = (m_preparingWorlds || m_worldTransformCacheActive) && iForbiddenAncestor == core::UUID{0};
	// Storages fetched once: each registry.get<T>() pays a pool lookup by type.
	const auto* hierarchies = registry.storage<component::Hierarchy>();
	const auto* transforms = registry.storage<component::Transform>();
	if (hierarchies == nullptr || transforms == nullptr)
		return nullptr;
	const auto* visibilities = m_preparingWorlds ? registry.storage<component::Visibility>() : nullptr;
	thread_local std::vector<Link> chain;
	chain.clear();
	const size_t maxChain = registry.storage<entt::entity>()->size();
	entt::entity current = iEntity;
	while (true) {
		const size_t index = denseIndex(current);
		if (index >= m_worldNodes.size())
			m_worldNodes.resize(std::max(index + 1, m_worldNodes.size() * 2));
		if (trustPass) {
			if (const auto& node = m_worldNodes[index]; node.handle == current && node.checkedPass == m_worldPass)
				break;
		}
		if (chain.size() > maxChain) {
			OWL_CORE_WARN("Scene: Circular hierarchy detected above entity {}.",
						  static_cast<uint64_t>(registry.get<component::ID>(iEntity).id))
			return nullptr;
		}
		const core::UUID parentId = hierarchies->get(current).parentId;
		if (parentId == core::UUID{0}) {
			chain.push_back({.handle = current, .parent = entt::null, .parentId = parentId});
			break;
		}
		if (parentId == iForbiddenAncestor)
			return nullptr;
		const entt::entity parent = parentOf(current, parentId);
		chain.push_back({.handle = current, .parent = parent, .parentId = parentId});
		if (parent == entt::null)
			break;
		current = parent;
	}
	// Back down from the top: an entry is recomposed only if its local transform, parent or parent's world changed.
	for (const auto& [handle, parent, parentId]: chain | std::views::reverse) {
		auto& node = m_worldNodes[denseIndex(handle)];
		const WorldNode* parentNode = parent == entt::null ? nullptr : &m_worldNodes[denseIndex(parent)];
		refreshWorldNode(node, handle, parent, parentNode, transforms->get(handle).transform, parentId, visibilities);
		if (m_preparingWorlds && !m_deferWorldSlots && node.slotPass != m_worldPass) {
			node.slot = static_cast<uint32_t>(m_worldMatrices.size());
			node.slotPass = m_worldPass;
			m_worldMatrices.push_back(node.world);
		}
	}
	return &m_worldNodes[denseIndex(iEntity)];
}

auto Scene::composeWorldMatrix(const Entity& iEntity, const core::UUID iForbiddenAncestor) const
		-> std::optional<math::mat4> {
	if (const auto* node = resolveWorldNode(static_cast<entt::entity>(iEntity), iForbiddenAncestor); node != nullptr)
		return node->world;
	return std::nullopt;
}

auto Scene::getWorldTransform(const Entity& iEntity) const -> math::Transform {
	const auto& local = iEntity.getComponent<component::Transform>().transform;
	if (iEntity.getComponent<component::Hierarchy>().parentId == core::UUID{0})
		return local;
	auto* node = resolveWorldNode(static_cast<entt::entity>(iEntity), core::UUID{0});
	// A root's world is its local transform: hand it back as is rather than a decomposition of its matrix.
	if (node == nullptr || node->parent == entt::null)
		return local;
	if (node->decomposedStamp != node->stamp) {
		node->worldTransform = math::Transform{node->world};
		node->decomposedStamp = node->stamp;
	}
	return node->worldTransform;
}

void Scene::refreshWorldNode(WorldNode& ioNode, const entt::entity iHandle, const entt::entity iParent,
							 const WorldNode* iParentNode, const math::Transform& iLocal, const core::UUID iParentId,
							 const entt::storage_for_t<const component::Visibility>* iVisibilities) const {
	const uint64_t parentStamp = iParentNode == nullptr ? 0 : iParentNode->stamp;
	if (ioNode.stamp == 0 || ioNode.handle != iHandle || ioNode.parent != iParent ||
		ioNode.parentStamp != parentStamp || !sameTransform(ioNode.local, iLocal)) {
		if (ioNode.stamp == 0 || ioNode.handle != iHandle || ioNode.parent != iParent)
			std::atomic_ref<bool>{m_worldLayoutDirty}.store(true, std::memory_order_relaxed);
		ioNode.handle = iHandle;
		ioNode.parent = iParent;
		ioNode.local = iLocal;
		ioNode.world = iParentNode == nullptr ? iLocal() : iParentNode->world * iLocal();
		ioNode.parentStamp = parentStamp;
		ioNode.stamp = (static_cast<uint64_t>(denseIndex(iHandle)) << 32U) | ((ioNode.stamp & 0xFFFFFFFFU) + 1U);
		// Loaded first: once set the flag is only read, so the workers do not fight over its cache line.
		if (const std::atomic_ref<bool> moved{m_worldMoved}; !moved.load(std::memory_order_relaxed))
			moved.store(true, std::memory_order_relaxed);
	}
	ioNode.parentId = iParentId;
	ioNode.checkedPass = m_worldPass;
	if (m_preparingWorlds && ioNode.visibilityPass != m_worldPass) {
		// The parent was checked earlier in this prepare, so its visibility is current.
		ioNode.visible = selfVisibility(iVisibilities, iHandle);
		if (iParentNode != nullptr) {
			ioNode.visible[0] = ioNode.visible[0] && iParentNode->visible[0];
			ioNode.visible[1] = ioNode.visible[1] && iParentNode->visible[1];
		}
		ioNode.visibilityPass = m_worldPass;
	}
}

void Scene::prepareWorldTransforms() const {
	OWL_PROFILE_FUNCTION()

	++m_worldPass;
	m_preparingWorlds = true;
	// A scene of a few big subtrees (a wide hierarchy) gains nothing from one task per root.
	if (const auto* hierarchies = registry.storage<component::Hierarchy>();
		mp_taskScheduler != nullptr && hierarchies != nullptr && hierarchies->size() >= m_parallelMinEntities &&
		(m_worldRootCount == 0 || m_worldRootCount >= g_ParallelMinRoots))
		prepareWorldsParallel(*mp_taskScheduler);
	else
		prepareWorldsSerial();
	m_preparingWorlds = false;

	renderer::Renderer2D::setSceneWorlds(m_worldMatrices);
}

void Scene::prepareWorldsSerial() const {
	m_worldMatrices.clear();
	m_worldSlotsValid = false;
	// Each entity is checked once, after its ancestors: slots stay parents-before-children whatever the view order.
	const auto* visibilities = registry.storage<component::Visibility>();
	size_t roots = 0;
	for (const auto [entity, transform, hierarchy]:
		 registry.view<component::Transform, component::Hierarchy>().each()) {
		if (hierarchy.parentId != core::UUID{0}) {
			static_cast<void>(resolveWorldNode(entity, core::UUID{0}));
			continue;
		}
		++roots;
		const size_t index = denseIndex(entity);
		if (index >= m_worldNodes.size())
			m_worldNodes.resize(std::max(index + 1, m_worldNodes.size() * 2));
		auto& node = m_worldNodes[index];
		if (node.handle == entity && node.checkedPass == m_worldPass)
			continue;
		if (node.stamp != 0 && node.handle == entity && node.parent == entt::null &&
			sameTransform(node.local, transform.transform)) {
			// Unchanged root: the common case of a static scene stays free of the general check.
			node.parentId = core::UUID{0};
			node.checkedPass = m_worldPass;
			node.visible = selfVisibility(visibilities, entity);
			node.visibilityPass = m_worldPass;
		} else {
			refreshWorldNode(node, entity, entt::null, nullptr, transform.transform, core::UUID{0}, visibilities);
		}
		node.slot = static_cast<uint32_t>(m_worldMatrices.size());
		node.slotPass = m_worldPass;
		m_worldMatrices.push_back(node.world);
	}
	m_worldRootCount = roots;
}

struct Scene::WorldStorages {
	const entt::storage_for_t<const component::Hierarchy>* hierarchies = nullptr;
	const entt::storage_for_t<const component::Transform>* transforms = nullptr;
	const entt::storage_for_t<const component::ID>* ids = nullptr;
	const entt::storage_for_t<const component::Visibility>* visibilities = nullptr;
};

auto Scene::refreshWorldSubtree(const WorldStorages& iStorages, const entt::entity iRoot,
								std::vector<entt::entity>& ioStack) const -> size_t {
	const auto& [hierarchies, transforms, ids, visibilities] = iStorages;
	refreshWorldNode(m_worldNodes[denseIndex(iRoot)], iRoot, entt::null, nullptr, transforms->get(iRoot).transform,
					 core::UUID{0}, visibilities);
	size_t refreshed = 1;
	const auto& rootChildren = hierarchies->get(iRoot).childrenIds;
	if (rootChildren.empty())
		return refreshed;
	ioStack.clear();
	ioStack.push_back(iRoot);
	while (!ioStack.empty()) {
		const entt::entity parent = ioStack.back();
		ioStack.pop_back();
		const core::UUID parentId = ids->get(parent).id;
		const WorldNode& parentNode = m_worldNodes[denseIndex(parent)];
		for (const core::UUID childId: hierarchies->get(parent).childrenIds) {
			// Read-only lookup: a child the index does not know is left to the serial pass.
			const auto found = m_uuidIndex.find(childId);
			if (found == m_uuidIndex.end())
				continue;
			const entt::entity child = found->second;
			if (!registry.valid(child) || !transforms->contains(child) || !hierarchies->contains(child) ||
				!ids->contains(child) || ids->get(child).id != childId || hierarchies->get(child).parentId != parentId)
				continue;
			auto& node = m_worldNodes[denseIndex(child)];
			if (node.handle == child && node.checkedPass == m_worldPass)
				continue;
			refreshWorldNode(node, child, parent, &parentNode, transforms->get(child).transform, parentId,
							 visibilities);
			ioStack.push_back(child);
			++refreshed;
		}
	}
	return refreshed;
}

void Scene::assignWorldSlots() const {
	thread_local std::vector<entt::entity> chain;
	m_worldSlotOwners.clear();
	for (const auto entity: registry.view<component::Transform, component::Hierarchy>()) {
		if (const auto& first = m_worldNodes[denseIndex(entity)];
			first.handle != entity || first.checkedPass != m_worldPass || first.slotPass == m_worldPass)
			continue;
		chain.clear();
		for (entt::entity current = entity;;) {
			const auto& node = m_worldNodes[denseIndex(current)];
			if (node.slotPass == m_worldPass)
				break;
			chain.push_back(current);
			if (node.parent == entt::null)
				break;
			current = node.parent;
		}
		for (const auto current: chain | std::views::reverse) {
			auto& node = m_worldNodes[denseIndex(current)];
			node.slot = static_cast<uint32_t>(m_worldSlotOwners.size());
			node.slotPass = m_worldPass;
			m_worldSlotOwners.push_back(static_cast<uint32_t>(denseIndex(current)));
		}
	}
}

void Scene::prepareWorldsParallel(core::task::Scheduler& ioScheduler) const {
	const auto view = registry.view<component::Transform, component::Hierarchy>();
	const WorldStorages storages{.hierarchies = registry.storage<component::Hierarchy>(),
								 .transforms = registry.storage<component::Transform>(),
								 .ids = registry.storage<component::ID>(),
								 .visibilities = registry.storage<component::Visibility>()};
	if (const size_t capacity = registry.storage<entt::entity>()->size(); m_worldNodes.size() < capacity)
		m_worldNodes.resize(capacity);
	// A pool reordered without a signal (no construct nor destroy) changes the view order: its ends tell.
	const auto poolSignature = [&storages]() -> std::array<size_t, 8> {
		const auto ends = [](const auto* iStorage) -> std::array<size_t, 4> {
			const size_t size = iStorage->size();
			if (size == 0)
				return {0, 0, 0, 0};
			return {size, static_cast<size_t>(iStorage->data()[0]), static_cast<size_t>(iStorage->data()[size / 2]),
					static_cast<size_t>(iStorage->data()[size - 1])};
		};
		const auto transformEnds = ends(storages.transforms);
		const auto hierarchyEnds = ends(storages.hierarchies);
		return {transformEnds[0], transformEnds[1], transformEnds[2], transformEnds[3],
				hierarchyEnds[0], hierarchyEnds[1], hierarchyEnds[2], hierarchyEnds[3]};
	}();
	if (poolSignature != m_worldPoolSignature) {
		m_worldPoolSignature = poolSignature;
		m_worldLayoutDirty = true;
	}
	const bool slotsKept = m_worldSlotsValid && !m_worldLayoutDirty;
	m_worldLayoutDirty = false;
	m_deferWorldSlots = true;
	// Every entity of the view is counted, and counted again when a root's walk reaches it.
	std::atomic<size_t> expected{0};
	std::atomic<size_t> reached{0};
	std::atomic<size_t> roots{0};
	// One walk stack per chunk, kept by the scene: chunk starts are at least one minimum chunk apart.
	if (const size_t chunks = storages.hierarchies->size() / g_ParallelChunkEntities + 1;
		m_worldWalkStacks.size() < chunks)
		m_worldWalkStacks.resize(chunks);
	ioScheduler.parallelFor(storages.hierarchies->size(), g_ParallelChunkEntities,
							[&](const size_t iBegin, const size_t iEnd) -> void {
								auto& stack = m_worldWalkStacks[iBegin / g_ParallelChunkEntities];
								size_t chunkExpected = 0;
								size_t chunkReached = 0;
								size_t chunkRoots = 0;
								for (const entt::entity* entity = storages.hierarchies->data() + iBegin;
									 entity != storages.hierarchies->data() + iEnd; ++entity) {
									if (!storages.transforms->contains(*entity))
										continue;
									++chunkExpected;
									if (storages.hierarchies->get(*entity).parentId != core::UUID{0})
										continue;
									++chunkRoots;
									chunkReached += refreshWorldSubtree(storages, *entity, stack);
								}
								roots.fetch_add(chunkRoots, std::memory_order_relaxed);
								expected.fetch_add(chunkExpected, std::memory_order_relaxed);
								reached.fetch_add(chunkReached, std::memory_order_relaxed);
							});
	m_worldRootCount = roots.load(std::memory_order_relaxed);
	// Entities no root reached through `childrenIds` (stale child lists, missing parent, loops) take the serial walk.
	const bool complete = reached.load(std::memory_order_relaxed) == expected.load(std::memory_order_relaxed);
	if (!complete) {
		for (const auto entity: view) {
			if (const auto& node = m_worldNodes[denseIndex(entity)];
				node.handle != entity || node.checkedPass != m_worldPass)
				static_cast<void>(resolveWorldNode(entity, core::UUID{0}));
		}
	}
	m_deferWorldSlots = false;
	if (!slotsKept || m_worldLayoutDirty || !complete) {
		assignWorldSlots();
		m_worldSlotsValid = complete;
		m_worldLayoutDirty = false;
	}
	m_worldMatrices.resize(m_worldSlotOwners.size());
	ioScheduler.parallelFor(m_worldSlotOwners.size(), g_ParallelChunkEntities * 4,
							[this](const size_t iBegin, const size_t iEnd) -> void {
								for (size_t slot = iBegin; slot < iEnd; ++slot) {
									auto& node = m_worldNodes[m_worldSlotOwners[slot]];
									node.slotPass = m_worldPass;
									m_worldMatrices[slot] = node.world;
								}
							});
}

auto Scene::getWorldIndex(const Entity& iEntity) const -> uint32_t {
	const auto handle = static_cast<entt::entity>(iEntity);
	if (const size_t index = denseIndex(handle); index < m_worldNodes.size()) {
		if (const auto& node = m_worldNodes[index]; node.handle == handle && node.slotPass == m_worldPass)
			return node.slot;
	}
	return std::numeric_limits<uint32_t>::max();
}

auto Scene::getWorldMatrices() const -> std::span<const math::mat4> { return m_worldMatrices; }

void Scene::setEditorVoxelHighlight(const bool iShow, const math::vec3i& iBlock, const math::vec3i& iNormal) {
	m_hasVoxelHighlight = iShow;
	if (iShow) {
		m_voxelHighlightBlock = iBlock;
		m_voxelHighlightNormal = iNormal;
	}
}

auto Scene::wantsCursorCapture() const -> bool {
	const auto view = registry.view<component::VoxelPlayer>();
	const auto walkers = registry.view<component::FirstPersonController>();
	const auto ships = registry.view<component::ShipController>();
	return std::ranges::any_of(view,
							   [&](const auto iEntity) -> bool {
								   return view.get<component::VoxelPlayer>(iEntity).captureCursor;
							   }) ||
		   std::ranges::any_of(walkers,
							   [&](const auto iEntity) -> bool {
								   const auto& walker = walkers.get<component::FirstPersonController>(iEntity);
								   return walker.enabled && walker.captureCursor;
							   }) ||
		   std::ranges::any_of(ships, [&](const auto iEntity) -> bool {
			   const auto& ship = ships.get<component::ShipController>(iEntity);
			   return ship.enabled && ship.captureCursor;
		   });
}

auto Scene::isEffectivelyVisible(const Entity& iEntity, const bool iEditorMode) const -> bool {
	const size_t mode = iEditorMode ? 1 : 0;
	const auto handle = static_cast<entt::entity>(iEntity);
	// In an update pass, prepareWorldTransforms() has just computed the inherited visibility of every entity.
	if (m_inUpdatePass) {
		if (const size_t index = denseIndex(handle); index < m_worldNodes.size()) {
			if (const auto& node = m_worldNodes[index]; node.handle == handle && node.visibilityPass == m_worldPass)
				return node.visible[mode];
		}
	}
	const auto* visibilities = registry.storage<component::Visibility>();
	const auto* hierarchies = registry.storage<component::Hierarchy>();
	const size_t maxChain = registry.storage<entt::entity>()->size();
	size_t visited = 0;
	auto current = handle;
	while (true) {
		if (!selfVisibility(visibilities, current)[mode])
			return false;
		if (hierarchies == nullptr || !hierarchies->contains(current))
			return true;
		if (++visited > maxChain) {
			OWL_CORE_WARN("Scene: Circular hierarchy detected above entity {}.",
						  static_cast<uint64_t>(iEntity.getUUID()))
			return true;
		}
		const core::UUID parentId = hierarchies->get(current).parentId;
		if (parentId == core::UUID{0})
			return true;
		const entt::entity parent = parentOf(current, parentId);
		if (parent == entt::null)
			return true;
		current = parent;
	}
}

void Scene::setParent(const Entity& iChild, const Entity& iNewParent) const {
	if (!iChild || !iNewParent)
		return;
	if (iChild == iNewParent) {
		OWL_CORE_WARN("Scene: Cannot parent an entity to itself.")
		return;
	}
	const core::UUID childUuid = iChild.getUUID();
	const auto newParentWorld = composeWorldMatrix(iNewParent, childUuid);
	if (!newParentWorld.has_value()) {
		OWL_CORE_WARN("Scene: Circular hierarchy detected, reparenting refused.")
		return;
	}
	const math::mat4 currentWorld =
			composeWorldMatrix(iChild, core::UUID{0}).value_or(iChild.getComponent<component::Transform>().transform());
	auto& [parentId, childrenIds] = iChild.getComponent<component::Hierarchy>();
	// Remove from old parent.
	if (parentId != core::UUID{0}) {
		if (const Entity oldParent = findEntityByUUID(parentId); oldParent) {
			auto& [pid, c_ids] = oldParent.getComponent<component::Hierarchy>();
			std::erase(c_ids, childUuid);
		}
	}
	// Set new parent.
	parentId = iNewParent.getUUID();
	iNewParent.getComponent<component::Hierarchy>().childrenIds.push_back(childUuid);
	// Recompute local transform: local = inverse(newParentWorld) * currentWorld.
	const math::mat4 newLocal = math::inverse(*newParentWorld) * currentWorld;
	iChild.getComponent<component::Transform>().transform = math::Transform{newLocal};
}

void Scene::unparent(const Entity& iChild) const {
	if (!iChild)
		return;
	auto& [parentId, childrenIds] = iChild.getComponent<component::Hierarchy>();
	if (parentId == core::UUID{0})
		return;// Already root.
	// Compute world transform before unparenting.
	const math::Transform currentWorld = getWorldTransform(iChild);
	// Remove from parent's children list.
	if (const Entity parent = findEntityByUUID(parentId); parent) {
		auto& [p_id, c_ids] = parent.getComponent<component::Hierarchy>();
		std::erase(c_ids, iChild.getUUID());
	}
	parentId = core::UUID{0};
	// Store world transform as the new local transform.
	iChild.getComponent<component::Transform>().transform = currentWorld;
}

void Scene::destroyEntityWithChildren(Entity& ioEntity) {// NOLINT(misc-no-recursion)
	// Remove this entity from its parent's children list.
	if (const auto rootParentId = ioEntity.getComponent<component::Hierarchy>().parentId;
		rootParentId != core::UUID{0}) {
		if (const Entity parent = findEntityByUUID(rootParentId); parent)
			std::erase(parent.getComponent<component::Hierarchy>().childrenIds, ioEntity.getUUID());
	}
	// Collect the entire subtree iteratively.
	std::vector<entt::entity> toDestroy;
	std::vector<Entity> queue{ioEntity};
	while (!queue.empty()) {
		const Entity current = queue.back();
		queue.pop_back();
		toDestroy.push_back(static_cast<entt::entity>(current));
		for (const auto childId: current.getComponent<component::Hierarchy>().childrenIds) {
			if (const Entity child = findEntityByUUID(childId); child)
				queue.push_back(child);
		}
	}
	// The whole subtree is still intact when the scripts' `on_destroy` run.
	for (const auto handle: toDestroy) releaseRuntimeResources(Entity{handle, this});
	for (const auto handle: toDestroy) {
		if (m_primaryPlayerCache == handle)
			m_primaryPlayerCache = entt::null;
		if (const auto* idComp = registry.try_get<component::ID>(handle); idComp != nullptr)
			m_uuidIndex.erase(idComp->id);
		registry.destroy(handle);
	}
	ioEntity.m_entityHandle = entt::null;
}

void Scene::destroyEntityDeferred(const Entity& iEntity) {
	if (!iEntity || isPendingDestruction(iEntity))
		return;
	m_pendingDestructions.push_back(iEntity.getUUID());
}

auto Scene::isPendingDestruction(const Entity& iEntity) const -> bool {
	return iEntity && std::ranges::find(m_pendingDestructions, iEntity.getUUID()) != m_pendingDestructions.end();
}

auto Scene::isPendingDestructionInTree(const Entity& iEntity) const -> bool {
	Entity current = iEntity;
	// Bounded by the entity count so a corrupted (cyclic) hierarchy cannot loop forever.
	const size_t maxDepth = registry.view<component::ID>().size();
	for (size_t depth = 0; current && depth <= maxDepth; ++depth) {
		if (isPendingDestruction(current))
			return true;
		const auto parentId = current.getComponent<component::Hierarchy>().parentId;
		if (parentId == core::UUID{0})
			return false;
		current = findEntityByUUID(parentId);
	}
	return false;
}

void Scene::dispatchCollisionEvents() {
	const auto notify = [this](const core::UUID iSelf, const core::UUID iOther,
							   const physics::PhysicCommand::CollisionEvent& iEvent) -> void {
		const Entity self = findEntityByUUID(iSelf);
		if (!self || !self.hasComponent<component::LuaScript>() || isPendingDestructionInTree(self) ||
			!isEffectivelyVisible(self, /*iEditorMode=*/false))
			return;
		// Hold the instance itself: the callback may grow component storages and move the component.
		const auto* instance = self.getComponent<component::LuaScript>().instance.get();
		if (instance == nullptr || !instance->isValid())
			return;
		if (iEvent.sensor)
			instance->onContact(iEvent.ended ? "on_trigger_exit" : "on_trigger_enter", iOther);
		else if (iEvent.ended)
			instance->onContact("on_collision_exit", iOther);
		else
			instance->onCollision(iOther);
	};
	for (const auto& event: physics::PhysicCommand::takeCollisionEvents(*this)) {
		notify(event.entityA, event.entityB, event);
		notify(event.entityB, event.entityA, event);
	}
	const auto notifyBreak = [this](const core::UUID iSelf, const core::UUID iOther) -> void {
		const Entity self = findEntityByUUID(iSelf);
		if (!self || !self.hasComponent<component::LuaScript>() || isPendingDestructionInTree(self))
			return;
		if (const auto* instance = self.getComponent<component::LuaScript>().instance.get();
			instance != nullptr && instance->isValid())
			instance->onContact("on_joint_break", iOther);
	};
	for (const auto& broken: physics::PhysicCommand::takeJointBreaks(*this)) {
		notifyBreak(broken.entity, broken.connected);
		if (broken.connected != core::UUID{0})
			notifyBreak(broken.connected, broken.entity);
	}
}

void Scene::flushPendingDestructions() {
	while (!m_pendingDestructions.empty()) {
		for (const auto batch = std::exchange(m_pendingDestructions, {}); const auto uuid: batch) {
			const Entity root = findEntityByUUID(uuid);
			if (!root)
				continue;
			notifyModScripts("on_entity_destroy", uuid);
			for (const auto& member: collectSubtree(*this, root)) releaseRuntimeResources(member);
			if (Entity alive = findEntityByUUID(uuid); alive)
				destroyEntityWithChildren(alive);
		}
	}
}

auto Scene::duplicateSubtree(const Entity& iEntity) -> Entity {
	// Bind name-only links first, so the copies of a linked group link to each other, not to the originals.
	assignEntityLinkIds();
	// Duplicate the root entity.
	Entity newRoot = createEntity(iEntity.getName());
	copyCopiableComponents(newRoot, iEntity);
	// Reset hierarchy for the new root.
	auto& [parentId, childrenIds] = newRoot.getComponent<component::Hierarchy>();
	parentId = core::UUID{0};
	childrenIds.clear();
	std::unordered_map<core::UUID, core::UUID> remap{{iEntity.getUUID(), newRoot.getUUID()}};
	std::vector<Entity> copies{newRoot};
	std::vector<std::pair<Entity, Entity>> stack;
	for (const auto childId: iEntity.getComponent<component::Hierarchy>().childrenIds) {
		if (const Entity srcChild = findEntityByUUID(childId); srcChild)
			stack.emplace_back(srcChild, newRoot);
	}
	while (!stack.empty()) {
		const auto [srcEntity, dstParent] = stack.back();
		stack.pop_back();
		Entity newChild = createEntity(srcEntity.getName());
		copyCopiableComponents(newChild, srcEntity);
		auto& [pid, c_ids] = newChild.getComponent<component::Hierarchy>();
		pid = dstParent.getUUID();
		c_ids.clear();
		dstParent.getComponent<component::Hierarchy>().childrenIds.push_back(newChild.getUUID());
		remap.emplace(srcEntity.getUUID(), newChild.getUUID());
		copies.push_back(newChild);
		// Push source children for further duplication.
		for (const auto grandChildId: srcEntity.getComponent<component::Hierarchy>().childrenIds) {
			if (const Entity srcGrandChild = findEntityByUUID(grandChildId); srcGrandChild)
				stack.emplace_back(srcGrandChild, newChild);
		}
	}
	// Links between members of the subtree follow the copies; links to outside entities are kept.
	remapEntityLinks(copies, remap);
	return newRoot;
}

void Scene::rebuildHierarchyChildren() {
	std::unordered_map<core::UUID, entt::entity> byUuid;
	for (const auto view = registry.view<component::Hierarchy, component::ID>(); const auto entity: view) {
		view.get<component::Hierarchy>(entity).childrenIds.clear();
		byUuid.emplace(view.get<component::ID>(entity).id, entity);
	}
	for (const auto view = registry.view<component::Hierarchy, component::ID>(); const auto entity: view) {
		if (auto& parentId = view.get<component::Hierarchy>(entity).parentId;
			parentId != core::UUID{0} && !byUuid.contains(parentId)) {
			OWL_CORE_WARN("Scene: Parent {} of entity {} not found, entity moved to the root.",
						  static_cast<uint64_t>(parentId), static_cast<uint64_t>(view.get<component::ID>(entity).id))
			parentId = core::UUID{0};
		}
	}
	breakHierarchyCycles(byUuid);
	for (const auto view = registry.view<component::Hierarchy, component::ID>(); const auto entity: view) {
		if (const auto parentId = view.get<component::Hierarchy>(entity).parentId; parentId != core::UUID{0})
			registry.get<component::Hierarchy>(byUuid.at(parentId))
					.childrenIds.push_back(view.get<component::ID>(entity).id);
	}
}

void Scene::breakHierarchyCycles(const std::unordered_map<core::UUID, entt::entity>& iByUuid) {
	enum struct Mark : uint8_t { InProgress, Done };
	std::unordered_map<core::UUID, Mark> marks;
	marks.reserve(iByUuid.size());
	std::vector<core::UUID> path;
	for (const auto& [rootUuid, rootEntity]: iByUuid) {
		path.clear();
		core::UUID current = rootUuid;
		while (current != core::UUID{0} && !marks.contains(current)) {
			marks.emplace(current, Mark::InProgress);
			path.push_back(current);
			current = registry.get<component::Hierarchy>(iByUuid.at(current)).parentId;
		}
		if (current != core::UUID{0} && marks.at(current) == Mark::InProgress) {
			const core::UUID cutAt = path.back();
			OWL_CORE_WARN("Scene: Hierarchy cycle through entity {} broken, entity moved to the root.",
						  static_cast<uint64_t>(cutAt))
			registry.get<component::Hierarchy>(iByUuid.at(cutAt)).parentId = core::UUID{0};
		}
		for (const auto uuid: path) marks.at(uuid) = Mark::Done;
	}
}

template<>
OWL_API void Scene::onComponentAdded<component::ID>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::ID& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Tag>([[maybe_unused]] const Entity& iEntity,
													 [[maybe_unused]] component::Tag& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Transform>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::Transform& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Camera>([[maybe_unused]] const Entity& iEntity,
														component::Camera& ioComponent) {
	if (m_viewportSize.surface() > 0)
		ioComponent.camera.setViewportSize(m_viewportSize);
}

template<>
OWL_API void
Scene::onComponentAdded<component::SpriteRenderer>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::SpriteRenderer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::AnimatedSpriteRenderer>(
		[[maybe_unused]] const Entity& iEntity, [[maybe_unused]] component::AnimatedSpriteRenderer& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::CircleRenderer>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::CircleRenderer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::MeshRenderer>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::MeshRenderer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Light2D>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::Light2D& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Light>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Light& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::ReflectionProbe>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::ReflectionProbe& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Animator>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::Animator& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::MeshSockets>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::MeshSockets& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::SocketAttachment>([[maybe_unused]] const Entity& iEntity,
													 [[maybe_unused]] component::SocketAttachment& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::LightFlicker>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::LightFlicker& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::ParticleEmitter>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::ParticleEmitter& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Trail>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Trail& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Planet>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Planet& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::StreamingSource>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::StreamingSource& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Oscillator>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Oscillator& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Patrol>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Patrol& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Spline>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Spline& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::SplineFollower>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::SplineFollower& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::SequencePlayer>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::SequencePlayer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::WalkArea>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::WalkArea& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::WalkAgent>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::WalkAgent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::WalkBehind>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::WalkBehind& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NavMeshVolume>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::NavMeshVolume& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::NavAgent>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::NavAgent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NavObstacle>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::NavObstacle& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NavLink>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::NavLink& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::BehaviourTreeAgent>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::BehaviourTreeAgent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SteeringAgent>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::SteeringAgent& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::Drift>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Drift& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::GravitySource>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::GravitySource& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::SimulationLod>([[maybe_unused]] const Entity& iEntity,
															   component::SimulationLod& ioComponent) {
	ioComponent.m_demoted = false;
	ioComponent.m_coarseCountdown = 0;
}

template<>
OWL_API void Scene::onComponentAdded<component::FollowTarget>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::FollowTarget& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::RenderTarget>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::RenderTarget& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::ProceduralSky>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::ProceduralSky& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::DayNightCycle>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::DayNightCycle& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::FirstPersonController>(
		[[maybe_unused]] const Entity& iEntity, [[maybe_unused]] component::FirstPersonController& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Environment>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::Environment& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NativeScript>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::NativeScript& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Text>([[maybe_unused]] const Entity& iEntity,
													  [[maybe_unused]] component::Text& ioComponent) {
	if (ioComponent.font == nullptr) {
		if (app::Application::instanced()) {
			ioComponent.font = app::Application::get().getFontLibrary().getDefaultFont();
		}
	}
}

template<>
OWL_API void Scene::onComponentAdded<component::PhysicBody>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::PhysicBody& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PhysicJoint>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::PhysicJoint& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Player>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Player& ioComponent) {
	invalidatePrimaryPlayerCache();
}

template<>
OWL_API void Scene::onComponentAdded<component::Trigger>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::Trigger& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::EntityLink>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::EntityLink& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::BackgroundTexture>([[maybe_unused]] const Entity& iEntity,
													  [[maybe_unused]] component::BackgroundTexture& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Visibility>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Visibility& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Hierarchy>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::Hierarchy& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SoundSource>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::SoundSource& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SoundListener>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::SoundListener& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::ReverbZone>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::ReverbZone& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::AdaptiveMusic>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::AdaptiveMusic& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::LuaScript>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::LuaScript& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Canvas>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Canvas& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiRect>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiRect& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiText>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiText& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiImage>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::UiImage& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiPanel>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::UiPanel& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiButton>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiButton& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiSlider>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiSlider& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiProgressBar>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::UiProgressBar& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::UiLayout>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiLayout& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiWindow>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiWindow& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiTooltip>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::UiTooltip& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiToolCursor>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::UiToolCursor& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::HudMarker>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::HudMarker& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiFocus>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::UiFocus& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiScrollView>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::UiScrollView& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiList>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiList& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PrefabLink>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::PrefabLink& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::RendererTag>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::RendererTag& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Tilemap>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::Tilemap& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void
Scene::onComponentAdded<component::IsometricObject>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::IsometricObject& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void Scene::onComponentAdded<component::RaycastDoor>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::RaycastDoor& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void
Scene::onComponentAdded<component::RaycastPushWall>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::RaycastPushWall& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void Scene::onComponentAdded<component::VoxelWorld>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::VoxelWorld& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::FlyCamera>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::FlyCamera& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::ShipController>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::ShipController& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Replicated>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Replicated& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::VoxelPlayer>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::VoxelPlayer& ioComponent) {}

}// namespace owl::scene
