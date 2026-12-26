/**
 * @file VoxelPlayerSystem.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "EngineSystems.h"
#include "math/elementaryFunctions.h"

#include "data/voxel/VoxelCollision.h"
#include "data/voxel/VoxelRaycast.h"
#include "input/ActionFrame.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/UiInputSystem.h"
#include "scene/component/components.h"
#include "script/CallValue.h"
#include "script/ScriptInstance.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>

namespace owl::scene::systems {

namespace {

// Longest player step per frame: a longer fall outruns the voxel collision and goes through the ground.
constexpr float g_maxStep = 0.1f;

void applyPlayerLook(component::VoxelPlayer& ioPlayer, math::Transform& ioTransform, const input::ActionFrame& iActions,
					 const float iDt, const std::optional<math::vec2>& iCapturedCursor) {
	if (iCapturedCursor.has_value()) {
		const math::vec2& mouse = *iCapturedCursor;
		if (ioPlayer.mouseValid) {
			ioPlayer.yaw -= (mouse.x() - ioPlayer.lastMouse.x()) * ioPlayer.mouseSensitivity;
			ioPlayer.pitch -= (mouse.y() - ioPlayer.lastMouse.y()) * ioPlayer.mouseSensitivity;
		}
		ioPlayer.lastMouse = mouse;
		ioPlayer.mouseValid = true;
	} else {
		ioPlayer.mouseValid = false;
	}
	const math::vec2 look = iActions.getVector("look");
	ioPlayer.yaw -= look.x() * ioPlayer.lookSpeed * iDt;
	ioPlayer.pitch -= look.y() * ioPlayer.lookSpeed * iDt;
	ioPlayer.pitch = std::clamp(ioPlayer.pitch, -1.5f, 1.5f);
	ioTransform.rotation() = math::vec3{ioPlayer.pitch, ioPlayer.yaw, 0.f};
}

auto updatePlayerModes(component::VoxelPlayer& ioPlayer, const input::ActionFrame& iActions, const float iDt)
		-> std::string {
	std::string toast;
	ioPlayer.doubleTapTimer = std::max(0.f, ioPlayer.doubleTapTimer - iDt);
	if (iActions.isJustPressed("jump") && ioPlayer.canFly) {
		if (ioPlayer.doubleTapTimer > 0.f) {
			ioPlayer.flyMode = !ioPlayer.flyMode;
			ioPlayer.velocityY = 0.f;
			ioPlayer.doubleTapTimer = 0.f;
			if (!ioPlayer.flyMode)
				ioPlayer.superSpeed = false;
			toast = ioPlayer.flyMode ? "Fly mode ON" : "Fly mode OFF";
		} else {
			ioPlayer.doubleTapTimer = 0.3f;
		}
	}
	if (iActions.isJustPressed("boost") && ioPlayer.flyMode) {
		ioPlayer.superSpeed = !ioPlayer.superSpeed;
		toast = ioPlayer.superSpeed ? "Super speed ON" : "Super speed OFF";
	}
	return toast;
}

auto cellOverlapsBox(const math::vec3i& iCell, const math::vec3& iCenter, const math::vec3& iHalf) -> bool {
	const auto cx = static_cast<float>(iCell.x());
	const auto cy = static_cast<float>(iCell.y());
	const auto cz = static_cast<float>(iCell.z());
	return iCenter.x() + iHalf.x() > cx && iCenter.x() - iHalf.x() < cx + 1.f && iCenter.y() + iHalf.y() > cy &&
		   iCenter.y() - iHalf.y() < cy + 1.f && iCenter.z() + iHalf.z() > cz && iCenter.z() - iHalf.z() < cz + 1.f;
}

void applyPlayerMovement(component::VoxelPlayer& ioPlayer, math::Transform& ioTransform,
						 const input::ActionFrame& iActions, const float iDt,
						 const data::voxel::SolidPredicate& iIsSolid) {
	const float sy = math::sin(ioPlayer.yaw);
	const float cy = math::cos(ioPlayer.yaw);
	const math::vec2 steer = iActions.getVector("move");
	const math::vec3 move = math::vec3{-sy, 0.f, -cy} * -steer.y() + math::vec3{cy, 0.f, -sy} * steer.x();
	const float horizLen = std::sqrt(move.x() * move.x() + move.z() * move.z());
	const bool space = iActions.isHeld("jump");
	math::vec3 velocity{0.f, 0.f, 0.f};
	if (ioPlayer.flyMode) {
		const float speed = ioPlayer.flySpeed * (ioPlayer.superSpeed ? ioPlayer.superSpeedMultiplier : 1.f);
		if (horizLen > 0.f) {
			velocity.x() = move.x() / horizLen * speed * std::min(horizLen, 1.f);
			velocity.z() = move.z() / horizLen * speed * std::min(horizLen, 1.f);
		}
		if (space)
			velocity.y() += speed;
		if (iActions.isHeld("descend"))
			velocity.y() -= speed;
		ioPlayer.velocityY = 0.f;
		ioPlayer.grounded = false;
	} else {
		const float speed = iActions.isHeld("sprint") ? ioPlayer.runSpeed : ioPlayer.walkSpeed;
		if (horizLen > 0.f) {
			velocity.x() = move.x() / horizLen * speed * std::min(horizLen, 1.f);
			velocity.z() = move.z() / horizLen * speed * std::min(horizLen, 1.f);
		}
		if (ioPlayer.grounded && space)
			ioPlayer.velocityY = ioPlayer.jumpSpeed;
		// The mean speed of the frame: the height of a jump does not depend on the frame rate.
		const float startVelocityY = ioPlayer.velocityY;
		ioPlayer.velocityY -= ioPlayer.gravity * iDt;
		velocity.y() = 0.5f * (startVelocityY + ioPlayer.velocityY);
	}
	const auto result =
			data::voxel::moveAabb(iIsSolid, ioTransform.translation(), ioPlayer.halfExtents, velocity * iDt);
	ioTransform.translation() = result.position;
	if (!ioPlayer.flyMode) {
		if (result.onGround) {
			ioPlayer.velocityY = 0.f;
			ioPlayer.grounded = true;
		} else {
			ioPlayer.grounded = false;
			if (result.hitCeiling)
				ioPlayer.velocityY = 0.f;
		}
	}
}


// A mouse click with a free cursor, on a player asking for the capture, is the click that captures: not an edit.
auto isCapturingClick(const Scene& iScene, const component::VoxelPlayer& iPlayer, const bool iWasCaptured) -> bool {
	if (!iPlayer.captureCursor || iWasCaptured)
		return false;
	const auto& input = iScene.getInputFrame();
	return (input.current.mouseButtons & ~input.previous.mouseButtons).any();
}

void notifyBlockEdit(const Scene& iScene, const Entity& iEntity, const std::string& iFunction,
					 const math::vec3i& iBlock, const data::voxel::BlockId iId) {
	if (!iEntity.hasComponent<component::LuaScript>() || iScene.isPendingDestructionInTree(iEntity))
		return;
	const auto& script = iEntity.getComponent<component::LuaScript>();
	if (!script.instance || !script.instance->isValid() || !script.instance->hasFunction(iFunction))
		return;
	const std::array<script::CallValue, 4> arguments{int64_t{iBlock.x()}, int64_t{iBlock.y()}, int64_t{iBlock.z()},
													 int64_t{iId}};
	std::ignore = script.instance->callFunction(iFunction, arguments);
}

void updatePlayerInteraction(Scene& ioScene, const Entity& iPlayerEntity, component::VoxelPlayer& ioPlayer,
							 const math::vec3& iEye, const bool iEditsAllowed) {
	const float cp = math::cos(ioPlayer.pitch);
	const math::vec3 forward{-cp * math::sin(ioPlayer.yaw), math::sin(ioPlayer.pitch), -cp * math::cos(ioPlayer.yaw)};
	const auto worlds = ioScene.view<component::VoxelWorld>();
	const auto targetable = [&](const int32_t iX, const int32_t iY, const int32_t iZ) -> bool {
		const math::vec3i block{iX, iY, iZ};
		return std::ranges::any_of(worlds, [&](const auto entity) -> bool {
			return !worlds.get<component::VoxelWorld>(entity).registry.isAir(
					worlds.get<component::VoxelWorld>(entity).world.getBlock(block));
		});
	};
	const auto hit = data::voxel::raycastVoxel(targetable, iEye, forward, ioPlayer.reach);
	ioPlayer.hasTarget = hit.has_value();
	if (hit) {
		ioPlayer.targetBlock = hit->block;
		ioPlayer.targetNormal = hit->normal;
		ioScene.setEditorVoxelHighlight(true, hit->block, hit->normal);
	}

	const auto& actions = ioScene.getActions();
	const bool breakEdge = iEditsAllowed && actions.isJustPressed("primary");
	const bool placeEdge = iEditsAllowed && actions.isJustPressed("secondary");
	if (!hit || !(breakEdge || placeEdge))
		return;

	for (const auto entity: worlds) {
		auto& vw = worlds.get<component::VoxelWorld>(entity);
		const auto aimed = vw.world.getBlock(hit->block);
		if (vw.registry.isAir(aimed))
			continue;
		const math::vec3i target{hit->block.x() + hit->normal.x(), hit->block.y() + hit->normal.y(),
								 hit->block.z() + hit->normal.z()};
		const bool placeable =
				vw.registry.isAir(vw.world.getBlock(target)) && !cellOverlapsBox(target, iEye, ioPlayer.halfExtents);
		const Entity worldEntity{entity, &ioScene};
		const auto notify = [&](const std::string& iFunction, const math::vec3i& iBlock,
								const data::voxel::BlockId iId) -> void {
			notifyBlockEdit(ioScene, iPlayerEntity, iFunction, iBlock, iId);
			if (worldEntity != iPlayerEntity)
				notifyBlockEdit(ioScene, worldEntity, iFunction, iBlock, iId);
		};
		if (breakEdge && vw.registry.isBreakable(aimed) && vw.editBlock(hit->block, data::voxel::g_AirBlock))
			notify("on_block_broken", hit->block, aimed);
		else if (placeEdge && placeable && ioPlayer.placeBlock != data::voxel::g_AirBlock &&
				 vw.editBlock(target, ioPlayer.placeBlock))
			notify("on_block_placed", target, ioPlayer.placeBlock);
		break;
	}
}

}// namespace

void updateVoxelPlayers(Scene& ioScene, const SystemContext& iContext) {
	OWL_PROFILE_FUNCTION()

	const float dt = std::min(iContext.timeStep.getSeconds(), g_maxStep);
	if (dt <= 0.f)
		return;
	ioScene.setEditorVoxelHighlight(false);
	ioScene.setShowCrosshair(false);
	const auto players = ioScene.view<component::Transform, component::VoxelPlayer>();
	if (players.begin() == players.end())
		return;
	// A voxel player is active this frame: show the aiming crosshair whether or not the cursor is captured.
	ioScene.setShowCrosshair(true);

	const auto isSolid = [&ioScene](const int32_t iBx, const int32_t iBy, const int32_t iBz) -> bool {
		const math::vec3i block{iBx, iBy, iBz};
		const auto view = ioScene.view<component::VoxelWorld>();
		return std::ranges::any_of(view, [&](const auto entity) -> bool {
			const auto& vw = view.get<component::VoxelWorld>(entity);
			const auto id = vw.world.getBlock(block);
			return id != data::voxel::g_AirBlock && vw.registry.get(id).solid;
		});
	};
	const auto hasChunk = [&ioScene](const math::vec3& iPos) -> bool {
		const math::vec3i block{static_cast<int32_t>(std::floor(iPos.x())), static_cast<int32_t>(std::floor(iPos.y())),
								static_cast<int32_t>(std::floor(iPos.z()))};
		const math::vec3i coord = data::voxel::worldToChunk(block);
		const auto view = ioScene.view<component::VoxelWorld>();
		return std::ranges::any_of(view, [&](const auto entity) -> bool {
			return view.get<component::VoxelWorld>(entity).world.getChunk(coord) != nullptr;
		});
	};

	const auto capturedCursor =
			ioScene.isCursorCaptured() ? std::optional{ioScene.getInputFrame().getCursor()} : std::nullopt;
	for (const auto entity: players) {
		auto [transform, player] = players.get<component::Transform, component::VoxelPlayer>(entity);
		auto& tr = transform.transform;
		if (!player.initialized) {
			player.yaw = tr.rotation().y();
			player.pitch = tr.rotation().x();
			player.initialized = true;
		}
		// A paused scene or a shown window (pause menu, inventory) holds the player still.
		if (ioScene.isPaused() || UiInputSystem::isWorldInteractionBlocked(ioScene)) {
			player.mouseValid = false;
			player.hasTarget = false;
			continue;
		}
		const bool editsAllowed = !isCapturingClick(ioScene, player, player.mouseValid);
		applyPlayerLook(player, tr, ioScene.getActions(), dt, capturedCursor);
		if (const auto toast = updatePlayerModes(player, ioScene.getActions(), dt); !toast.empty())
			ioScene.showToast(toast);
		updatePlayerInteraction(ioScene, Entity{entity, &ioScene}, player, tr.translation(), editsAllowed);

		// Hold still until the player's chunk has streamed in, so it never falls through an ungenerated world.
		if (!hasChunk(tr.translation())) {
			player.velocityY = 0.f;
			continue;
		}
		applyPlayerMovement(player, tr, ioScene.getActions(), dt, isSolid);
	}
}

}// namespace owl::scene::systems
