/**
 * @file LuaBindingGroups.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "LuaBindings.h"

#include <vector>

namespace owl::script {

/**
 * @brief
 *  Append the bindings of the transform and physics tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendPhysicsBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the input tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendInputBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the sound tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendSoundBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the math and table tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendMathBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the scene, engine, mods, time and log tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendSceneBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the entity tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendEntityBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the ui tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendUiBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the game state, save, locale and settings tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendGameStateBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the store table (game store: achievements, stats, cloud, presence, overlay) to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendStoreBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the events table (messages between scripts) to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendEventBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the jobs table (Lua modules run on worker threads) to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendJobBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the edit table (edit history, snapping, mesh picking) to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendEditBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the trigger, door, pushwall, isometric, tilemap and voxel tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendWorldBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the path, walk, nav, steer and behaviour tree tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendNavigationBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the animator, socket, spline and spline follower tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendAnimationBindings(std::vector<LuaBinding>& ioBindings);

/**
 * @brief
 *  Append the bindings of the data table, dialogue and sequence tables to the registry.
 * @param[in,out] ioBindings The registry being declared.
 */
void appendDataBindings(std::vector<LuaBinding>& ioBindings);

}// namespace owl::script
