/**
 * @file EngineSystems.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "EngineSystems.h"

#include "../SceneAudio.h"
#include "renderer/Renderer.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "input/Input.h"
#include "math/box.h"
#include "math/linAlgebra.h"
#include "math/matrixCreation.h"
#include "physics/PhysicCommand.h"
#include "renderer/Camera3DController.h"
#include "renderer/Renderer2D.h"
#include "scene/Entity.h"
#include "scene/PhysicsSteps.h"
#include "scene/PlayerLookup.h"
#include "scene/Scene.h"
#include "scene/SequencePlayback.h"
#include "scene/component/components.h"
#include "scene/nav/NavWorld.h"
#include "script/ScriptInstance.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace owl::scene::systems {

namespace {

auto getColliderBox(const Entity& iEntity, const math::Transform& iWorldTransform) -> math::box2f {
	auto halfDiag = math::vec2f{iWorldTransform.scale().x() * 0.5f, iWorldTransform.scale().y() * 0.5f};
	if (iEntity.hasComponent<component::PhysicBody>()) {
		auto& [body] = iEntity.getComponent<component::PhysicBody>();
		halfDiag.x() *= body.colliderSize.x();
		halfDiag.y() *= body.colliderSize.y();
	}
	const math::vec2f center = {iWorldTransform.translation().x(), iWorldTransform.translation().y()};
	return {center - halfDiag, center + halfDiag};
}

// The body of a 3D player in world space: the box of its controller around the eye, or its scale.
auto getBodyBox(const Entity& iEntity, const math::Transform& iWorldTransform) -> math::box3f {
	if (iEntity.hasComponent<component::FirstPersonController>()) {
		const auto& walker = iEntity.getComponent<component::FirstPersonController>();
		const math::vec3 centre = iWorldTransform.translation() + walker.getBodyOffset();
		return {centre - walker.getHalfExtents(), centre + walker.getHalfExtents()};
	}
	if (iEntity.hasComponent<component::VoxelPlayer>()) {
		const auto& half = iEntity.getComponent<component::VoxelPlayer>().halfExtents;
		return {iWorldTransform.translation() - half, iWorldTransform.translation() + half};
	}
	const math::vec3 half = iWorldTransform.scale() * 0.5f;
	return {iWorldTransform.translation() - half, iWorldTransform.translation() + half};
}

auto isWalker(const Entity& iEntity) -> bool {
	return iEntity.hasComponent<component::FirstPersonController>() || iEntity.hasComponent<component::VoxelPlayer>();
}

// Whether the player reaches the trigger: aimed at (first-person interaction), its sensor, body box in 3D, else 2D box.
auto isTouching(Scene& ioScene, const Entity& iEntity, const Entity& iPlayer, const SceneTrigger::TriggerType iType)
		-> bool {
	if (iType == SceneTrigger::TriggerType::Interaction && iPlayer.hasComponent<component::FirstPersonController>())
		return iPlayer.getComponent<component::FirstPersonController>().m_target == iEntity.getUUID();
	if (physics::PhysicCommand::hasTriggerSensor(ioScene, iEntity))
		return physics::PhysicCommand::isTouching(ioScene, iEntity, iPlayer);
	if (isWalker(iPlayer))
		return getBodyBox(iEntity, ioScene.getWorldTransform(iEntity))
				.intersect(getBodyBox(iPlayer, ioScene.getWorldTransform(iPlayer)));
	return getColliderBox(iEntity, ioScene.getWorldTransform(iEntity))
			.intersect(getColliderBox(iPlayer, ioScene.getWorldTransform(iPlayer)));
}

void updateAnimatedSprite(component::AnimatedSpriteRenderer& ioAnim, const core::Timestep& iTimeStep) {
	if (!ioAnim.m_playing || ioAnim.columns == 0 || ioAnim.rows == 0 || ioAnim.frameDuration <= 0.0f)
		return;
	const uint32_t totalFrames = ioAnim.lastFrame >= ioAnim.firstFrame ? ioAnim.lastFrame - ioAnim.firstFrame + 1 : 1;
	float deltaSeconds = iTimeStep.getSeconds();
	if (!ioAnim.speedCurve.empty()) {
		const float progress = totalFrames > 1 ? static_cast<float>(ioAnim.m_currentFrame - ioAnim.firstFrame) /
														 static_cast<float>(totalFrames - 1)
											   : 0.f;
		deltaSeconds *= ioAnim.speedCurve.evaluate(progress);
	}
	ioAnim.m_elapsedTime += deltaSeconds;
	if (ioAnim.m_elapsedTime < ioAnim.frameDuration)
		return;
	const auto framesToAdvance = static_cast<uint32_t>(ioAnim.m_elapsedTime / ioAnim.frameDuration);
	ioAnim.m_elapsedTime -= static_cast<float>(framesToAdvance) * ioAnim.frameDuration;
	if (ioAnim.loop) {
		ioAnim.m_currentFrame =
				ioAnim.firstFrame + (ioAnim.m_currentFrame - ioAnim.firstFrame + framesToAdvance) % totalFrames;
		return;
	}
	const uint32_t newFrame = ioAnim.m_currentFrame + framesToAdvance;
	ioAnim.m_currentFrame = std::min(newFrame, ioAnim.lastFrame);
	if (ioAnim.m_currentFrame >= ioAnim.lastFrame)
		ioAnim.m_playing = false;
}

void updateTrigger(Scene& ioScene, const Entity& iEntity, const Entity& iPlayer, const float iSeconds) {
	auto& trigger = iEntity.getComponent<component::Trigger>().trigger;
	if (!ioScene.isEffectivelyVisible(iEntity, /*iEditorMode=*/false)) {
		// Hidden trigger: cancel any in-progress timer and clear overlap state.
		if (trigger.type == SceneTrigger::TriggerType::Timer)
			trigger.stopTimer();
		if (trigger.wasOverlapping() && iPlayer)
			trigger.onTriggerExit(iPlayer, iEntity);
		trigger.setOverlapping(false);
		return;
	}
	// Timer triggers: update independently of overlap.
	if (trigger.type == SceneTrigger::TriggerType::Timer) {
		trigger.updateTimer(iSeconds, iEntity);
		return;
	}
	if (!iPlayer)
		return;
	const bool overlapping = isTouching(ioScene, iEntity, iPlayer, trigger.type);
	if (overlapping && !trigger.wasOverlapping())
		trigger.onTriggerEnter(iPlayer, iEntity);
	if (overlapping)
		trigger.onTriggered(iPlayer, iEntity);
	if (!overlapping && trigger.wasOverlapping())
		trigger.onTriggerExit(iPlayer, iEntity);
	trigger.setOverlapping(overlapping);
}

}// namespace

void registerEngineSystems(SystemSchedule& ioSchedule) {
	const auto add = [&ioSchedule](const char* iName, const SystemPhase iPhase, SystemFunction&& iUpdate,
								   SystemFunction&& iTick = nullptr, const bool iPerSubspace = false) -> void {
		std::ignore = ioSchedule.add({.name = iName,
									  .phase = iPhase,
									  .update = std::move(iUpdate),
									  .tick = std::move(iTick),
									  .perSubspace = iPerSubspace});
	};
	add("owl.physics_poses", SystemPhase::Scripts, &restorePhysicsPoses);
	add("owl.orbit_poses", SystemPhase::Scripts, &restoreOrbitPoses);
	add("owl.simulation_lod", SystemPhase::Scripts, nullptr, &tickSimulationLod);
	add("owl.scripts", SystemPhase::Scripts, &updateScripts, &tickScripts, true);
	add("owl.scripts_slow", SystemPhase::Scripts, &updateSlowScripts);
	add("owl.behaviour_trees", SystemPhase::Scripts, nullptr, &tickBehaviourTrees);
	add("owl.orbits", SystemPhase::PrePhysics, nullptr, &tickOrbits, true);
	add("owl.oscillators", SystemPhase::PrePhysics, &updateOscillators, &tickOscillators);
	add("owl.patrols", SystemPhase::PrePhysics, &updatePatrols);
	add("owl.spline_followers", SystemPhase::PrePhysics, &updateSplineFollowers);
	add("owl.walk_agents", SystemPhase::PrePhysics, &updateWalkAgents);
	add("owl.nav_agents", SystemPhase::PrePhysics, nullptr, &tickNavAgents);
	add("owl.steering", SystemPhase::PrePhysics, nullptr, &tickSteeringAgents);
	add("owl.fly_cameras", SystemPhase::PrePhysics, &updateFlyCameras);
	add("owl.ships", SystemPhase::PrePhysics, &updateShips);
	add("owl.voxel_players", SystemPhase::PrePhysics, &updateVoxelPlayers);
	add("owl.first_person", SystemPhase::PrePhysics, &updateFirstPersonControllers);
	add("owl.raycast_walls", SystemPhase::PrePhysics, [](Scene& ioScene, const SystemContext& iContext) -> void {
		updateRaycastDynamicWalls(ioScene, iContext.timeStep.getSeconds());
	});
	add("owl.player_input", SystemPhase::PrePhysics, nullptr, &updatePlayerInput);
	add("owl.physics", SystemPhase::Physics, &updatePhysics, &tickPhysics, true);
	add("owl.physics_steps", SystemPhase::Physics, nullptr, [](Scene& ioScene, const SystemContext& iContext) -> void {
		PhysicsSteps::run(ioScene, static_cast<double>(iContext.timeStep.getSeconds()));
	});
	add("owl.orbit_blend", SystemPhase::PostPhysics, &blendOrbitPoses);
	add("owl.drift", SystemPhase::PostPhysics, &updateDrifts);
	add("owl.follow_target", SystemPhase::PostPhysics, &updateFollowTargets);
	add("owl.sequences", SystemPhase::PostPhysics, [](Scene& ioScene, const SystemContext& iContext) -> void {
		updateSequencePlayers(ioScene, iContext.timeStep.getSeconds());
	});
	add("owl.animation", SystemPhase::PostPhysics, [](Scene& ioScene, const SystemContext& iContext) -> void {
		ioScene.updateAnimators(iContext.timeStep.getSeconds(), false);
	});
	add("owl.sockets", SystemPhase::PostPhysics,
		[](Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) -> void {
			ioScene.updateSocketAttachments();
		});
	add("owl.day_night", SystemPhase::PostPhysics, &updateDayNightCycles);
	add("owl.light_flicker", SystemPhase::PostPhysics, &updateLightFlickers);
	add("owl.entity_links", SystemPhase::PostPhysics, &updateEntityLinks);
	add("owl.triggers", SystemPhase::PostPhysics, &updateTriggers);
	add("owl.floating_origin", SystemPhase::PostPhysics, &updateFloatingOrigin);
	add("owl.world_streaming", SystemPhase::PostPhysics, &updateWorldStreaming);
	add("owl.scripts_late", SystemPhase::PostPhysics, &lateUpdateScripts);
	add("owl.sky_blend", SystemPhase::Late, &updateSkyBlend);
	add("owl.particles", SystemPhase::Late, &updateParticles);
	add("owl.navigation", SystemPhase::Late, &updateNavigation);
	add("owl.sound", SystemPhase::Late, &updateSound);
	add("owl.subtitles", SystemPhase::Late, [](Scene& ioScene, const SystemContext& iContext) -> void {
		updateSubtitles(ioScene, iContext.timeStep.getSeconds());
	});
	add("owl.sprite_animation", SystemPhase::Late, &updateAnimatedSprites);
	add("owl.game_over", SystemPhase::Ended, &renderGameOver);
}

auto getWorldPosition(const Scene& iScene, const Entity& iEntity) -> math::vec3 {
	const math::mat4 world = iScene.getWorldTransform(iEntity)();
	return {world(0, 3), world(1, 3), world(2, 3)};
}

void setWorldPosition(const Scene& iScene, const Entity& iEntity, const math::vec3& iPosition) {
	math::mat4 parent = math::identity<float, 4>();
	if (const auto parentId = iEntity.getComponent<component::Hierarchy>().parentId; parentId != core::UUID{0}) {
		if (const auto entity = iScene.findEntityByUUID(parentId); entity)
			parent = iScene.getWorldTransform(entity)();
	}
	const math::vec4 local = math::inverse(parent) * math::vec4{iPosition.x(), iPosition.y(), iPosition.z(), 1.f};
	iEntity.getComponent<component::Transform>().transform.translation() = {local.x(), local.y(), local.z()};
}

void restorePhysicsPoses(Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) {
	if (physics::PhysicCommand::getInterpolationAlpha(ioScene) < 1.f)
		physics::PhysicCommand::syncSimulatedTransforms(ioScene);
}

void updateScripts(Scene& ioScene, const SystemContext& iContext) {
	OWL_PROFILE_FUNCTION()

	for (const auto* script: {&std::as_const(ioScene).getSceneScript(), &ioScene.getHudScript()})
		if (script->instance && script->instance->isValid())
			script->instance->onUpdate(iContext.timeStep.getSeconds());
	for (const auto& script: ioScene.getModScripts())
		if (script.instance && script.instance->isValid())
			script.instance->onUpdate(iContext.timeStep.getSeconds());
	ioScene.view<component::NativeScript>().each(
			[&ioScene, &iContext](const entt::entity iEntity, component::NativeScript& ioNsc) -> void {
				if (!ioScene.isEffectivelyVisible(Entity{iEntity, &ioScene}, /*iEditorMode=*/false))
					return;
				if (!ioNsc.instance) {
					ioNsc.instance = ioNsc.instantiateScript();
					ioNsc.instance->entity = Entity{iEntity, &ioScene};
					ioNsc.instance->onCreate();
				}
				ioNsc.instance->onUpdate(iContext.timeStep);
			});
	for (const auto view = ioScene.view<component::LuaScript>(); const auto entity: view) {
		if (isSimulationDemoted(ioScene, entity) ||
			!ioScene.isEffectivelyVisible(Entity{entity, &ioScene}, /*iEditorMode=*/false))
			continue;
		if (const auto& luaScript = view.get<component::LuaScript>(entity);
			luaScript.instance && luaScript.instance->isValid())
			luaScript.instance->onUpdate(iContext.timeStep.getSeconds());
	}
}

void lateUpdateScripts(Scene& ioScene, const SystemContext& iContext) {
	OWL_PROFILE_FUNCTION()

	const float seconds = iContext.timeStep.getSeconds();
	for (const auto* script: {&std::as_const(ioScene).getSceneScript(), &ioScene.getHudScript()})
		if (script->instance && script->instance->isValid())
			script->instance->onLateUpdate(seconds);
	for (const auto& script: ioScene.getModScripts())
		if (script.instance && script.instance->isValid())
			script.instance->onLateUpdate(seconds);
	for (const auto view = ioScene.view<component::LuaScript>(); const auto entity: view) {
		if (isSimulationDemoted(ioScene, entity) ||
			!ioScene.isEffectivelyVisible(Entity{entity, &ioScene}, /*iEditorMode=*/false))
			continue;
		if (const auto& luaScript = view.get<component::LuaScript>(entity);
			luaScript.instance && luaScript.instance->isValid())
			luaScript.instance->onLateUpdate(seconds);
	}
}

void updateSlowScripts(Scene& ioScene, const SystemContext& iContext) {
	OWL_PROFILE_FUNCTION()

	const float seconds = iContext.timeStep.getSeconds();
	for (const auto* script: {&std::as_const(ioScene).getSceneScript(), &ioScene.getHudScript()})
		if (script->instance && script->instance->isValid())
			script->instance->onSlowUpdate(seconds);
	for (const auto& script: ioScene.getModScripts())
		if (script.instance && script.instance->isValid())
			script.instance->onSlowUpdate(seconds);
	for (const auto view = ioScene.view<component::LuaScript>(); const auto entity: view) {
		const auto& luaScript = view.get<component::LuaScript>(entity);
		if (!luaScript.instance || !luaScript.instance->isValid() || !luaScript.instance->hasSlowUpdate())
			continue;
		if (isSimulationDemoted(ioScene, entity) ||
			!ioScene.isEffectivelyVisible(Entity{entity, &ioScene}, /*iEditorMode=*/false))
			continue;
		luaScript.instance->onSlowUpdate(seconds);
	}
}

void tickScripts(Scene& ioScene, const SystemContext& iContext) {
	OWL_PROFILE_FUNCTION()

	const uint32_t subspace = iContext.subspace;
	const bool split = ioScene.usesSubspaces();
	const auto inSubspace = [&](const entt::entity iEntity) -> bool {
		return !split || ioScene.getSubspaceOf(Entity{iEntity, &ioScene}) == subspace;
	};
	if (subspace == 0) {
		for (const auto* script: {&std::as_const(ioScene).getSceneScript(), &ioScene.getHudScript()})
			if (script->instance && script->instance->isValid())
				script->instance->onTick(iContext.timeStep.getSeconds());
		for (const auto& script: ioScene.getModScripts())
			if (script.instance && script.instance->isValid())
				script.instance->onTick(iContext.timeStep.getSeconds());
	}
	for (const auto view = ioScene.view<component::NativeScript>(); const auto entity: view) {
		if (const auto& nsc = view.get<component::NativeScript>(entity);
			nsc.instance != nullptr && inSubspace(entity) &&
			ioScene.isEffectivelyVisible(Entity{entity, &ioScene}, /*iEditorMode=*/false))
			nsc.instance->onTick(iContext.timeStep);
	}
	for (const auto view = ioScene.view<component::LuaScript>(); const auto entity: view) {
		if (!inSubspace(entity) || isSimulationDemoted(ioScene, entity) ||
			!ioScene.isEffectivelyVisible(Entity{entity, &ioScene}, /*iEditorMode=*/false))
			continue;
		if (const auto& luaScript = view.get<component::LuaScript>(entity);
			luaScript.instance && luaScript.instance->isValid())
			luaScript.instance->onTick(iContext.timeStep.getSeconds());
	}
}

void updateNavigation(Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) {
	ioScene.getNavigation().update(ioScene);
}

void updateFlyCameras(Scene& ioScene, const SystemContext& iContext) {
	const auto* engine = ioScene.getEngineContext();
	if (engine == nullptr)
		return;
	for (const auto view = ioScene.view<component::Transform, component::FlyCamera>(); const auto entity: view) {
		auto [transform, fly] = view.get<component::Transform, component::FlyCamera>(entity);
		renderer::Camera3DController controller;
		controller.setMoveSpeed(fly.moveSpeed);
		controller.setLookSpeed(fly.lookSpeed);
		controller.setPosition(transform.transform.translation());
		controller.setEulerRotation(transform.transform.rotation());
		controller.onUpdate(iContext.timeStep, engine->getInput());
		transform.transform.translation() = controller.getPosition();
		transform.transform.rotation() = controller.getEulerRotation();
	}
}

void updatePlayerInput(Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) {
	if (const Entity player = ioScene.getPrimaryPlayer()) {
		auto& [primary, iplayer] = player.getComponent<component::Player>();
		iplayer.parseInputs(player, ioScene.getActions());
	}
}

void tickPhysics(Scene& ioScene, const SystemContext& iContext) {
	if (!physics::PhysicCommand::isInitialized(ioScene))
		return;
	if (iContext.subspace != 0) {
		physics::PhysicCommand::stepSubspace(ioScene, iContext.subspace);
		ioScene.dispatchCollisionEvents();
		return;
	}
	physics::PhysicCommand::step(ioScene);
	if (iContext.tickIndex + 1 == iContext.tickCount)
		physics::PhysicCommand::writeFrameTransforms(ioScene);
	else
		physics::PhysicCommand::syncSimulatedTransforms(ioScene);
	ioScene.dispatchCollisionEvents();
}

void updatePhysics(Scene& ioScene, const SystemContext& iContext) {
	if (iContext.tickCount == 0 && physics::PhysicCommand::isInitialized(ioScene))
		physics::PhysicCommand::writeFrameTransforms(ioScene);
}

void updateTriggers(Scene& ioScene, const SystemContext& iContext) {
	OWL_PROFILE_FUNCTION()

	const Entity player = findPlayerEntity(ioScene);
	const float seconds = iContext.timeStep.getSeconds();
	for (const auto view = ioScene.view<component::Trigger>(); const auto entity: view)
		updateTrigger(ioScene, Entity{entity, &ioScene}, player, seconds);
}

void updateSound(Scene& ioScene, const SystemContext& iContext) {
	updateSceneAudio(ioScene, iContext.timeStep.getSeconds());
}

void updateAnimatedSprites(Scene& ioScene, const SystemContext& iContext) {
	for (const auto view = ioScene.view<component::AnimatedSpriteRenderer>(); const auto entity: view)
		updateAnimatedSprite(view.get<component::AnimatedSpriteRenderer>(entity), iContext.timeStep);
}

void renderGameOver(Scene& ioScene, const SystemContext& iContext) {
	auto* engineRenderer = ioScene.getRenderer();
	if (engineRenderer == nullptr)
		return;
	if (!iContext.render || !app::Application::instanced())
		return;
	const auto& outcome = ioScene.getPlayOutcome();
	if (!outcome.has_value() || outcome->message.empty())
		return;
	const Entity cameraEntity = ioScene.getPrimaryCamera();
	if (!cameraEntity)
		return;
	auto& camera = cameraEntity.getComponent<component::Camera>().camera;
	const math::Transform camTransform = ioScene.getWorldTransform(cameraEntity);
	math::Transform textTransform = camTransform;
	textTransform.translation().z() = 0;
	camera.setTransform(camTransform());

	engineRenderer->get2D().resetStats();

	engineRenderer->get2D().beginScene(camera);

	engineRenderer->get2D().drawString({.transform = textTransform,
										.text = outcome->message,
										.font = app::Application::get().getFontLibrary().getDefaultFont(),
										.color = {1, 1, 1, 1},
										.entityId = 0});

	engineRenderer->get2D().endScene();
}

}// namespace owl::scene::systems
