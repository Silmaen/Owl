/**
 * @file HudKit.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>

#include <input/ActionFrame.h>
#include <input/ActionMap.h>
#include <input/InputFrame.h>
#include <input/KeyCodes.h>

#include <math/vectors.h>

#include <cstdint>

namespace owl::test::hud {

/// Viewport, in pixels, of the HUD input helpers.
inline constexpr math::vec2ui g_hudTestViewport{800u, 600u};

/**
 * @brief
 *  Add a canvas to a scene.
 * @param[in,out] ioScene Scene receiving the canvas.
 * @param[in] iMode Scale mode of the canvas.
 * @param[in] iSortOrder Draw order of the canvas.
 * @return The canvas entity.
 */
inline auto
makeCanvas(scene::Scene& ioScene,
		   const scene::component::Canvas::ScaleMode iMode = scene::component::Canvas::ScaleMode::ConstantPixels,
		   const int32_t iSortOrder = 0) -> scene::Entity {
	auto canvas = ioScene.createEntity("Canvas");
	auto& data = canvas.addComponent<scene::component::Canvas>();
	data.scaleMode = iMode;
	data.sortOrder = iSortOrder;
	return canvas;
}

/**
 * @brief
 *  Press and release the pointer at a point of the HUD viewport, over three frames.
 * @param[in,out] ioScene Scene holding the HUD.
 * @param[in] iPoint Pointer position in pixels.
 */
inline void click(scene::Scene& ioScene, const math::vec2& iPoint) {
	scene::UiInputSystem::update(&ioScene, g_hudTestViewport, iPoint, false);
	scene::UiInputSystem::update(&ioScene, g_hudTestViewport, iPoint, true);
	scene::UiInputSystem::update(&ioScene, g_hudTestViewport, iPoint, false);
}

/**
 * @brief
 *  Build the action frame of one key sampled as pressed.
 * @param[in] iKey Key pressed in the current frame.
 * @param[in] iHeldBefore Whether the key was already down in the previous frame.
 * @return The action frame.
 */
inline auto keyFrame(const input::KeyCode iKey, const bool iHeldBefore = false) -> input::ActionFrame {
	input::InputFrame frame;
	frame.current.setKey(iKey, true);
	frame.previous.setKey(iKey, iHeldBefore);
	input::ActionFrame actions;
	actions.update(input::ActionMap::getDefault(), frame);
	return actions;
}

/**
 * @brief
 *  Press a key for one frame, then release it on the next.
 * @param[in,out] ioScene Scene holding the HUD.
 * @param[in] iKey Key to press.
 */
inline void tap(scene::Scene& ioScene, const input::KeyCode iKey) {
	scene::UiInputSystem::navigate(ioScene, g_hudTestViewport, keyFrame(iKey));
	scene::UiInputSystem::navigate(ioScene, g_hudTestViewport, input::ActionFrame{});
}

}// namespace owl::test::hud
