/**
 * @file SceneTrigger.cpp
 * @author Silmaen
 * @date 12/30/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "math/elementaryFunctions.h"
#include "scene/SceneTrigger.h"

#include "physics/PhysicCommand.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/UiInputSystem.h"
#include "scene/component/components.h"

#include <cmath>
#include <cstdint>

namespace owl::scene {

namespace {
auto canDispatch(const Entity& iEntity) -> bool {
	return iEntity.hasComponent<component::LuaScript>() && !iEntity.getScene()->isPendingDestruction(iEntity);
}

void dispatchLuaCallback(const Entity& iEntity, const std::string& iFuncName, const uint64_t iArg) {
	if (!canDispatch(iEntity))
		return;
	if (const auto& ls = iEntity.getComponent<component::LuaScript>(); ls.instance && ls.instance->isValid())
		std::ignore = ls.instance->callFunction(iFuncName, iArg);
}

void dispatchLuaCallbackNoArg(const Entity& iEntity, const std::string& iFuncName) {
	if (!canDispatch(iEntity))
		return;
	if (const auto& ls = iEntity.getComponent<component::LuaScript>(); ls.instance && ls.instance->isValid())
		std::ignore = ls.instance->callFunction(iFuncName);
}

}// namespace

SceneTrigger::SceneTrigger() = default;

SceneTrigger::~SceneTrigger() = default;

void SceneTrigger::onTriggered(const Entity& ioPlayer, const Entity& iTriggerEntity) {
	auto* scene = ioPlayer.getScene();
	switch (type) {
		case TriggerType::Victory:
			if (m_triggered)
				return;
			m_triggered = true;
			if (!levelName.empty()) {
				// Load custom victory scene.
				scene->teleportRequest = {.pending = true, .levelName = levelName, .targetName = {}};
			} else {
				scene->endPlay({.name = "victory", .message = "Victory!"});
			}
			break;
		case TriggerType::Death:
			if (m_triggered)
				return;
			m_triggered = true;
			if (!levelName.empty()) {
				// Load custom game over scene.
				scene->teleportRequest = {.pending = true, .levelName = levelName, .targetName = {}};
			} else {
				scene->endPlay({.name = "death", .message = "You loose!"});
			}
			break;
		case TriggerType::Target:
			// Passive marker, no action on collisions
		case TriggerType::Timer:
			// Target: passive marker. Timer: handled by updateTimer(), not overlap.
			break;
		case TriggerType::Interaction:
			{
				if (scene->getActions().isJustPressed("interact") &&
					!UiInputSystem::isWorldInteractionBlocked(*scene)) {
					const auto& func = callbackName.empty() ? std::string("on_interact") : callbackName;

					dispatchLuaCallbackNoArg(iTriggerEntity, func);
				}
			}
			break;
		case TriggerType::LuaCallback:
			{
				const auto& func = callbackName.empty() ? std::string("on_triggered") : callbackName;

				dispatchLuaCallback(iTriggerEntity, func, ioPlayer.getUUID());
			}
			break;
		case TriggerType::Teleport:
			{
				const auto triggerRotation =
						iTriggerEntity.getComponent<component::Transform>().transform.rotation().z();
				const auto playerVelocity = physics::PhysicCommand::getVelocity(ioPlayer);
				const auto playerRotation = ioPlayer.getComponent<component::Transform>().transform.rotation().z();
				if (levelName.empty()) {
					// Same-level teleport: find target entity by name.
					for (const auto view = scene->view<component::Tag, component::Transform>(); const auto ent: view) {
						if (view.get<component::Tag>(ent).tag == targetName) {
							const auto& targetTransform = view.get<component::Transform>(ent).transform;
							const float targetRotation = targetTransform.rotation().z();
							const float delta = targetRotation - triggerRotation;
							// Rotate velocity by delta angle.
							const float cosD = math::cos(delta);
							const float sinD = math::sin(delta);
							const math::vec2f rotatedVelocity = {playerVelocity.x() * cosD - playerVelocity.y() * sinD,
																 playerVelocity.x() * sinD + playerVelocity.y() * cosD};

							// Teleport player: keep player's own rotation, only move position.
							physics::PhysicCommand::setTransform(
									ioPlayer, {targetTransform.translation().x(), targetTransform.translation().y()},
									playerRotation);

							physics::PhysicCommand::setVelocity(ioPlayer, rotatedVelocity);
							// Also update the transform component so rendering is in sync.
							auto& playerTransform = ioPlayer.getComponent<component::Transform>().transform;
							playerTransform.translation().x() = targetTransform.translation().x();
							playerTransform.translation().y() = targetTransform.translation().y();
							break;
						}
					}
				} else {
					// Cross-level teleport: set pending request.
					const float delta = -triggerRotation;// Target rotation unknown until new scene loads.
					const float cosD = math::cos(delta);
					const float sinD = math::sin(delta);
					scene->teleportRequest = {
							.pending = true,
							.levelName = levelName,
							.targetName = targetName,
							.initialVelocity = {playerVelocity.x() * cosD - playerVelocity.y() * sinD,
												playerVelocity.x() * sinD + playerVelocity.y() * cosD},
							.rotationDelta = 0.f};
				}
			}
			break;
	}
}

void SceneTrigger::onTriggerEnter(const Entity& ioPlayer, const Entity& iTriggerEntity) {
	dispatchLuaCallback(iTriggerEntity, "on_trigger_enter", ioPlayer.getUUID());
	// Also notify the player script.
	dispatchLuaCallback(ioPlayer, "on_trigger_enter", iTriggerEntity.getUUID());
}

void SceneTrigger::onTriggerExit(const Entity& ioPlayer, const Entity& iTriggerEntity) {
	dispatchLuaCallback(iTriggerEntity, "on_trigger_exit", ioPlayer.getUUID());
	dispatchLuaCallback(ioPlayer, "on_trigger_exit", iTriggerEntity.getUUID());
}

void SceneTrigger::updateTimer(const float iDeltaTime, const Entity& iTriggerEntity) {
	if (!m_timerRunning)
		return;
	m_timerElapsed += iDeltaTime;
	if (m_timerElapsed >= timerDuration) {
		const auto& func = callbackName.empty() ? std::string("on_timer") : callbackName;
		dispatchLuaCallbackNoArg(iTriggerEntity, func);
		if (timerRepeating)
			m_timerElapsed -= timerDuration;
		else
			m_timerRunning = false;
	}
}

void SceneTrigger::startTimer() {
	m_timerRunning = true;
	m_timerElapsed = 0.0f;
}

void SceneTrigger::stopTimer() { m_timerRunning = false; }

void SceneTrigger::resetTimer() { m_timerElapsed = 0.0f; }

}// namespace owl::scene
