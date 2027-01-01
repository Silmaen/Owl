/**
 * @file Scene.cpp
 * @author Silmaen
 * @date 22/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/RegistryAccess.h"
#include "scene/Scene.h"
#include "scene/ScenePreview.h"

#include "SceneAudio.h"
#include "ScriptLoader.h"
#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "data/voxel/Chunk.h"
#include "data/voxel/TerrainGenerator.h"
#include "input/Input.h"
#include "math/elementaryFunctions.h"
#include "physics/PhysicCommand.h"
#include "renderer/Renderer.h"
#include "renderer/RendererVoxel.h"
#include "renderer/gpu/Framebuffer.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/HudLibrary.h"
#include "scene/HudTheme.h"
#include "scene/HudThemeLibrary.h"
#include "scene/KeptScenes.h"
#include "scene/RailsSchedule.h"
#include "scene/ScreenTransition.h"
#include "scene/Tileset.h"
#include "scene/WorldStreamer.h"
#include "scene/component/components.h"
#include "scene/nav/NavDebugDraw.h"
#include "scene/nav/NavWorld.h"
#include "scene/render/SceneRenderer.h"
#include "scene/ui/HudPass.h"
#include "script/CallValue.h"
#include "script/EntityHandle.h"
#include "script/ScriptInstance.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"
#include "systems/EngineSystems.h"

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

void copyCopiableComponents(Entity& oDst, const Entity& iSrc) {
	for (const auto& desc: ComponentRegistry::getAll())
		if (desc.copiable)
			desc.copy(oDst, iSrc);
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

void releaseSoundSource(const Scene& iScene, entt::registry& ioRegistry, const entt::entity iEntity) {
	auto& soundComp = ioRegistry.get<component::SoundSource>(iEntity).sound;
	if (auto* audio = iScene.getSound(); soundComp.runtimeHandle != sound::invalidSoundHandle && audio != nullptr)
		audio->stop(soundComp.runtimeHandle);
	soundComp.runtimeHandle = sound::invalidSoundHandle;
}

void releaseAdaptiveMusic(const Scene& iScene, entt::registry& ioRegistry, const entt::entity iEntity) {
	auto& music = ioRegistry.get<component::AdaptiveMusic>(iEntity);
	auto* audio = iScene.getSound();
	if (auto* mixer = audio != nullptr ? audio->getMixer() : nullptr; music.runtimePlayer && mixer != nullptr)
		music.runtimePlayer->stop(*mixer, 0.f);
	music.runtimePlayer.reset();
}

void releaseRuntimeResources(const Entity& iEntity) {
	auto& registry = scene::RegistryAccess::get(*iEntity.getScene());
	const auto handle = static_cast<entt::entity>(iEntity);
	if (registry.all_of<component::LuaScript>(handle))
		releaseLuaScript(registry, handle);
	if (registry.all_of<component::NativeScript>(handle))
		releaseNativeScript(registry, handle);
	physics::PhysicCommand::destroyBody(iEntity);
	if (registry.all_of<component::SoundSource>(handle))
		releaseSoundSource(*iEntity.getScene(), registry, handle);
	if (registry.all_of<component::AdaptiveMusic>(handle))
		releaseAdaptiveMusic(*iEntity.getScene(), registry, handle);
}

void connectRuntimeHooks(const Scene& iScene, entt::registry& ioRegistry) {
	ioRegistry.on_destroy<component::LuaScript>().connect<&releaseLuaScript>();
	ioRegistry.on_destroy<component::NativeScript>().connect<&releaseNativeScript>();
	ioRegistry.on_destroy<component::SoundSource>().connect<&releaseSoundSource>(iScene);
	ioRegistry.on_destroy<component::AdaptiveMusic>().connect<&releaseAdaptiveMusic>(iScene);
}

void disconnectRuntimeHooks(const Scene& iScene, entt::registry& ioRegistry) {
	ioRegistry.on_destroy<component::LuaScript>().disconnect<&releaseLuaScript>();
	ioRegistry.on_destroy<component::NativeScript>().disconnect<&releaseNativeScript>();
	ioRegistry.on_destroy<component::SoundSource>().disconnect<&releaseSoundSource>(iScene);
	ioRegistry.on_destroy<component::AdaptiveMusic>().disconnect<&releaseAdaptiveMusic>(iScene);
}

auto toDoubleVector(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

// Places the listener on the primary `SoundListener` and starts the `playOnStart` sources.
void startRuntimeSounds(Scene& ioScene) {
	auto* audio = ioScene.getSound();
	if (audio == nullptr)
		return;
	for (const auto view = ioScene.view<component::Transform, component::SoundListener>(); const auto entity: view) {
		if (!view.get<component::SoundListener>(entity).primary)
			continue;
		const auto wt = ioScene.getWorldTransform(Entity{entity, &ioScene});
		audio->setListenerPosition({wt.translation().x(), wt.translation().y(), wt.translation().z()});
		// Forward and up from the Z rotation (2D).
		const float rotZ = wt.rotation().z();
		audio->setListenerOrientation({math::sin(rotZ), math::cos(rotZ), 0.0f}, {0.0f, 0.0f, 1.0f});
		break;
	}
	if (audio->getState() != sound::SoundSystem::State::Running &&
		audio->getState() != sound::SoundSystem::State::Error)
		return;
	for (const auto view = ioScene.view<component::Transform, component::SoundSource>(); const auto entity: view)
		if (view.get<component::SoundSource>(entity).sound.playOnStart)
			std::ignore = sound::SoundHelper::playEntitySound(Entity{entity, &ioScene});
}

}// namespace

Scene::Scene()
	: m_systems{SystemSchedule::getDefault()},
	  mp_engineContext{app::Application::instanced() ? &app::Application::get().getEngineContext() : nullptr},
	  mp_keptScenes{mkShared<KeptScenes>()},
	  mp_taskScheduler{app::Application::instanced() ? &app::Application::get().getTaskScheduler() : nullptr},
	  mp_sceneRenderer{mkUniq<render::SceneRenderer>(*this)} {
	m_registry.on_construct<component::Visibility>().connect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_update<component::Visibility>().connect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_destroy<component::Visibility>().connect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_construct<component::Hierarchy>().connect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_update<component::Hierarchy>().connect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_destroy<component::Hierarchy>().connect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_construct<component::Transform>().connect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_destroy<component::Transform>().connect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_construct<component::Hierarchy>().connect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_destroy<component::Hierarchy>().connect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_construct<component::SpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_update<component::SpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_destroy<component::SpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_construct<component::AnimatedSpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_update<component::AnimatedSpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_destroy<component::AnimatedSpriteRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_construct<component::MeshRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_update<component::MeshRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_destroy<component::MeshRenderer>().connect<&Scene::onSpatialComponentChanged>(*this);
}

Scene::~Scene() {
	m_registry.on_construct<component::Visibility>().disconnect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_update<component::Visibility>().disconnect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_destroy<component::Visibility>().disconnect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_construct<component::Hierarchy>().disconnect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_update<component::Hierarchy>().disconnect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_destroy<component::Hierarchy>().disconnect<&Scene::onVisibilityChanged>(*this);
	m_registry.on_construct<component::Transform>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_destroy<component::Transform>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_construct<component::Hierarchy>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_destroy<component::Hierarchy>().disconnect<&Scene::onWorldLayoutChanged>(*this);
	m_registry.on_construct<component::SpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_update<component::SpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_destroy<component::SpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_construct<component::AnimatedSpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_update<component::AnimatedSpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_destroy<component::AnimatedSpriteRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_construct<component::MeshRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_update<component::MeshRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	m_registry.on_destroy<component::MeshRenderer>().disconnect<&Scene::onSpatialComponentChanged>(*this);
	disconnectRuntimeHooks(*this, m_registry);
	physics::PhysicCommand::destroy(*this);
}

auto Scene::getNavigation() const -> nav::NavWorld& {
	if (m_navigation == nullptr)
		m_navigation = mkUniq<nav::NavWorld>();
	return *m_navigation;
}

auto Scene::getRailsSchedule() -> RailsSchedule& {
	if (mp_railsSchedule == nullptr) {
		mp_railsSchedule = mkUniq<RailsSchedule>();
		for (const auto id: m_railsLedgers | std::views::keys) mp_railsSchedule->invalidate(id, true);
	}
	return *mp_railsSchedule;
}

void Scene::resetRailsSchedule() { mp_railsSchedule.reset(); }

auto Scene::copy(const shared<Scene>& iOther) -> shared<Scene> {
	shared<Scene> newScene = mkShared<Scene>();

	newScene->m_viewportSize = iOther->m_viewportSize;
	newScene->m_gameState = iOther->m_gameState;
	newScene->m_enabledRenderers = iOther->m_enabledRenderers;
	newScene->m_physicsSettings = iOther->m_physicsSettings;
	newScene->m_floatingOriginSettings = iOther->m_floatingOriginSettings;
	newScene->m_mixSettings = iOther->m_mixSettings;
	newScene->m_railsOrbits = iOther->m_railsOrbits;
	newScene->m_railsTime = iOther->m_railsTime;
	newScene->m_railsLedgers = iOther->m_railsLedgers;
	newScene->m_activeFrame = iOther->m_activeFrame;
	newScene->m_worldPartitionSettings = iOther->m_worldPartitionSettings;
	newScene->m_worldOrigin = iOther->m_worldOrigin;
	newScene->m_randomSeed = iOther->m_randomSeed;
	newScene->m_subspaceRates = iOther->m_subspaceRates;
	newScene->m_hudPath = iOther->m_hudPath;
	newScene->m_hudThemePath = iOther->m_hudThemePath;
	newScene->m_loadingScreen = iOther->m_loadingScreen;
	newScene->m_sceneScript = iOther->m_sceneScript;
	newScene->m_documentKind = iOther->m_documentKind;
	newScene->m_levelName = iOther->m_levelName;
	newScene->m_simulationClock.setSettings(iOther->m_simulationClock.getSettings());
	newScene->m_systems = iOther->m_systems;
	newScene->mp_engineContext = iOther->mp_engineContext;
	newScene->mp_taskScheduler = iOther->mp_taskScheduler;
	newScene->m_parallelMinEntities = iOther->m_parallelMinEntities;

	auto& srcSceneRegistry = scene::RegistryAccess::get(*iOther);
	auto& dstSceneRegistry = scene::RegistryAccess::get(*newScene);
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
	Entity entity = {m_registry.create(), this};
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
		markVisibilityChanged();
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
	m_registry.destroy(ioEntity.m_entityHandle);
	ioEntity.m_entityHandle = entt::null;
}

auto Scene::getActionMap() const -> shared<const input::ActionMap> {
	return mp_engineContext != nullptr ? mp_engineContext->getActionMap() : input::ActionMap::getDefault();
}

void Scene::runDataMigrations() {
	constexpr int64_t maxVersions = 10000;
	auto& state = m_gameState;
	const auto target = state.getMigrationTarget();
	if (target > state.getDataVersion() && state.isMigrationPending() && m_sceneScript.instance) {
		const auto from = state.getDataVersion();
		for (int64_t version = from + 1; version <= target && version - from <= maxVersions; ++version) {
			const auto name = std::format("__owl_migration_{}", version);
			if (!m_sceneScript.instance->hasFunction(name))
				continue;
			OWL_CORE_INFO("Scene: Migrating the game data to version {}.", version)
			if (!m_sceneScript.instance->callFunction(name))
				OWL_CORE_ERROR("Scene: The migration to version {} failed.", version)
		}
	}
	if (target > state.getDataVersion())
		state.setDataVersion(target);
	state.markMigrated();
}

void Scene::onStartRuntime() {
	OWL_PROFILE_FUNCTION()

	status = Status::Playing;
	m_playOutcome.reset();
	if (mp_engineContext != nullptr)
		m_simulationClock.setSettings(mp_engineContext->getSimulationSettings());
	m_simulationClock.reset();
	m_subspaceClocks.clear();
	m_subspaceRails.clear();
	m_subspaceTimes.clear();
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
	resetInput(startReplay());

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
	startRuntimeSounds(*this);
	if (auto* mixer = getSound() != nullptr ? getSound()->getMixer() : nullptr; mixer != nullptr) {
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
	runDataMigrations();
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
	for (const auto view = m_registry.view<component::LuaScript>(); const auto entity: view) {
		auto& luaScript = view.get<component::LuaScript>(entity);
		if (luaScript.scriptPath.empty())
			continue;
		const auto uuid = static_cast<uint64_t>(m_registry.get<component::ID>(entity).id);
		const auto* tag = m_registry.try_get<component::Tag>(entity);
		luaScript.instance = loadScriptInstance(*this, luaScript, uuid, tag != nullptr ? tag->tag : std::string{});
		if (luaScript.instance)
			luaScript.instance->onCreate();
		++luaCount;
	}
	OWL_CORE_DEBUG("Scene: Runtime start, {} Lua scripts compiled and created in {:.1f} ms.", luaCount,
				   ms(clk::now() - luaStart))
	notifyModScripts("on_scene_load");
	for (const auto view = m_registry.view<component::RenderTarget>(); const auto entity: view)
		view.get<component::RenderTarget>(entity).requestUpdate();
	startImagePreviews(*this);

	// Reset animated sprites
	for (const auto view = m_registry.view<component::AnimatedSpriteRenderer>(); const auto entity: view) {
		auto& anim = view.get<component::AnimatedSpriteRenderer>(entity);
		anim.m_currentFrame = anim.firstFrame;
		anim.m_elapsedTime = 0.0f;
		anim.m_playing = true;
	}
	// Start timer triggers and reset overlap state.
	for (const auto view = m_registry.view<component::Trigger>(); const auto ent: view) {
		auto& trigger = view.get<component::Trigger>(ent).trigger;
		trigger.setOverlapping(false);
		if (trigger.type == SceneTrigger::TriggerType::Timer)
			trigger.startTimer();
	}
	// Drop cached voxel meshes from a previous run; the scene renderer rebuilds them on the next rendered frame.
	if (mp_engineContext != nullptr)
		mp_engineContext->getVoxelMeshCache().clear();
	// Generation requested by the scene this one was copied from completes into that scene, not this one.
	for (const auto view = m_registry.view<component::VoxelWorld>(); const auto entity: view)
		view.get<component::VoxelWorld>(entity).pendingChunks.clear();
	connectRuntimeHooks(*this, m_registry);
	checkReplayStart();
	OWL_CORE_DEBUG("Scene: Runtime started in {:.1f} ms.", ms(clk::now() - runtimeStart))
}

void Scene::onEndRuntime() {
	OWL_PROFILE_FUNCTION()

	mp_keptScenes->clear();
	flushPendingDestructions();
	disconnectRuntimeHooks(*this, m_registry);
	m_cursorHidden = false;
	// Stop all active sounds (both component-based and Lua-created); a suspended scene has only the ones put aside.
	if (auto* audio = getSound(); audio != nullptr) {
		if (!m_suspended)
			audio->stopAll();
		else if (auto* mixer = audio->getMixer(); mixer != nullptr)
			mixer->stopHeld(std::exchange(m_heldSounds, 0));
	}
	for (auto&& [entity, music]: m_registry.view<component::AdaptiveMusic>().each()) music.runtimePlayer.reset();

	// Destroy Lua scripts
	if (m_sceneScript.instance && m_sceneScript.instance->isValid())
		m_sceneScript.instance->onDestroy();
	m_sceneScript.instance.reset();
	if (m_hudScript.instance && m_hudScript.instance->isValid())
		m_hudScript.instance->onDestroy();
	m_hudScript = component::LuaScript{};
	for (const auto view = m_registry.view<component::LuaScript>(); const auto entity: view) {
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
	m_events->clear();
	m_packTimes.clear();
	m_callbackSinks.clear();
	m_callbackTimes.clear();

	physics::PhysicCommand::destroy(*this);
	status = Status::Editing;
	m_suspended = false;
	m_changedFiles.clear();
	m_playOutcome.reset();
}

void Scene::onSuspendRuntime() {
	OWL_PROFILE_FUNCTION()

	if (m_suspended || status == Status::Editing)
		return;
	flushPendingDestructions();
	notifyAllScripts("on_scene_suspend");
	m_suspended = true;
	if (auto* mixer = getSound() != nullptr ? getSound()->getMixer() : nullptr; mixer != nullptr)
		m_heldSounds = mixer->holdAll();
	m_recordArmed = false;
	m_recording.reset();
	mp_playback.reset();
	teleportRequest = {};
	saveLoadRequest = {};
}

void Scene::onResumeRuntime() {
	OWL_PROFILE_FUNCTION()

	if (!m_suspended)
		return;
	m_suspended = false;
	// The session of the context, without role here, starts over with this scene at its next frame.
	if (mp_engineContext != nullptr && mp_engineContext->hasNetworkSession())
		m_networkHook.reset();
	m_framePointer.reset();
	resetInput(mp_engineContext != nullptr ? mp_engineContext->getInput().readState() : input::InputState{});
	// A button still held from the scene left is no click on a widget of this one.
	m_uiInputState.wasPressed = true;
	if (auto* mixer = getSound() != nullptr ? getSound()->getMixer() : nullptr; mixer != nullptr)
		mixer->resumeHeld(std::exchange(m_heldSounds, 0));
	// The cache holds the voxel meshes of the scene that played meanwhile.
	if (mp_engineContext != nullptr)
		mp_engineContext->getVoxelMeshCache().clear();
	for (const auto view = m_registry.view<component::RenderTarget>(); const auto entity: view)
		view.get<component::RenderTarget>(entity).requestUpdate();
	for (const auto& file: std::exchange(m_changedFiles, {})) std::ignore = onAssetFileChanged(file);
	notifyAllScripts("on_scene_resume");
}

void Scene::setKeptScenes(const shared<KeptScenes>& iKept) {
	mp_keptScenes = iKept != nullptr ? iKept : mkShared<KeptScenes>();
}

void Scene::resetInput(const input::InputState& iHeld) {
	m_frameInput.reset(iHeld);
	m_tickInput.reset(iHeld);
	m_inputSampler.reset(iHeld);
	m_frameActions.update(getActionMap(), m_frameInput);
	m_tickActions.update(getActionMap(), m_tickInput);
}

void Scene::onUpdateRuntime(const core::Timestep& iTimeStep, const bool iRender) {
	OWL_PROFILE_FUNCTION()

	if (m_suspended)
		return;
	using clock = std::chrono::steady_clock;
	const bool timed = m_runtimeTimingsEnabled;
	const auto now = [timed]() -> clock::time_point { return timed ? clock::now() : clock::time_point{}; };
	const auto elapsedMs = [](const clock::time_point& iFrom, const clock::time_point& iTo) -> double {
		return std::chrono::duration<double, std::milli>(iTo - iFrom).count();
	};
	const auto tStart = now();
	m_lastRuntimeTimings = {};
	m_callbackTimes.clear();
	if (timed != m_callbackTimed)
		setCallbackTimed(timed);
	if (timed)
		for (auto& source: m_callbackSinks)
			for (auto& entry: source.sink->calls) entry.second.nanoseconds = 0;
	for (auto& pack: m_packTimes)
		pack.lastFrameMs = static_cast<double>(std::exchange(pack.sink->nanoseconds, 0)) / 1'000'000.0;
	input::InputState frameInput;
	const core::Timestep& frameStep = beginReplayFrame(iTimeStep, frameInput) ? m_replayTimeStep : iTimeStep;
	m_toastTimer = std::max(0.f, m_toastTimer - frameStep.getSeconds());
	m_realFrameSeconds = frameStep.getSeconds();
	mp_sceneRenderer->advanceResidencyClock(static_cast<double>(m_realFrameSeconds));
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
	if (status == Status::Ended) {
		m_systems.run(SystemPhase::Ended, *this, {.timeStep = frameStep, .render = iRender});
		endReplayFrame();
		return;
	}
	const uint32_t ticks = m_simulationClock.advance(m_railsFactor > 1.0 ? m_clockTimeStep : sceneStep);
	advanceSubspaces(sceneStep);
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
	mp_sceneRenderer->clearLayerContentCache();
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
		for (const auto& source: m_callbackSinks)
			for (const auto& [callback, time]: source.sink->calls)
				if (time.nanoseconds != 0)
					m_callbackTimes.push_back({.script = source.path,
											   .callback = callback,
											   .ms = static_cast<double>(time.nanoseconds) / 1'000'000.0});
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
		const auto subtree = collectSubtree(*this, root);
		for (const auto& member: subtree) startSpawnedEntity(member);
		std::vector<const script::ScriptInstance*> listeners;
		for (const auto* script: {&m_sceneScript, &m_hudScript}) listeners.push_back(script->instance.get());
		for (const auto& modScript: m_modScripts) listeners.push_back(modScript.instance.get());
		std::erase_if(listeners, [](const script::ScriptInstance* iInstance) -> bool {
			return iInstance == nullptr || !iInstance->isValid() || !iInstance->hasFunction("on_entity_spawn");
		});
		for (const auto& member: subtree) {
			const std::array<script::CallValue, 2> args{static_cast<int64_t>(script::getEntityHandle(*this, member)),
														static_cast<int64_t>(script::getEntityHandle(*this, uuid))};
			for (const auto* listener: listeners) std::ignore = listener->callFunction("on_entity_spawn", args);
		}
	}
}

auto Scene::getUnknownComponents() const -> std::vector<UnknownComponentUse> {
	std::vector<UnknownComponentUse> uses;
	for (const auto&& [entity, unknown, id]:
		 m_registry.view<const component::UnknownComponents, const component::ID>().each())
		for (const auto& entry: unknown.entries) uses.push_back({.entity = id.id, .key = entry.key});
	return uses;
}

auto Scene::getPackScriptTime(const std::string_view iPackId) const -> double {
	const auto found = std::ranges::find(m_packTimes, iPackId, &PackScriptTime::packId);
	return found == m_packTimes.end() ? 0.0 : found->lastFrameMs;
}

auto Scene::getPackTimeSink(const std::string& iPackId) -> shared<script::ScriptTime> {
	if (const auto found = std::ranges::find(m_packTimes, iPackId, &PackScriptTime::packId); found != m_packTimes.end())
		return found->sink;
	m_packTimes.push_back({.packId = iPackId, .sink = mkShared<script::ScriptTime>(), .lastFrameMs = 0.0});
	return m_packTimes.back().sink;
}

auto Scene::getScriptCallbackSink(const std::string& iScriptPath) -> shared<script::ScriptCallbackSink> {
	if (const auto found = std::ranges::find(m_callbackSinks, iScriptPath, &CallbackSource::path);
		found != m_callbackSinks.end())
		return found->sink;
	auto sink = mkShared<script::ScriptCallbackSink>();
	sink->enabled = m_callbackTimed;
	m_callbackSinks.push_back({.path = iScriptPath, .sink = sink});
	return sink;
}

void Scene::setCallbackTimed(const bool iTimed) {
	m_callbackTimed = iTimed;
	for (const auto& source: m_callbackSinks) source.sink->enabled = iTimed;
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

void Scene::notifyAllScripts(const std::string& iEvent) {
	const auto notify = [&iEvent](const script::ScriptInstance* iInstance) -> void {
		if (iInstance != nullptr && iInstance->isValid() && iInstance->hasFunction(iEvent))
			std::ignore = iInstance->callFunction(iEvent);
	};
	notify(m_sceneScript.instance.get());
	notify(m_hudScript.instance.get());
	notifyModScripts(iEvent);
	// Looked up again one by one: a script may take the component of another away.
	std::vector<core::UUID> scripted;
	for (const auto&& [entity, luaScript, id]: m_registry.view<component::LuaScript, component::ID>().each())
		if (luaScript.instance)
			scripted.push_back(id.id);
	for (const auto uuid: scripted)
		if (const Entity entity = findEntityByUUID(uuid); entity && entity.hasComponent<component::LuaScript>())
			notify(entity.getComponent<component::LuaScript>().instance.get());
}

void Scene::startSpawnedEntity(const Entity& iEntity) {
	if (iEntity.hasComponent<component::AnimatedSpriteRenderer>()) {
		auto& anim = iEntity.getComponent<component::AnimatedSpriteRenderer>();
		anim.m_currentFrame = anim.firstFrame;
		anim.m_elapsedTime = 0.0f;
		anim.m_playing = true;
	}
	if (iEntity.hasComponent<component::SoundSource>() &&
		iEntity.getComponent<component::SoundSource>().sound.playOnStart && getSound() != nullptr &&
		getSound()->getState() == sound::SoundSystem::State::Running)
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
	if (iFrame.tickCount == 0) {
		runSubspaceTicks(iFrame, true);
		return;
	}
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
		m_subspaceTimes[0] += m_simulationClock.getStepSeconds() * m_railsFactor;
	}
	m_inTick = false;
	runSubspaceTicks(iFrame, false);
}

void Scene::renderRuntimeFrame(const core::Timestep& iTimeStep) {
	renderer::Camera* mainCamera = nullptr;
	bool drawsWorld = true;
	math::Transform camTransform;
	for (const auto view = m_registry.view<component::Transform, component::Camera>(); const auto entity: view) {
		if (auto& camera = view.get<component::Camera>(entity); camera.primary) {
			mainCamera = &camera.camera;
			drawsWorld = camera.enabled;
			camTransform = mp_sceneRenderer->getCameraTransform(Entity{entity, this});
			break;
		}
	}
	if (mainCamera == nullptr)
		return;
	updateVoxelStreaming(camTransform.translation());
	mainCamera->setTransform(camTransform());
	mp_sceneRenderer->renderTargets();
	if (drawsWorld)
		mp_sceneRenderer->renderView(*mainCamera);
	else
		mp_sceneRenderer->renderHudOnly();

	if (mp_engineContext == nullptr || !m_drawsTransition)
		return;
	auto& transition = mp_engineContext->getScreenTransition();
	transition.update(iTimeStep.getSeconds());
	transition.render(rendering(), static_cast<float>(m_viewportSize.x()), static_cast<float>(m_viewportSize.y()));
}

auto Scene::warmUp(renderer::gpu::Framebuffer& iTarget) -> bool {
	OWL_PROFILE_FUNCTION()

	const auto size = iTarget.getSpecification().size;
	onViewportResize(size);
	const auto camera = getPrimaryCamera();
	if (!camera)
		return true;
	m_worldTransformCacheActive = true;
	prepareWorldTransforms();
	// Drawn as in Play: what only the editor shows is left out.
	const auto previous = std::exchange(status, Status::Playing);
	mp_sceneRenderer->renderTargets(true);
	const bool settled = mp_sceneRenderer->warmUp(camera, iTarget);
	status = previous;
	m_worldTransformCacheActive = false;
	return settled;
}

void Scene::onRenderRuntime() {
	OWL_PROFILE_FUNCTION()

	m_worldTransformCacheActive = true;
	prepareWorldTransforms();

	// find camera
	renderer::Camera* mainCamera = nullptr;
	bool drawsWorld = true;
	math::mat4 cameraTransform;
	math::Transform camTransform;
	for (const auto view = m_registry.view<component::Transform, component::Camera>(); const auto entity: view) {
		auto [transform, camera] = view.get<component::Transform, component::Camera>(entity);
		if (camera.primary) {
			mainCamera = &camera.camera;
			drawsWorld = camera.enabled;
			const Entity camEntity{entity, this};
			camTransform = mp_sceneRenderer->getCameraTransform(camEntity);
			cameraTransform = camTransform();
			break;
		}
	}

	if (status == Status::Ended) {
		if (mainCamera != nullptr && m_playOutcome.has_value() && !m_playOutcome->message.empty()) {
			const auto font = app::Application::get().getFontLibrary().getDefaultFont();
			math::Transform textTransform = camTransform;
			textTransform.translation().z() = 0;
			textTransform.scale().x() = 3.f;
			mainCamera->setTransform(cameraTransform);
			rendering().get2D().resetStats();
			rendering().get2D().beginScene(*mainCamera);
			rendering().get2D().drawString({.transform = textTransform,
											.text = m_playOutcome->message,
											.font = font,
											.color = {1, 1, 1, 1},
											.entityId = 0});
			rendering().get2D().endScene();
		}
		return;
	}

	// Render 2D
	if (mainCamera != nullptr) {
		mainCamera->setTransform(cameraTransform);
		mp_sceneRenderer->renderTargets();
		if (drawsWorld)
			mp_sceneRenderer->renderView(*mainCamera);
		else
			mp_sceneRenderer->renderHudOnly();
		if (mp_engineContext != nullptr && m_drawsTransition)
			mp_engineContext->getScreenTransition().render(rendering(), static_cast<float>(m_viewportSize.x()),
														   static_cast<float>(m_viewportSize.y()));
	}
	m_worldTransformCacheActive = false;
}

void Scene::onUpdateEditor(const core::Timestep& iTimeStep, const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	m_toastTimer = std::max(0.f, m_toastTimer - iTimeStep.getSeconds());
	m_materialSeconds += static_cast<double>(iTimeStep.getSeconds());
	mp_sceneRenderer->advanceResidencyClock(static_cast<double>(iTimeStep.getSeconds()));
	syncWorldPositions();
	// Stream procedural voxel terrain around the editor camera (its world position is the inverse-view translation).
	const math::mat4 camToWorld = inverse(iCamera.getView());
	updateVoxelStreaming(math::vec3{camToWorld(0, 3), camToWorld(1, 3), camToWorld(2, 3)});
	systems::applyDayNightCycles(*this);
	updateAnimators(iTimeStep.getSeconds(), true);
	updateSocketAttachments();
	systems::advanceEffects(*this, iTimeStep.getSeconds(), true);
	mp_sceneRenderer->renderTargets();
	renderEditorView(iCamera);
}

void Scene::renderEditorView(const renderer::Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	mp_sceneRenderer->clearLayerContentCache();
	m_inUpdatePass = true;
	m_worldTransformCacheActive = true;
	prepareWorldTransforms();
	mp_sceneRenderer->renderView(iCamera);
	// Disarm per-pass caches; the next tick repopulates from scratch.
	m_inUpdatePass = false;
	m_worldTransformCacheActive = false;
}

void Scene::endPlay(PlayOutcome iOutcome) {
	m_playOutcome = std::move(iOutcome);
	status = Status::Ended;
}

auto Scene::hasDepthTested2DLayer() const -> bool { return mp_sceneRenderer->hasDepthTested2DLayer(); }

auto Scene::layerAccepts(const Entity& iEntity) const -> bool { return mp_sceneRenderer->layerAccepts(iEntity); }

auto Scene::getSelfDrawnLayer() const -> shared<renderer::RenderLayer> { return mp_sceneRenderer->getSelfDrawnLayer(); }

auto Scene::projectToViewport(const Entity& iEntity, const math::vec3& iWorld, const math::vec2ui& iViewport) const
		-> std::optional<renderer::ViewportPoint> {
	return mp_sceneRenderer->projectToViewport(iEntity, iWorld, iViewport);
}

auto Scene::worldToViewport(const math::vec3& iWorld, const Entity& iCamera, const Entity& iRouted) const
		-> std::optional<renderer::ViewportPoint> {
	return mp_sceneRenderer->worldToViewport(iWorld, iCamera, iRouted);
}

auto Scene::worldToViewport(const math::vec3& iWorld) const -> std::optional<renderer::ViewportPoint> {
	return mp_sceneRenderer->worldToViewport(iWorld, Entity{}, Entity{});
}

auto Scene::worldPositionToViewport(const math::vec3d& iPosition, const Entity& iCamera) const
		-> std::optional<renderer::ViewportPoint> {
	return mp_sceneRenderer->worldPositionToViewport(iPosition, iCamera);
}

auto Scene::entityToViewport(const Entity& iEntity, const math::vec3& iOffset) const
		-> std::optional<renderer::ViewportPoint> {
	return mp_sceneRenderer->entityToViewport(iEntity, iOffset, Entity{});
}

auto Scene::entityToViewport(const Entity& iEntity, const math::vec3& iOffset, const Entity& iCamera) const
		-> std::optional<renderer::ViewportPoint> {
	return mp_sceneRenderer->entityToViewport(iEntity, iOffset, iCamera);
}

auto Scene::getViewerPosition() const -> std::optional<math::vec3> { return mp_sceneRenderer->getViewerPosition(); }

void Scene::renderTargets() { mp_sceneRenderer->renderTargets(); }

auto Scene::getShadowStatistics() const -> renderer::ShadowCacheStats { return mp_sceneRenderer->getShadowStats(); }

auto Scene::getResidencyStatistics() const -> renderer::ResidencyStats { return mp_sceneRenderer->getResidencyStats(); }

auto Scene::getPlanetMemory(const Entity& iPlanet) const -> std::optional<renderer::PlanetMemory> {
	if (!iPlanet)
		return std::nullopt;
	return mp_sceneRenderer->getBodyMemory(static_cast<entt::entity>(iPlanet));
}

void Scene::applyLighting2D(const bool iEditorMode, const Layer2DLighting& iLayer) {
	mp_sceneRenderer->applyLighting2D(iEditorMode, iLayer);
}

auto Scene::getLighting2D() const -> const renderer::Lighting2D& { return mp_sceneRenderer->getLighting2D(); }

auto Scene::getReflectionProbes() const -> std::span<const renderer::ReflectionProbeData> {
	return mp_sceneRenderer->getReflectionProbes();
}

auto Scene::getReflectionProbeCaptureCount() const -> uint64_t {
	return mp_sceneRenderer->getReflectionProbeCaptureCount();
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

auto Scene::getRenderTarget(const std::string& iName) const -> shared<renderer::gpu::Framebuffer> {
	for (const auto view = m_registry.view<const component::RenderTarget>(); const auto handle: view) {
		if (const auto& target = view.get<const component::RenderTarget>(handle); target.targetName == iName)
			return target.m_framebuffer;
	}
	return nullptr;
}

auto Scene::getWorldStreamer() -> WorldStreamer& {
	if (!mp_worldStreamer)
		mp_worldStreamer = mkShared<WorldStreamer>();
	return *mp_worldStreamer;
}

auto Scene::getEntityWorldPosition(const Entity& iEntity) const -> math::vec3d {
	if (iEntity.hasComponent<component::WorldPosition>() && iEntity.hasComponent<component::Hierarchy>() &&
		iEntity.getComponent<component::Hierarchy>().parentId == core::UUID{0})
		return iEntity.getComponent<component::WorldPosition>().position +
			   getFrameOffset(iEntity.getComponent<component::WorldPosition>().frame);
	const auto* hierarchy = m_registry.try_get<component::Hierarchy>(static_cast<entt::entity>(iEntity));
	if (hierarchy != nullptr && hierarchy->parentId != core::UUID{0})
		return composeWorldInDouble(iEntity).place;
	return m_worldOrigin + toDoubleVector(getWorldTransform(iEntity).translation());
}

auto Scene::composeWorldInDouble(const Entity& iEntity) const -> PreciseWorld {
	math::mat4 below = math::identity<float, 4>();
	Entity root = iEntity;
	for (int depth = 0; depth < 64; ++depth) {
		const core::UUID parent = root.getComponent<component::Hierarchy>().parentId;
		if (parent == core::UUID{0})
			break;
		const Entity next = findEntityByUUID(parent);
		if (!next)
			break;
		below = root.getComponent<component::Transform>().transform() * below;
		root = next;
	}
	const auto frame = component::getPlanetFrame(*this, root);
	const math::vec3& scale = root.getComponent<component::Transform>().transform.scale();
	const std::array rootColumns{frame.axisX * static_cast<double>(scale.x()),
								 frame.axisY * static_cast<double>(scale.y()),
								 frame.axisZ * static_cast<double>(scale.z())};
	const auto turn = [&rootColumns, &below](const size_t iColumn) -> math::vec3d {
		return rootColumns[0] * static_cast<double>(below(0, iColumn)) +
			   rootColumns[1] * static_cast<double>(below(1, iColumn)) +
			   rootColumns[2] * static_cast<double>(below(2, iColumn));
	};
	return {.columns = {turn(0), turn(1), turn(2)}, .place = frame.centre + turn(3)};
}

auto Scene::isInSubtree(entt::entity iHandle, const entt::entity iRoot) const -> bool {
	for (int depth = 0; depth < 64 && iHandle != entt::null; ++depth) {
		if (iHandle == iRoot)
			return true;
		const auto* hierarchy = m_registry.try_get<component::Hierarchy>(iHandle);
		if (hierarchy == nullptr || hierarchy->parentId == core::UUID{0})
			return false;
		iHandle = static_cast<entt::entity>(findEntityByUUID(hierarchy->parentId));
	}
	return false;
}

void Scene::renderHud(const math::vec2ui& iViewport, const bool iEditorMode) {
	ui::HudPass::render(*this, iViewport, iEditorMode);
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

	if (!hasProceduralVoxelWorld(m_registry))
		return;
	if (!m_voxelStream)
		m_voxelStream = mkShared<VoxelStreamState>();
	installFinishedVoxelChunks(m_registry, *m_voxelStream);

	constexpr int32_t kMaxPushPerFrame = 16;
	int32_t budget = kMaxPushPerFrame;
	const math::vec3i camBlock{static_cast<int32_t>(std::floor(iCameraWorldPos.x())),
							   static_cast<int32_t>(std::floor(iCameraWorldPos.y())),
							   static_cast<int32_t>(std::floor(iCameraWorldPos.z()))};
	for (const auto view = m_registry.view<component::VoxelWorld>(); const auto entity: view) {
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

void Scene::resolveAllEntityLinks() {
	OWL_PROFILE_FUNCTION()

	std::unordered_map<std::string, entt::entity> tagIndex;
	const auto byName = [this, &tagIndex](const std::string& iName) -> Entity {
		if (tagIndex.empty())
			for (const auto view = m_registry.view<component::Tag>(); const auto entity: view)
				tagIndex.emplace(view.get<component::Tag>(entity).tag, entity);
		const auto it = tagIndex.find(iName);
		return it != tagIndex.end() ? Entity{it->second, this} : Entity{};
	};
	for (const auto view = m_registry.view<component::EntityLink>(); const auto entity: view) {
		auto& link = view.get<component::EntityLink>(entity);
		link.linkedEntity = {};
		if (link.linkedEntityId != core::UUID{0}) {
			if (const Entity target = findEntityByUUID(link.linkedEntityId); target) {
				link.linkedEntity = target;
				link.linkedEntityName = target.getName();
				link.wasUnresolvedReported = false;
				continue;
			}
			OWL_CORE_WARN("Scene: Entity link of '{}' targets deleted entity '{}', link ignored.",
						  Entity(entity, this).getName(), link.linkedEntityName)
			link.wasUnresolvedReported = true;
			continue;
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
		const Entity target = findEntityByUUID(ioLink.linkedEntityId);
		if (!target)
			return false;
		ioLink.linkedEntity = target;
		ioLink.linkedEntityName = target.getName();
		return true;
	}
	if (ioLink.linkedEntityName.empty())
		return false;
	for (const auto view = m_registry.view<component::Tag>(); const auto entity: view) {
		if (view.get<component::Tag>(entity).tag == ioLink.linkedEntityName) {
			ioLink.linkedEntity = Entity{entity, self};
			ioLink.linkedEntityId = ioLink.linkedEntity.getUUID();
			return true;
		}
	}
	return false;
}

void Scene::assignEntityLinkIds() {
	const auto links = m_registry.view<component::EntityLink>();
	if (std::ranges::none_of(links, [&links](const entt::entity iEntity) -> bool {
			const auto& link = links.get<component::EntityLink>(iEntity);
			return link.linkedEntityId == core::UUID{0} && !link.linkedEntityName.empty();
		}))
		return;
	std::unordered_map<std::string, core::UUID> tagIndex;
	for (const auto view = m_registry.view<component::Tag, component::ID>(); const auto entity: view)
		tagIndex.emplace(view.get<component::Tag>(entity).tag, view.get<component::ID>(entity).id);
	for (const auto entity: links) {
		auto& link = links.get<component::EntityLink>(entity);
		if (link.linkedEntityId != core::UUID{0} || link.linkedEntityName.empty())
			continue;
		if (const auto it = tagIndex.find(link.linkedEntityName); it != tagIndex.end())
			link.linkedEntityId = it->second;
	}
}

auto Scene::getRenderer() const -> renderer::Renderer* {
	return mp_engineContext != nullptr ? &mp_engineContext->getRenderer() : nullptr;
}

auto Scene::rendering() const -> renderer::Renderer& {
	OWL_CORE_ASSERT(mp_engineContext != nullptr, "Scene: Rendering without an engine context.")
	return mp_engineContext->getRenderer();
}

auto Scene::getSound() const -> sound::SoundSystem* {
	return mp_engineContext != nullptr && !m_silent ? &mp_engineContext->getSound() : nullptr;
}

void Scene::remapEntityLinks(const std::vector<Entity>& iEntities,
							 const std::unordered_map<core::UUID, core::UUID>& iRemap) {
	for (const auto& desc: ComponentRegistry::getAll()) {
		if (!desc.remapEntityRefs)
			continue;
		for (auto entity: iEntities)
			if (entity)
				desc.remapEntityRefs(entity, iRemap);
	}
}

void Scene::onViewportResize(const math::vec2ui& iSize) {

	if (iSize.surface() == 0)
		return;
	m_viewportSize = iSize;
	// Resize our non-FixedAspectRatio cameras
	for (const auto view = m_registry.view<component::Camera>(); const auto entity: view) {
		if (auto& cameraComponent = view.get<component::Camera>(entity); !cameraComponent.fixedAspectRatio)
			cameraComponent.camera.setViewportSize(iSize);
	}
}

auto Scene::getAllEntities() const -> std::vector<Entity> {
	std::vector<Entity> entities;
	for (auto&& [e]: m_registry.storage<entt::entity>()->each()) { entities.emplace_back(e, const_cast<Scene*>(this)); }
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
	for (const auto view = m_registry.view<component::Camera>(); const auto entity: view) {
		if (view.get<component::Camera>(entity).primary)
			return Entity{entity, self};
	}
	return {};
}

auto Scene::getPrimaryPlayer() const -> Entity {
	auto* self = const_cast<Scene*>(this);

	if (m_primaryPlayerCache != entt::null && m_registry.valid(m_primaryPlayerCache)) {
		if (const auto* player = m_registry.try_get<component::Player>(m_primaryPlayerCache);
			player != nullptr && player->primary)
			return Entity{m_primaryPlayerCache, self};
		// Cached entity is no longer a primary player — fall through to rescan.
		m_primaryPlayerCache = entt::null;
	}
	for (const auto view = m_registry.view<component::Player>(); const auto entity: view) {
		if (view.get<component::Player>(entity).primary) {
			m_primaryPlayerCache = entity;
			return Entity{entity, self};
		}
	}
	return {};
}

auto Scene::getEntityCount() const -> uint32_t {
	const auto* st = m_registry.storage<component::ID>();
	if (st == nullptr)
		return 0;
	return static_cast<uint32_t>(st->size());
}

auto Scene::findEntityByUUID(const core::UUID iUuid) const -> Entity {
	auto* self = const_cast<Scene*>(this);
	if (const auto it = m_uuidIndex.find(iUuid); it != m_uuidIndex.end()) {
		if (m_registry.valid(it->second) && m_registry.try_get<component::ID>(it->second) != nullptr &&
			m_registry.get<component::ID>(it->second).id == iUuid)
			return Entity{it->second, self};
		m_uuidIndex.erase(it);
	}
	for (const auto view = m_registry.view<component::ID>(); const auto entity: view) {
		if (view.get<component::ID>(entity).id == iUuid) {
			m_uuidIndex.insert_or_assign(iUuid, entity);
			return Entity{entity, self};
		}
	}
	return {};
}

auto Scene::getRootEntities() const -> std::vector<Entity> {
	std::vector<Entity> entities;
	for (auto&& [e]: m_registry.storage<entt::entity>()->each()) {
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

void Scene::setEditorVoxelHighlight(const bool iShow, const math::vec3i& iBlock, const math::vec3i& iNormal) {
	m_hasVoxelHighlight = iShow;
	if (iShow) {
		m_voxelHighlightBlock = iBlock;
		m_voxelHighlightNormal = iNormal;
	}
}

auto Scene::wantsCursorCapture() const -> bool {
	const auto view = m_registry.view<component::VoxelPlayer>();
	const auto walkers = m_registry.view<component::FirstPersonController>();
	const auto ships = m_registry.view<component::ShipController>();
	const bool held = m_paused || m_uiInputState.windowShown;
	return std::ranges::any_of(view,
							   [&](const auto iEntity) -> bool {
								   return !held && view.get<component::VoxelPlayer>(iEntity).captureCursor;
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
	markVisibilityChanged();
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
	markVisibilityChanged();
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
		if (const auto* idComp = m_registry.try_get<component::ID>(handle); idComp != nullptr)
			m_uuidIndex.erase(idComp->id);
		m_registry.destroy(handle);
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
	const size_t maxDepth = m_registry.view<component::ID>().size();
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
	dispatchInvalidBodies();
	const auto notifyBreak = [this](const core::UUID iSelf, const core::UUID iOther) -> void {
		const Entity self = findEntityByUUID(iSelf);
		if (!self || !self.hasComponent<component::LuaScript>() || isPendingDestructionInTree(self))
			return;
		if (const auto* instance = self.getComponent<component::LuaScript>().instance.get();
			instance != nullptr && instance->isValid())
			instance->onContact("on_joint_break", iOther);
	};
	const auto breaks = physics::PhysicCommand::takeJointBreaks(*this);
	if (breaks.empty())
		return;
	std::vector<const script::ScriptInstance*> listeners;
	for (const auto* script: {&m_sceneScript, &m_hudScript}) listeners.push_back(script->instance.get());
	for (const auto& modScript: m_modScripts) listeners.push_back(modScript.instance.get());
	std::erase_if(listeners, [](const script::ScriptInstance* iInstance) -> bool {
		return iInstance == nullptr || !iInstance->isValid() || !iInstance->hasFunction("on_joint_break");
	});
	for (const auto& broken: breaks) {
		notifyBreak(broken.entity, broken.connected);
		if (broken.connected != core::UUID{0})
			notifyBreak(broken.connected, broken.entity);
		const std::array<script::CallValue, 2> args{
				static_cast<int64_t>(script::getEntityHandle(*this, broken.entity)),
				static_cast<int64_t>(script::getEntityHandle(*this, broken.connected))};
		for (const auto* listener: listeners) std::ignore = listener->callFunction("on_joint_break", args);
	}
}

void Scene::dispatchInvalidBodies() {
	const auto invalid = physics::PhysicCommand::takeInvalidBodies(*this);
	if (invalid.empty())
		return;
	std::vector<const script::ScriptInstance*> listeners;
	for (const auto* script: {&m_sceneScript, &m_hudScript}) listeners.push_back(script->instance.get());
	for (const auto& modScript: m_modScripts) listeners.push_back(modScript.instance.get());
	for (const auto uuid: invalid) {
		const Entity self = findEntityByUUID(uuid);
		if (!self || isPendingDestructionInTree(self))
			continue;
		const std::array<script::CallValue, 1> args{static_cast<int64_t>(script::getEntityHandle(*this, uuid))};
		auto targets = listeners;
		if (self.hasComponent<component::LuaScript>())
			targets.push_back(self.getComponent<component::LuaScript>().instance.get());
		for (const auto* target: targets)
			if (target != nullptr && target->isValid() && target->hasFunction("on_physics_invalid"))
				std::ignore = target->callFunction("on_physics_invalid", args);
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
	for (const auto view = m_registry.view<component::Hierarchy, component::ID>(); const auto entity: view) {
		view.get<component::Hierarchy>(entity).childrenIds.clear();
		byUuid.emplace(view.get<component::ID>(entity).id, entity);
	}
	for (const auto view = m_registry.view<component::Hierarchy, component::ID>(); const auto entity: view) {
		if (auto& parentId = view.get<component::Hierarchy>(entity).parentId;
			parentId != core::UUID{0} && !byUuid.contains(parentId)) {
			OWL_CORE_WARN("Scene: Parent {} of entity {} not found, entity moved to the root.",
						  static_cast<uint64_t>(parentId), static_cast<uint64_t>(view.get<component::ID>(entity).id))
			parentId = core::UUID{0};
		}
	}
	breakHierarchyCycles(byUuid);
	for (const auto view = m_registry.view<component::Hierarchy, component::ID>(); const auto entity: view) {
		if (const auto parentId = view.get<component::Hierarchy>(entity).parentId; parentId != core::UUID{0})
			m_registry.get<component::Hierarchy>(byUuid.at(parentId))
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
			current = m_registry.get<component::Hierarchy>(iByUuid.at(current)).parentId;
		}
		if (current != core::UUID{0} && marks.at(current) == Mark::InProgress) {
			const core::UUID cutAt = path.back();
			OWL_CORE_WARN("Scene: Hierarchy cycle through entity {} broken, entity moved to the root.",
						  static_cast<uint64_t>(cutAt))
			m_registry.get<component::Hierarchy>(iByUuid.at(cutAt)).parentId = core::UUID{0};
		}
		for (const auto uuid: path) marks.at(uuid) = Mark::Done;
	}
}

}// namespace owl::scene
