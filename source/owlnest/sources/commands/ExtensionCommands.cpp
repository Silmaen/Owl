/**
 * @file ExtensionCommands.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ExtensionCommands.h"

#include "CommandRegistry.h"
#include "core/Log.h"

#include <app/Application.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionPack.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

using data::assets::pack::ExtensionDependency;
using data::assets::pack::ExtensionKind;
using data::assets::pack::ExtensionManifest;
using data::assets::pack::ExtensionPatch;
using data::assets::pack::ExtensionVersion;
using data::assets::pack::g_extensionManifestEntry;

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto isPackFolder(const std::filesystem::path& iFolder) -> bool {
	std::error_code error;
	return std::filesystem::is_regular_file(iFolder / g_extensionManifestEntry, error);
}

// A pack folder as the commands receive it: absolute, or relative to an asset folder or to its `extensions` folder.
auto resolvePackFolder(const std::string& iPath, const std::filesystem::path& iProjectDirectory)
		-> std::optional<std::filesystem::path> {
	std::filesystem::path path{iPath};
	if (path.filename() == g_extensionManifestEntry)
		path = path.parent_path();
	if (path.empty())
		return std::nullopt;
	if (path.is_absolute())
		return isPackFolder(path) ? std::optional{path.lexically_normal()} : std::nullopt;
	std::vector<std::filesystem::path> roots;
	if (!iProjectDirectory.empty())
		roots.push_back(iProjectDirectory);
	if (app::Application::instanced())
		for (const auto& [title, assetsPath]: app::Application::get().getAssetDirectories())
			roots.push_back(assetsPath);
	for (const auto& root: roots) {
		for (const auto& candidate: {root / path, getExtensionsFolder(root) / path})
			if (isPackFolder(candidate))
				return candidate.lexically_normal();
	}
	return std::nullopt;
}

auto trim(std::string_view iText) -> std::string_view {
	const auto first = iText.find_first_not_of(" \t");
	if (first == std::string_view::npos)
		return {};
	const auto last = iText.find_last_not_of(" \t");
	return iText.substr(first, last - first + 1);
}

// `id@1.2.0, other` into dependencies; nothing when one of them is invalid.
auto parseDependencies(const std::string_view iText) -> std::optional<std::vector<ExtensionDependency>> {
	std::vector<ExtensionDependency> dependencies;
	size_t start = 0;
	while (start <= iText.size()) {
		const auto comma = iText.find(',', start);
		const auto item =
				trim(iText.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
		if (!item.empty()) {
			ExtensionDependency dependency;
			const auto at = item.find('@');
			dependency.id = std::string{trim(item.substr(0, at))};
			if (at != std::string_view::npos) {
				const auto range = item.substr(at + 1);
				const auto dots = range.find("..");
				const auto version = ExtensionVersion::parse(trim(range.substr(0, dots)));
				if (!version)
					return std::nullopt;
				dependency.minVersion = *version;
				if (dots != std::string_view::npos && !trim(range.substr(dots + 2)).empty()) {
					dependency.maxVersion = ExtensionVersion::parse(trim(range.substr(dots + 2)));
					if (!dependency.maxVersion)
						return std::nullopt;
				}
			}
			if (!data::assets::pack::isValidExtensionId(dependency.id))
				return std::nullopt;
			dependencies.push_back(std::move(dependency));
		}
		if (comma == std::string_view::npos)
			break;
		start = comma + 1;
	}
	return dependencies;
}

auto formatDependencies(const std::vector<ExtensionDependency>& iDependencies) -> std::string {
	std::string text;
	for (const auto& dependency: iDependencies)
		text += std::format("{}{}@{}{}", text.empty() ? "" : ", ", dependency.id, dependency.minVersion.toString(),
							dependency.maxVersion ? ".." + dependency.maxVersion->toString() : std::string{});
	return text;
}

// `resource|row|field|operation|value` per line into patches; nothing when a line is invalid.
auto parsePatches(const std::string_view iText) -> std::optional<std::vector<ExtensionPatch>> {
	std::vector<ExtensionPatch> patches;
	size_t start = 0;
	while (start <= iText.size()) {
		const auto end = iText.find('\n', start);
		const auto line =
				trim(iText.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
		if (!line.empty()) {
			std::vector<std::string> parts;
			for (size_t from = 0; from <= line.size();) {
				const auto bar = line.find('|', from);
				parts.emplace_back(trim(line.substr(from, bar == std::string_view::npos ? bar : bar - from)));
				if (bar == std::string_view::npos)
					break;
				from = bar + 1;
			}
			if (parts.size() != 5)
				return std::nullopt;
			const auto operation = data::table::parsePatchOperation(parts[3]);
			if (!operation || parts[0].empty() || parts[1].empty())
				return std::nullopt;
			ExtensionPatch patch{.resource = parts[0],
								 .patch = {.row = parts[1], .field = parts[2], .operation = *operation, .value = {}}};
			if (*operation != data::table::PatchOperation::Remove) {
				if (parts[2].empty() || parts[4].empty())
					return std::nullopt;
				patch.patch.value = ExtensionPatch::parseValue(parts[4]);
			}
			patches.push_back(std::move(patch));
		}
		if (end == std::string_view::npos)
			break;
		start = end + 1;
	}
	return patches;
}

auto formatPatches(const std::vector<ExtensionPatch>& iPatches) -> std::string {
	std::string text;
	for (const auto& [resource, patch]: iPatches)
		text += std::format("{}{}|{}|{}|{}|{}", text.empty() ? "" : "\n", resource, patch.row, patch.field,
							data::table::getPatchOperationName(patch.operation),
							patch.operation == data::table::PatchOperation::Remove
									? std::string{}
									: ExtensionPatch::formatValue(patch.value));
	return text;
}

auto formatConflicts(const std::vector<std::string>& iConflicts) -> std::string {
	std::string text;
	for (const auto& id: iConflicts) text += std::format("{}{}", text.empty() ? "" : ", ", id);
	return text;
}

auto readManifestFile(const std::filesystem::path& iFolder)
		-> std::optional<std::pair<std::string, ExtensionManifest>> {
	auto text = platform::fileToString(iFolder / g_extensionManifestEntry);
	auto manifest = ExtensionManifest::parse(text, (iFolder / g_extensionManifestEntry).string());
	if (!manifest)
		return std::nullopt;
	return std::pair{std::move(text), std::move(*manifest)};
}

auto applyArgs(const CommandArgs& iArgs, ExtensionManifest& ioManifest) -> std::optional<std::string> {
	if (iArgs.has("name"))
		ioManifest.name = iArgs.getText("name");
	if (iArgs.has("author"))
		ioManifest.author = iArgs.getText("author");
	if (iArgs.has("description"))
		ioManifest.description = iArgs.getText("description");
	if (iArgs.has("script"))
		ioManifest.script = iArgs.getText("script");
	if (iArgs.has("editor_script"))
		ioManifest.editorScript = iArgs.getText("editor_script");
	if (const auto order = iArgs.get<int64_t>("load_order"); order)
		ioManifest.loadOrder = static_cast<int32_t>(*order);
	if (iArgs.has("version")) {
		const auto version = ExtensionVersion::parse(iArgs.getText("version"));
		if (!version)
			return std::format("`{}` is no version (`major.minor.patch`)", iArgs.getText("version"));
		ioManifest.version = *version;
	}
	if (iArgs.has("kind"))
		ioManifest.kind = data::assets::pack::parseKind(iArgs.getText("kind")).value_or(ExtensionKind::Data);
	if (iArgs.has("dependencies")) {
		auto dependencies = parseDependencies(iArgs.getText("dependencies"));
		if (!dependencies)
			return std::format("`{}` is no list of `id@version`", iArgs.getText("dependencies"));
		if (std::ranges::any_of(*dependencies, [&ioManifest](const ExtensionDependency& iDependency) -> bool {
				return iDependency.id == ioManifest.id;
			}))
			return "a pack cannot depend on itself";
		ioManifest.dependencies = std::move(*dependencies);
	}
	if (iArgs.has("conflicts")) {
		std::vector<std::string> conflicts;
		const std::string text{iArgs.getText("conflicts")};
		for (size_t start = 0; start <= text.size();) {
			const auto comma = text.find(',', start);
			const auto item = std::string{
					trim(std::string_view{text}.substr(start, comma == std::string::npos ? comma : comma - start))};
			if (!item.empty()) {
				if (!data::assets::pack::isValidExtensionId(item) || item == ioManifest.id)
					return std::format("`{}` is no id of another pack", item);
				conflicts.push_back(item);
			}
			if (comma == std::string::npos)
				break;
			start = comma + 1;
		}
		ioManifest.conflicts = std::move(conflicts);
	}
	if (iArgs.has("patches")) {
		auto patches = parsePatches(iArgs.getText("patches"));
		if (!patches)
			return "patches are lines `resource|row|field|operation|value` (operation: set, add, multiply, remove)";
		ioManifest.patches = std::move(*patches);
	}
	if (iArgs.has("render_layers")) {
		auto layers = data::assets::pack::renderLayersFromYaml(iArgs.getText("render_layers"), ioManifest.id);
		if (!layers)
			return "render layers are a YAML list of `{type, name, after or before, config}`";
		ioManifest.renderLayers = std::move(*layers);
	}
	if (iArgs.has("permissions")) {
		data::assets::pack::PermissionSet permissions;
		const std::string text{iArgs.getText("permissions")};
		for (size_t start = 0; start <= text.size();) {
			const auto comma = text.find(',', start);
			const auto item =
					trim(std::string_view{text}.substr(start, comma == std::string::npos ? comma : comma - start));
			if (!item.empty()) {
				const auto permission = data::assets::pack::parsePermission(item);
				if (!permission)
					return std::format("`{}` is no permission (network, userFiles, store, hostFunctions)", item);
				permissions.add(*permission);
			}
			if (comma == std::string::npos)
				break;
			start = comma + 1;
		}
		ioManifest.permissions = permissions;
	}
	return std::nullopt;
}

auto listExtensions(const CommandContext& iContext, const CommandArgs& /*iArgs*/)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.projectDirectory.empty())
		return fail(CommandError::NotApplicable, "no project is open");
	std::string ids;
	std::string enabled;
	int64_t count = 0;
	for (const auto& source:
		 data::assets::pack::ExtensionRegistry::listSources(getExtensionsFolder(iContext.projectDirectory))) {
		const auto manifest = data::assets::pack::ExtensionPack::readManifest(source);
		if (!manifest)
			continue;
		ids += std::format("{}{}", ids.empty() ? "" : ",", manifest->id);
		if (iContext.disabledExtensions == nullptr ||
			!std::ranges::contains(*iContext.disabledExtensions, manifest->id))
			enabled += std::format("{}{}", enabled.empty() ? "" : ",", manifest->id);
		++count;
	}
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("{} extension pack(s)", count),
						 .data = {{"count", count}, {"ids", ids}, {"enabled", enabled}}};
}

auto createExtension(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.projectDirectory.empty())
		return fail(CommandError::NotApplicable, "no project is open");
	ExtensionManifest manifest;
	manifest.id = iArgs.getText("id");
	if (!data::assets::pack::isValidExtensionId(manifest.id))
		return fail(CommandError::InvalidArgument,
					std::format("`{}` is no extension id (lower-case letters, digits, `.`, `_`, `-`)", manifest.id));
	if (const auto error = applyArgs(iArgs, manifest); error)
		return fail(CommandError::InvalidArgument, *error);
	const auto folder = getExtensionsFolder(iContext.projectDirectory) / manifest.id;
	std::error_code error;
	if (std::filesystem::exists(folder, error))
		return fail(CommandError::NotApplicable, std::format("`{}` already exists", folder.string()));
	std::filesystem::create_directories(folder, error);
	if (const auto written = platform::writeFileAtomic(folder / g_extensionManifestEntry, manifest.serialize());
		error || !written)
		return fail(CommandError::NotApplicable, std::format("cannot write `{}`", folder.string()));
	OWL_INFO("Extensions: Pack '{}' created in '{}'.", manifest.id, folder.string())
	if (iContext.onExtensionsChanged)
		iContext.onExtensionsChanged();
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create the extension pack `{}`", manifest.id),
						 .data = {{"path", folder.string()}}};
}

auto setManifest(const shared<scene::Scene>& /*ioScene*/, const CommandArgs& iArgs)
		-> expected<PreparedCommand, CommandFailure> {
	const auto folder = resolvePackFolder(iArgs.getText("path"), {});
	if (!folder)
		return fail(CommandError::InvalidArgument, std::format("`{}` holds no extension.yml", iArgs.getText("path")));
	const auto read = readManifestFile(*folder);
	if (!read)
		return fail(CommandError::NotApplicable, std::format("the manifest of `{}` cannot be read", folder->string()));
	auto manifest = read->second;
	if (const auto error = applyArgs(iArgs, manifest); error)
		return fail(CommandError::InvalidArgument, *error);
	if (manifest == read->second)
		return fail(CommandError::NotApplicable, "the manifest does not change");
	return PreparedCommand{
			.command = mkUniq<SetExtensionManifestCommand>(*folder / g_extensionManifestEntry, read->first,
														   manifest.serialize()),
			.applied = false,
			.entity = core::UUID{0},
			.data = {{"id", manifest.id},
					 {"dependencies", formatDependencies(manifest.dependencies)},
					 {"conflicts", formatConflicts(manifest.conflicts)},
					 {"patches", formatPatches(manifest.patches)},
					 {"render_layers", manifest.renderLayers.empty()
											   ? std::string{}
											   : data::assets::pack::renderLayersToYaml(manifest.renderLayers)},
					 {"permissions", manifest.permissions.toString()}}};
}

constexpr auto g_entryScriptTemplate =
		R"(-- Entry script of the {0} pack: run while a scene plays, after the scene script.

-- Components of the pack, added to entities in the inspector or by `entity.add_component`.
components = {{
    -- ["{0}.Example"] = {{ {{ name = "value", type = "int", default = 1 }} }},
}}

function on_scene_load()
end

function on_entity_spawn(id, root_id)
end

function on_entity_destroy(id)
end
)";

constexpr auto g_editorScriptTemplate =
		R"(-- Owl Nest plugin of the {0} pack: run by the editor when the pack is enabled.
-- What it adds is declared here with `nest.*`; each handler is a global function of this script.

nest.command{{name = "{0}.hello", description = "Create an entity named Hello", handler = "hello"}}

function hello(args)
    return editor.entity.create{{name = "Hello"}}
end

nest.panel{{id = "{0}.panel", title = "{0}", handler = "draw_panel"}}

function draw_panel(args)
    if ui.section{{label = "Scene"}}.open then
        ui.value{{label = "Entities", value = args.entity_count}}
        if ui.button{{label = "Hello", primary = true}}.clicked then
            editor.{0}.hello{{}}
        end
    end
end
)";

auto createEntryScript(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto folder = resolvePackFolder(iArgs.getText("path"), iContext.projectDirectory);
	if (!folder)
		return fail(CommandError::InvalidArgument, std::format("`{}` holds no extension.yml", iArgs.getText("path")));
	const auto read = readManifestFile(*folder);
	if (!read)
		return fail(CommandError::NotApplicable, std::format("the manifest of `{}` cannot be read", folder->string()));
	auto manifest = read->second;
	const bool editor = iArgs.getBool("editor");
	if (manifest.script.empty() && !editor)
		manifest.script = std::format("scripts/{}/main.lua", manifest.id);
	if (manifest.editorScript.empty() && editor)
		manifest.editorScript = std::format("editor/{}/main.lua", manifest.id);
	manifest.kind = ExtensionKind::Script;
	const auto file = *folder / (editor ? manifest.editorScript : manifest.script);
	std::error_code error;
	if (!std::filesystem::exists(file, error)) {
		std::filesystem::create_directories(file.parent_path(), error);
		const auto text = editor ? std::format(g_editorScriptTemplate, manifest.id)
								 : std::format(g_entryScriptTemplate, manifest.id);
		if (!platform::writeFileAtomic(file, text))
			return fail(CommandError::NotApplicable, std::format("cannot write `{}`", file.string()));
	}
	if (manifest != read->second &&
		!platform::writeFileAtomic(*folder / g_extensionManifestEntry, manifest.serialize()))
		return fail(CommandError::NotApplicable, std::format("cannot write the manifest of `{}`", manifest.id));
	if (iContext.onExtensionsChanged)
		iContext.onExtensionsChanged();
	return CommandResult{
			.entity = core::UUID{0},
			.description = std::format("Create the {} script of `{}`", editor ? "Owl Nest" : "entry", manifest.id),
			.data = {{"path", file.string()}}};
}

auto enableExtension(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.disabledExtensions == nullptr)
		return fail(CommandError::NotApplicable, "no project is open");
	const auto folder = resolvePackFolder(iArgs.getText("path"), iContext.projectDirectory);
	if (!folder)
		return fail(CommandError::InvalidArgument, std::format("`{}` holds no extension.yml", iArgs.getText("path")));
	const auto manifest = data::assets::pack::ExtensionPack::readManifest(*folder);
	if (!manifest)
		return fail(CommandError::NotApplicable, std::format("the manifest of `{}` cannot be read", folder->string()));
	auto& disabled = *iContext.disabledExtensions;
	const bool enable = iArgs.getBool("enabled", true);
	if (const bool wasEnabled = !std::ranges::contains(disabled, manifest->id); enable == wasEnabled)
		return fail(CommandError::NotApplicable,
					std::format("`{}` is already {}", manifest->id, enable ? "enabled" : "disabled"));
	if (enable)
		std::erase(disabled, manifest->id);
	else
		disabled.push_back(manifest->id);
	if (iContext.onExtensionsChanged)
		iContext.onExtensionsChanged();
	return CommandResult{.entity = core::UUID{0},
						 .description =
								 std::format("{} the extension pack `{}`", enable ? "Enable" : "Disable", manifest->id),
						 .data = {{"id", manifest->id}, {"enabled", enable}}};
}

auto exportExtension(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto folder = resolvePackFolder(iArgs.getText("path"), iContext.projectDirectory);
	if (!folder)
		return fail(CommandError::InvalidArgument, std::format("`{}` holds no extension.yml", iArgs.getText("path")));
	const auto manifest = data::assets::pack::ExtensionPack::readManifest(*folder);
	if (!manifest)
		return fail(CommandError::NotApplicable, std::format("the manifest of `{}` cannot be read", folder->string()));
	std::filesystem::path output{iArgs.getText("output")};
	if (output.empty()) {
		if (iContext.projectDirectory.empty())
			return fail(CommandError::MissingArgument, "no project is open: give the `output` file");
		output = getExtensionExportFile(iContext.projectDirectory, manifest->id);
	} else if (output.is_relative() && !iContext.projectDirectory.empty()) {
		output = iContext.projectDirectory / output;
	}
	const auto written = data::assets::pack::writeExtensionPack(*folder, output);
	if (!written)
		return fail(CommandError::NotApplicable, std::format("`{}` not written: {}", output.string(),
															 data::assets::pack::describe(written.error())));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Export `{}` to `{}`", manifest->id, output.filename().string()),
						 .data = {{"path", output.string()}, {"entries", static_cast<int64_t>(*written)}}};
}

}// namespace

auto getEnabledExtensionSources(const std::filesystem::path& iProjectDirectory,
								const std::vector<std::string>& iDisabled) -> std::vector<std::filesystem::path> {
	if (iProjectDirectory.empty())
		return {};
	return data::assets::pack::ExtensionRegistry::listSources(getExtensionsFolder(iProjectDirectory), iDisabled);
}

auto getExtensionsFolder(const std::filesystem::path& iProjectDirectory) -> std::filesystem::path {
	return iProjectDirectory / data::assets::pack::g_projectExtensionsFolder;
}

auto getExtensionExportFile(const std::filesystem::path& iProjectDirectory, const std::string& iId)
		-> std::filesystem::path {
	return iProjectDirectory / "exports" / (iId + std::string{data::assets::pack::g_extensionPackExtension});
}

SetExtensionManifestCommand::SetExtensionManifestCommand(std::filesystem::path iFile, std::string iBefore,
														 std::string iAfter)
	: m_file{std::move(iFile)}, m_before{std::move(iBefore)}, m_after{std::move(iAfter)} {}

SetExtensionManifestCommand::~SetExtensionManifestCommand() = default;

void SetExtensionManifestCommand::undo(scene::Scene& /*ioScene*/) {
	if (const auto written = platform::writeFileAtomic(m_file, m_before); !written)
		OWL_WARN("Extensions: Cannot write '{}': {}.", m_file.string(), platform::describe(written.error()))
}

void SetExtensionManifestCommand::redo(scene::Scene& /*ioScene*/) {
	if (const auto written = platform::writeFileAtomic(m_file, m_after); !written)
		OWL_WARN("Extensions: Cannot write '{}': {}.", m_file.string(), platform::describe(written.error()))
}

auto SetExtensionManifestCommand::description() const -> std::string {
	return std::format("Edit the manifest of `{}`", m_file.parent_path().filename().string());
}

void addExtensionCommands(CommandRegistry& ioRegistry) {
	const ArgSpec pathSpec{.name = "path",
						   .type = ArgType::Text,
						   .required = true,
						   .description = "Extension pack folder: absolute, or relative to the project or to its "
										  "`extensions` folder.",
						   .projectPath = true};
	const std::vector<ArgSpec> fields{
			{.name = "name", .type = ArgType::Text, .description = "Display name."},
			{.name = "version", .type = ArgType::Text, .description = "Version, `major.minor.patch`."},
			{.name = "kind",
			 .type = ArgType::Enum,
			 .description = "What the pack adds: assets only, or assets and scripts.",
			 .choices = {"Data", "Script"}},
			{.name = "load_order",
			 .type = ArgType::Integer,
			 .description = "Rank among the packs that do not depend on each other: lower first, the later wins."},
			{.name = "author", .type = ArgType::Text, .description = "Author or studio."},
			{.name = "description", .type = ArgType::Text, .description = "Short description."},
			{.name = "script",
			 .type = ArgType::Text,
			 .description = "Entry script of a Script pack, an asset path inside the pack (`scripts/<id>/main.lua`); "
							"empty for none."},
			{.name = "editor_script",
			 .type = ArgType::Text,
			 .description = "Entry script of the Owl Nest plugin of a Script pack, an asset path inside the pack "
							"(`editor/<id>/main.lua`); empty for none."},
			{.name = "dependencies",
			 .type = ArgType::Text,
			 .description = "Packs needed, `id@version` separated by commas (`id` alone for any version, "
							"`id@1.0..2.0` for a range)."},
			{.name = "conflicts",
			 .type = ArgType::Text,
			 .description = "Ids of the packs this one cannot be mounted with, separated by commas."},
			{.name = "patches",
			 .type = ArgType::Text,
			 .description = "Changes to data tables, one per line: `resource|row|field|operation|value` (operation: "
							"set, add, multiply, remove; a text value between double quotes)."},
			{.name = "render_layers",
			 .type = ArgType::Text,
			 .description = "Layers inserted into the renderer stack of the game, a YAML list of `{type, name, after "
							"or before, config}` (`[{type: RendererParticles, name: sparks, after: world}]`); empty "
							"for none."},
			{.name = "permissions",
			 .type = ArgType::Text,
			 .description = "What the scripts of the pack may reach, separated by commas: network, userFiles, store, "
							"hostFunctions; empty for none."}};
	ioRegistry.add({.name = "extension.list",
					.description = "List the extension packs of the project (`<project>/extensions`).",
					.args = {},
					.factory = {},
					.run = listExtensions,
					.allowedInPlay = true,
					.needsScene = false});
	std::vector<ArgSpec> createArgs{{.name = "id",
									 .type = ArgType::Text,
									 .required = true,
									 .description = "Id of the pack, also the name of its folder."}};
	createArgs.insert(createArgs.end(), fields.begin(), fields.end());
	ioRegistry.add({.name = "extension.create",
					.description = "Create an extension pack in the project: a folder and its manifest.",
					.args = std::move(createArgs),
					.factory = {},
					.run = createExtension,
					.allowedInPlay = true,
					.needsScene = false});
	std::vector<ArgSpec> setArgs{pathSpec};
	setArgs.insert(setArgs.end(), fields.begin(), fields.end());
	ioRegistry.add({.name = "extension.set",
					.description = "Change fields of the manifest of an extension pack (undoable).",
					.args = std::move(setArgs),
					.factory = setManifest,
					.allowedInPlay = true});
	ioRegistry.add({.name = "extension.script",
					.description = "Give an extension pack its entry script: written from a template when missing "
								   "(`scripts/<id>/main.lua` when the manifest names none), and the pack made a "
								   "Script pack (writes files, not an undo entry). With `editor`, the script of its "
								   "Owl Nest plugin instead (`editor/<id>/main.lua`).",
					.args = {pathSpec,
							 {.name = "editor",
							  .type = ArgType::Bool,
							  .description = "True for the Owl Nest plugin script, false for the game entry script.",
							  .defaultValue = false}},
					.factory = {},
					.run = createEntryScript,
					.allowedInPlay = false,
					.needsScene = false});
	ioRegistry.add({.name = "extension.enable",
					.description = "Enable or disable an extension pack of the project: mounted as a plugin in Owl "
								   "Nest and embedded as a mod by Pack Game when enabled (saves the project, not an "
								   "undo entry).",
					.args = {pathSpec,
							 {.name = "enabled",
							  .type = ArgType::Bool,
							  .description = "True to enable the pack, false to disable it.",
							  .defaultValue = true}},
					.factory = {},
					.run = enableExtension,
					.allowedInPlay = true,
					.needsScene = false});
	ioRegistry.add({.name = "extension.export",
					.description = "Write an extension pack of the project as a `.owlmod`, the file a game loads as a "
								   "mod.",
					.args = {pathSpec,
							 {.name = "output",
							  .type = ArgType::Text,
							  .description = "File written (`exports/<id>.owlmod` of the project when absent).",
							  .projectPath = true}},
					.factory = {},
					.run = exportExtension,
					.allowedInPlay = true,
					.needsScene = false});
}

}// namespace owl::nest::commands
