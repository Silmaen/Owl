/**
 * @file LuaScriptCommands.cpp
 * @author Silmaen
 * @date 25/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "CommandRegistry.h"

#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>
#include <utility>

namespace owl::nest::commands {

namespace {

constexpr auto g_newScript = "-- Called once when the entity starts.\nfunction on_create()\nend\n\n"
							 "-- Called every frame with the elapsed seconds.\nfunction on_update(dt)\nend\n";

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto isLuaPath(const std::filesystem::path& iPath) -> bool { return iPath.extension() == ".lua"; }

auto written(const CommandContext& iContext, const std::filesystem::path& iPath, std::string iDescription)
		-> CommandResult {
	if (iContext.onFileWritten)
		iContext.onFileWritten(iPath);
	return CommandResult{.entity = core::UUID{0},
						 .description = std::move(iDescription),
						 .data = {{"path", iPath.generic_string()}}};
}

auto writeScript(const std::filesystem::path& iPath, const std::string& iText) -> bool {
	std::error_code error;
	if (iPath.has_parent_path())
		std::filesystem::create_directories(iPath.parent_path(), error);
	return platform::writeFileAtomic(iPath, iText).has_value();
}

// The text of an existing Lua script, or why it cannot be edited.
auto readScript(const std::filesystem::path& iPath) -> expected<std::string, CommandFailure> {
	if (!isLuaPath(iPath))
		return fail(CommandError::InvalidArgument, "`path` must end with `.lua`");
	if (!exists(iPath))
		return fail(CommandError::InvalidArgument, std::format("{} does not exist", iPath.string()));
	return platform::fileToString(iPath);
}

auto createScript(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (!isLuaPath(path))
		return fail(CommandError::InvalidArgument, "`path` must end with `.lua`");
	if (exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} exists already", path.string()));
	if (!writeScript(path, iArgs.getText("text", g_newScript)))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return written(iContext, path, "Create Lua script");
}

auto setText(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	const auto current = readScript(path);
	if (!current)
		return unexpected<CommandFailure>{current.error()};
	const auto text = iArgs.getText("text");
	if (text == *current)
		return fail(CommandError::NotApplicable, "nothing changes");
	if (!writeScript(path, text))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return written(iContext, path, "Set Lua script text");
}

auto editText(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	auto text = readScript(path);
	if (!text)
		return unexpected<CommandFailure>{text.error()};
	const auto find = iArgs.getText("find");
	if (find.empty())
		return fail(CommandError::InvalidArgument, "`find` is empty");
	const auto at = text->find(find);
	if (at == std::string::npos)
		return fail(CommandError::InvalidArgument, "`find` is not in the script");
	if (text->find(find, at + 1) != std::string::npos)
		return fail(CommandError::InvalidArgument, "`find` is in the script more than once");
	const auto replace = iArgs.getText("replace");
	if (replace == find)
		return fail(CommandError::NotApplicable, "nothing changes");
	text->replace(at, find.size(), replace);
	if (!writeScript(path, *text))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return written(iContext, path, "Edit Lua script");
}

}// namespace

void registerLuaScriptCommands(CommandRegistry& ioRegistry) {
	const ArgSpec path{.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Lua script (`.lua`).",
					   .projectPath = true};
	ioRegistry.add({.name = "script.create",
					.description =
							"Create a Lua script, with `on_create` and `on_update` when no text is given (not an "
							"undo entry).",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Script file to write (`.lua`, must not exist).",
							  .projectPath = true},
							 {.name = "text", .type = ArgType::Text, .description = "Text of the script."}},
					.factory = {},
					.run = createScript,
					.allowedInPlay = true,
					.needsScene = false});
	ioRegistry.add(
			{.name = "script.set_text",
			 .description = "Replace the whole text of a Lua script, as the code editor saves it (not an undo "
							"entry).",
			 .args = {path, {.name = "text", .type = ArgType::Text, .required = true, .description = "New text."}},
			 .factory = {},
			 .run = setText,
			 .allowedInPlay = true,
			 .needsScene = false});
	ioRegistry.add(
			{.name = "script.edit",
			 .description = "Replace the one occurrence of a text in a Lua script (not an undo entry).",
			 .args = {path,
					  {.name = "find",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Text found exactly once in the script."},
					  {.name = "replace", .type = ArgType::Text, .description = "Its replacement (empty: removed)."}},
			 .factory = {},
			 .run = editText,
			 .allowedInPlay = true,
			 .needsScene = false});
}

}// namespace owl::nest::commands
