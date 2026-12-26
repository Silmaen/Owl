/**
 * @file BuiltinCommands.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

namespace owl::nest::commands {

class CommandRegistry;

/**
 * @brief
 *  Register the `entity.*` and `nav.*` commands.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerEntityCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the `prefab.*` commands and `entity.set_layer`.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerPrefabCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the commands that act on a group of entities: `entity.delete_many`, `entity.reparent_many`,
 *  `entity.copy` and `entity.paste`.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerGroupCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the `component.*` commands and `material.assign`.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerComponentCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the commands that create a typed entity (mesh, lights, particles, planet, audio zones) and the probe and particle previews.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerCreationCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the `scene.*` settings commands, `sound.set_live_bus` and `hud.extract_canvas`.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerSceneCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the asset creation commands (`material.create`, `sound.create`), `scene.save`, `project.add_render_layer` and `edit.undo` / `edit.redo`.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerProjectCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the Lua script commands (`script.create`, `script.set_text`, `script.edit`): the gestures of the code
 *  editor.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerLuaScriptCommands(CommandRegistry& ioRegistry);

/**
 * @brief
 *  Register the action map commands (`actions.set`, `actions.remove`): the gestures of the action map editor.
 * @param[in,out] ioRegistry The registry that receives them.
 */
void registerActionMapCommands(CommandRegistry& ioRegistry);

}// namespace owl::nest::commands
