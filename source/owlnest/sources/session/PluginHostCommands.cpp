/**
 * @file PluginHostCommands.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "PluginHost.h"
#include "PluginHostSupport.h"

#include "../commands/DocumentCommands.h"
#include "../commands/PluginCommands.h"
#include "EditorModule.h"

#include <core/Log.h>
#include <data/assets/pack/ExtensionPack.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <scene/ComponentRegistry.h>
#include <scene/SceneSerializer.h>
#include <scene/ScriptedComponents.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <core/YamlEmitter.h>

namespace owl::nest::session {

using commands::CommandError;
using commands::CommandFailure;
using commands::CommandResult;
using pluginhostdetail::fail;
using pluginhostdetail::isInside;
using pluginhostdetail::join;
using pluginhostdetail::resolveFile;

void PluginHost::addHostCommands() {
	m_registry.add({.name = "plugin.list",
					.description = "List the Owl Nest plugins loaded and what each kind adds.",
					.args = {},
					.factory = {},
					.run = [this](const commands::CommandContext&,
								  const commands::CommandArgs&) -> expected<CommandResult, CommandFailure> {
						std::vector<std::string> ids;
						int64_t errors = 0;
						for (const auto& plugin: m_plugins) {
							ids.push_back(plugin.id);
							errors += static_cast<int64_t>(plugin.errors.size());
						}
						CommandResult result{.entity = core::UUID{0},
											 .description = std::format("{} Owl Nest plugin(s)", ids.size()),
											 .data = {{"count", static_cast<int64_t>(ids.size())},
													  {"ids", join(ids)},
													  {"errors", errors}}};
						for (const auto kind: {PluginContributionKind::Command, PluginContributionKind::Panel,
											   PluginContributionKind::Drawer, PluginContributionKind::DocumentType,
											   PluginContributionKind::Importer}) {
							std::vector<std::string> names;
							for (const auto* contribution: getContributions(kind)) names.push_back(contribution->id);
							result.data.emplace(std::format("{}s", getContributionKindName(kind)), join(names));
						}
						return result;
					},
					.allowedInPlay = true,
					.needsScene = false});
	m_registry.add({.name = "plugin.reload",
					.description = "Load the Owl Nest plugins of the mounted packs again, after a change of a script.",
					.args = {},
					.factory = {},
					.run = [this](const commands::CommandContext&,
								  const commands::CommandArgs&) -> expected<CommandResult, CommandFailure> {
						if (mp_extensions == nullptr) {
							OWL_WARN("Plugins: Nothing to reload, no pack was loaded.")
							return fail(CommandError::NotApplicable, "no extension pack is mounted");
						}
						const auto loaded = load(*mp_extensions);
						return CommandResult{.entity = core::UUID{0},
											 .description = std::format("Reload {} Owl Nest plugin(s)", loaded),
											 .data = {{"count", static_cast<int64_t>(loaded)}}};
					},
					.allowedInPlay = false,
					.needsScene = false});
	m_registry.add({.name = "plugin.show_panel",
					.description = "Show or hide a panel of an Owl Nest plugin.",
					.args = {{.name = "id",
							  .type = commands::ArgType::Text,
							  .required = true,
							  .description = "Id of the panel."},
							 {.name = "visible",
							  .type = commands::ArgType::Bool,
							  .description = "True to show it, false to hide it.",
							  .defaultValue = true}},
					.factory = {},
					.run = [this](const commands::CommandContext&,
								  const commands::CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
						const auto id = iArgs.getText("id");
						const bool visible = iArgs.getBool("visible", true);
						if (!setPanelVisible(id, visible)) {
							OWL_WARN("Plugins: No panel '{}'.", id)
							return fail(CommandError::InvalidArgument, std::format("no plugin has a panel `{}`", id));
						}
						return CommandResult{.entity = core::UUID{0},
											 .description =
													 std::format("{} the panel `{}`", visible ? "Show" : "Hide", id),
											 .data = {{"id", id}, {"visible", visible}}};
					},
					.allowedInPlay = true,
					.needsScene = false});
	m_registry.add({.name = "plugin.document_set",
					.description = "Replace the text of a document of a plugin document type, open in a tab "
								   "(undoable in the tab).",
					.args = {{.name = "path",
							  .type = commands::ArgType::Text,
							  .required = true,
							  .description = "The file of the document.",
							  .projectPath = true},
							 {.name = "text",
							  .type = commands::ArgType::Text,
							  .required = true,
							  .description = "The whole text of the document."}},
					.factory = {},
					.run = [](const commands::CommandContext& iContext,
							  const commands::CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
						const auto path = resolveFile(iArgs.getText("path"), iContext.projectDirectory);
						auto* editor =
								iContext.documents != nullptr ? iContext.documents->openPluginDocument(path) : nullptr;
						if (editor == nullptr) {
							OWL_WARN("Plugins: Cannot open '{}' in a plugin document.", path.string())
							return fail(CommandError::NotApplicable,
										std::format("cannot open {} in a plugin document", path.string()));
						}
						auto description = std::format("Edit `{}`", path.filename().string());
						if (!editor->setText(iArgs.getText("text"), description)) {
							OWL_WARN("Plugins: '{}' is unchanged.", path.string())
							return fail(CommandError::NotApplicable, "the text is unchanged");
						}
						return CommandResult{.entity = core::UUID{0},
											 .description = std::move(description),
											 .data = {{"path", path.generic_string()}}};
					},
					.allowedInPlay = true,
					.needsScene = false});
	m_registry.add(
			{.name = "asset.import",
			 .description = "Turn a source file into an asset with an importer of an Owl Nest plugin (undoable).",
			 .args = {{.name = "path",
					   .type = commands::ArgType::Text,
					   .required = true,
					   .description = "The source file: absolute, or relative to the project.",
					   .projectPath = true},
					  {.name = "importer",
					   .type = commands::ArgType::Text,
					   .description = "Id of the importer (the first one taking the extension of the file when "
									  "absent)."}},
			 .factory = {},
			 .run = [this](const commands::CommandContext& iContext,
						   const commands::CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
				 const auto source = resolveFile(iArgs.getText("path"), iContext.projectDirectory);
				 std::error_code error;
				 if (!std::filesystem::is_regular_file(source, error)) {
					 OWL_WARN("Plugins: No file '{}' to import.", source.string())
					 return fail(CommandError::InvalidArgument, std::format("no file `{}`", source.string()));
				 }
				 const auto* importer = findImporter(source, iArgs.getText("importer"));
				 if (importer == nullptr) {
					 OWL_WARN("Plugins: No importer for '{}'.", source.string())
					 return fail(CommandError::InvalidArgument,
								 std::format("no plugin importer takes `{}`", source.filename().string()));
				 }
				 const std::string importerId = importer->id;
				 const auto imported = runImporter(importerId, source, platform::fileToString(source));
				 if (!imported)
					 return fail(CommandError::NotApplicable, imported.error());
				 const auto target = resolveFile(imported->path, source.parent_path());
				 if (target == source ||
					 (!iContext.projectDirectory.empty() && !isInside(target, iContext.projectDirectory))) {
					 OWL_WARN("Plugins: Importer '{}' may not write '{}'.", importerId, target.string())
					 return fail(CommandError::NotApplicable,
								 std::format("the importer may not write `{}`", target.string()));
				 }
				 std::optional<std::string> before;
				 if (std::filesystem::is_regular_file(target, error))
					 before = platform::fileToString(target);
				 std::filesystem::create_directories(target.parent_path(), error);
				 if (const auto written = platform::writeFileAtomic(target, imported->text); !written) {
					 OWL_WARN("Plugins: Cannot write '{}': {}.", target.string(), platform::describe(written.error()))
					 return fail(CommandError::NotApplicable, std::format("cannot write `{}`", target.string()));
				 }
				 iContext.undo->push(mkUniq<commands::WriteTextFileCommand>(target, std::move(before), imported->text));
				 return CommandResult{.entity = core::UUID{0},
									  .description = std::format("Import `{}` as `{}`", source.filename().string(),
																 target.filename().string()),
									  .data = {{"path", target.generic_string()}, {"importer", importerId}}};
			 },
			 .allowedInPlay = false,
			 .needsScene = true});
}

}// namespace owl::nest::session
