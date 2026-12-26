/**
 * @file ActionMapCommands.cpp
 * @author Silmaen
 * @date 25/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "CommandRegistry.h"

#include <input/ActionMap.h>

#include <expected>
#include <filesystem>
#include <format>
#include <string>
#include <utility>

namespace owl::nest::commands {

namespace {

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

// The action map of a file; an absent file is an empty map.
auto readMap(const std::filesystem::path& iPath) -> expected<input::ActionMap, CommandFailure> {
	if (iPath.extension() != ".yml")
		return fail(CommandError::InvalidArgument, "`path` must be an action map (`.yml`)");
	if (!exists(iPath))
		return input::ActionMap{};
	auto map = input::ActionMap::loadFile(iPath);
	if (!map)
		return fail(CommandError::InvalidArgument, map.error());
	return std::move(*map);
}

auto writeMap(const CommandContext& iContext, const input::ActionMap& iMap, const std::filesystem::path& iPath,
			  std::string iDescription) -> expected<CommandResult, CommandFailure> {
	if (!iMap.saveFile(iPath))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", iPath.string()));
	if (iContext.onFileWritten)
		iContext.onFileWritten(iPath);
	return CommandResult{.entity = core::UUID{0},
						 .description = std::move(iDescription),
						 .data = {{"path", iPath.generic_string()}}};
}

auto setAction(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	auto map = readMap(path);
	if (!map)
		return unexpected<CommandFailure>{map.error()};
	const auto name = iArgs.getText("name");
	const auto text = std::format("actions:\n  - name: {}\n    type: {}\n    bindings: {}\n", name,
								  iArgs.getText("type", "button"), iArgs.getText("bindings", "[]"));
	const auto parsed = input::ActionMap::fromYaml(text, "actions.set");
	if (!parsed || parsed->size() != 1)
		return fail(CommandError::InvalidArgument,
					parsed ? std::string{"`name`, `type` or `bindings` is not an action"} : parsed.error());
	if (const auto* current = map->find(name); current != nullptr && *current == parsed->getActions().front())
		return fail(CommandError::NotApplicable, "nothing changes");
	map->setAction(parsed->getActions().front());
	return writeMap(iContext, *map, path, std::format("Set action {}", name));
}

auto removeAction(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	auto map = readMap(path);
	if (!map)
		return unexpected<CommandFailure>{map.error()};
	const auto name = iArgs.getText("name");
	if (!map->removeAction(name))
		return fail(CommandError::InvalidArgument, std::format("no action `{}`", name));
	return writeMap(iContext, *map, path, std::format("Remove action {}", name));
}

}// namespace

void registerActionMapCommands(CommandRegistry& ioRegistry) {
	const ArgSpec path{.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Action map of the project (`input_actions.yml`).",
					   .projectPath = true};
	const ArgSpec name{.name = "name", .type = ArgType::Text, .required = true, .description = "Name of the action."};
	ioRegistry.add(
			{.name = "actions.set",
			 .description = "Add an action to the action map of the project, or replace the one of that name "
							"(not an undo entry).",
			 .args = {path,
					  name,
					  {.name = "type",
					   .type = ArgType::Text,
					   .description = "`button`, `axis` or `vector` (`button` when absent)."},
					  {.name = "bindings",
					   .type = ArgType::Text,
					   .description = "Its bindings, a YAML list as in the file: `[{key: Num1}, {gamepad_button: "
									  "A}]`."}},
			 .factory = {},
			 .run = setAction,
			 .allowedInPlay = false,
			 .needsScene = false});
	ioRegistry.add({.name = "actions.remove",
					.description = "Remove an action from the action map of the project (not an undo entry).",
					.args = {path, name},
					.factory = {},
					.run = removeAction,
					.allowedInPlay = false,
					.needsScene = false});
}

}// namespace owl::nest::commands
