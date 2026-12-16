/**
 * @file CommandSupport.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../EntitySnapshot.h"
#include "CommandRegistry.h"
#include "ComponentCommands.h"
#include "PrefabCommands.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace owl::nest::commands {

/// A command factory result: the prepared undo command, or why it cannot be built.
using Prepared = expected<PreparedCommand, CommandFailure>;

/**
 * @brief
 *  Build a command failure.
 * @param[in] iError Failure reason.
 * @param[in] iMessage Explanation.
 * @return The failure, ready to be returned.
 */
[[nodiscard]] auto fail(CommandError iError, std::string iMessage) -> unexpected<CommandFailure>;

/**
 * @brief
 *  Find the entity an `Entity` argument designates.
 * @param[in] iScene The scene searched.
 * @param[in] iArgs The command arguments.
 * @param[in] iName Argument name.
 * @return The entity, or the failure (argument missing, no entity matches).
 */
[[nodiscard]] auto entityArg(const scene::Scene& iScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<scene::Entity, CommandFailure>;

/**
 * @brief
 *  Find the entities an argument lists, by UUID or tag, separated by spaces or commas.
 * @param[in] iScene The scene searched.
 * @param[in] iArgs The command arguments.
 * @param[in] iName Argument name.
 * @return The entities, without duplicates and in the order given, or the failure (argument missing, empty list, no
 *  entity matches an item).
 */
[[nodiscard]] auto entitiesArg(const scene::Scene& iScene, const CommandArgs& iArgs, const std::string& iName)
		-> expected<std::vector<scene::Entity>, CommandFailure>;

/**
 * @brief
 *  Drop the entities that have an ancestor in the list: a group acts on the roots of its branches.
 * @param[in] iScene The scene holding the entities.
 * @param[in] iEntities The entities.
 * @return The entities with no ancestor in the list, in the same order.
 */
[[nodiscard]] auto topLevelOf(const scene::Scene& iScene, const std::vector<scene::Entity>& iEntities)
		-> std::vector<scene::Entity>;

/**
 * @brief
 *  Declaration of the required `entity` argument.
 * @param[in] iDescription What the entity is for the command.
 * @return The argument declaration.
 */
[[nodiscard]] auto entitySpec(std::string iDescription) -> ArgSpec;

/**
 * @brief
 *  A UUID as a command result value.
 * @param[in] iUuid The UUID.
 * @return The value.
 */
[[nodiscard]] auto toArg(core::UUID iUuid) -> ArgValue;

/**
 * @brief
 *  Path of an asset relative to the asset directory, as the scene stores it.
 * @param[in] iPath The path given to a command.
 * @return The path as stored.
 */
[[nodiscard]] auto assetRelativePath(const std::filesystem::path& iPath) -> std::string;

/**
 * @brief
 *  Append the renderer layers a scene holding particles, trails or planets needs to the project stack.
 * @param[in] iContext The command context holding the project stack.
 */
void ensureEffectLayers(const CommandContext& iContext);

/**
 * @brief
 *  Apply an edit to an entity and record it as one undoable change.
 * @tparam Edit Callable taking the entity.
 * @param[in] ioScene The scene holding the entity.
 * @param[in] iEntity The entity edited.
 * @param[in] iDescription Description of the undo entry.
 * @param[in] iEdit The edit, applied right away.
 * @return The prepared command, already applied.
 */
template<typename Edit>
[[nodiscard]] auto modifyEntity(const shared<scene::Scene>& ioScene, scene::Entity iEntity,
								const std::string& iDescription, Edit&& iEdit) -> Prepared {
	auto before = EntitySnapshot::capture(iEntity);
	const auto beforeYaml = before.yamlData;
	std::forward<Edit>(iEdit)(iEntity);
	auto command = mkUniq<ModifyEntityCommand>(iEntity.getUUID(), std::move(before), iDescription);
	command->setPrefabOverrides(PrefabOverrideChange::record(iEntity, *ioScene, beforeYaml));
	command->captureAfter(iEntity);
	return PreparedCommand{.command = std::move(command), .applied = true, .entity = iEntity.getUUID()};
}

}// namespace owl::nest::commands
