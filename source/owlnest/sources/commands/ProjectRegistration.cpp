/**
 * @file ProjectRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "../ProjectUpgrade.h"
#include "../UndoManager.h"
#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "HudCommands.h"
#include "core/Log.h"

#include <app/EngineContext.h>
#include <core/YamlEmitter.h>
#include <core/YamlNode.h>
#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <renderer/Material.h>
#include <renderer/RenderLayerFactory.h>
#include <renderer/RenderStack.h>
#include <scene/HudLibrary.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <sound/SoundCue.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

auto createMaterial(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != ".owlmat")
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlmat`");
	if (std::filesystem::exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} already exists", path.string()));
	renderer::MaterialAsset asset;
	if (const auto parent = iArgs.getText("parent"); !parent.empty()) {
		if (std::filesystem::path{parent}.extension() != ".owlmat")
			return fail(CommandError::InvalidArgument, "`parent` must be a `.owlmat` file");
		asset.parent = parent;
		asset.overrides = 0;
	} else if (iArgs.getBool("graph")) {
		asset.graph = renderer::getParameterMaterialGraph();
	}
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	if (!asset.save(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create material {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

auto createSoundCue(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != sound::SoundCue::fileExtension())
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlsound`");
	if (std::filesystem::exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} already exists", path.string()));
	sound::SoundCue cue;
	if (const auto file = iArgs.getText("file"); !file.empty()) {
		if (sound::SoundCue::isCue(file))
			return fail(CommandError::InvalidArgument, "`file` must be an audio file");
		cue.variants.push_back(
				{.file = file, .trimStart = 0.f, .trimEnd = 0.f, .loopStart = 0.f, .loopEnd = 0.f, .weight = 1.f});
	}
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	if (!cue.saveToFile(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create sound cue {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

// Why a layer configuration is refused: not YAML, or not a map; none for an empty one.
auto checkLayerConfig(const std::string& iConfig) -> std::optional<CommandFailure> {
	if (iConfig.empty())
		return std::nullopt;
	try {
		if (!core::YamlDocument{iConfig}.getRoot().isMap())
			return fail(CommandError::InvalidArgument, "`config` must be a YAML or JSON map of settings").error();
	} catch (const std::exception& iEx) {
		return fail(CommandError::InvalidArgument, std::format("`config` is not valid YAML: {}", iEx.what())).error();
	}
	return std::nullopt;
}

// The entry of the project stack named by the `name` argument, or why there is none.
auto findStackEntry(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<std::vector<renderer::RendererStackEntry>::iterator, CommandFailure> {
	if (iContext.projectStack == nullptr)
		return fail(CommandError::NotApplicable, "no project is open");
	auto& entries = iContext.projectStack->entries;
	const auto name = iArgs.getText("name");
	const auto entry = std::ranges::find(entries, name, &renderer::RendererStackEntry::name);
	if (entry == entries.end())
		return fail(CommandError::InvalidArgument, std::format("the project stack has no layer `{}`", name));
	return entry;
}

auto stackEdited(const CommandContext& iContext, std::string iDescription) -> CommandResult {
	if (iContext.onProjectStackChanged)
		iContext.onProjectStackChanged();
	return CommandResult{.entity = core::UUID{0}, .description = std::move(iDescription)};
}

auto moveRenderLayer(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto entry = findStackEntry(iContext, iArgs);
	if (!entry)
		return std::unexpected{entry.error()};
	auto& entries = iContext.projectStack->entries;
	const auto from = std::distance(entries.begin(), *entry);
	const auto to = std::clamp<int64_t>(iArgs.get<int64_t>("position").value_or(0), 0,
										static_cast<int64_t>(entries.size()) - 1);
	if (from == to)
		return fail(CommandError::NotApplicable, "nothing changes");
	auto moved = std::move(**entry);
	entries.erase(*entry);
	entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(to), std::move(moved));
	return stackEdited(iContext, std::format("Move the layer {} of the project to {}", iArgs.getText("name"), to));
}

auto removeRenderLayer(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto entry = findStackEntry(iContext, iArgs);
	if (!entry)
		return std::unexpected{entry.error()};
	iContext.projectStack->entries.erase(*entry);
	return stackEdited(iContext, std::format("Remove the layer {} from the project", iArgs.getText("name")));
}

auto setRenderLayerConfig(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto entry = findStackEntry(iContext, iArgs);
	if (!entry)
		return std::unexpected{entry.error()};
	auto config = iArgs.getText("config");
	if (auto invalid = checkLayerConfig(config); invalid)
		return std::unexpected{std::move(*invalid)};
	if ((*entry)->defaultConfig == config)
		return fail(CommandError::NotApplicable, "nothing changes");
	(*entry)->defaultConfig = std::move(config);
	return stackEdited(iContext,
					   std::format("Set the configuration of the layer {} of the project", iArgs.getText("name")));
}

auto addRenderLayer(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.projectStack == nullptr)
		return fail(CommandError::NotApplicable, "no project is open");
	const auto type = iArgs.getText("type");
	if (!renderer::RenderLayerFactory::hasType(type))
		return fail(CommandError::InvalidArgument, std::format("unknown layer type `{}`", type));
	const auto name = iArgs.getText("name", type);
	auto& stack = *iContext.projectStack;
	// An empty project stack stands for the default one: keep its layer when the first entry is added.
	if (stack.isEmpty())
		stack = renderer::RendererStackConfig::makeDefault();
	if (stack.find(name) != nullptr)
		return fail(CommandError::InvalidArgument, std::format("the project stack already has a layer `{}`", name));
	const auto config = iArgs.getText("config");
	if (auto invalid = checkLayerConfig(config); invalid)
		return std::unexpected{std::move(*invalid)};
	const auto position = std::clamp<int64_t>(iArgs.get<int64_t>("position").value_or(1), 0,
											  static_cast<int64_t>(stack.entries.size()));
	stack.entries.insert(stack.entries.begin() + static_cast<std::ptrdiff_t>(position),
						 {.typeKey = type, .name = name, .defaultConfig = config});
	if (iContext.onProjectStackChanged)
		iContext.onProjectStackChanged();
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Add the {} layer {} to the project", type, name),
						 .data = {{"name", name}, {"position", position}}};
}

auto upgradeProject(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.projectDirectory.empty())
		return fail(CommandError::NotApplicable, "no project is open");
	std::string recorded;
	try {
		const auto file = iContext.projectDirectory / project_upgrade::g_projectFile;
		const core::YamlDocument document{platform::fileToString(file), file.string()};
		recorded = document.getRoot()["OwlProject"]["engineVersion"].as<std::string>(std::string{});
	} catch (const std::exception& iEx) {
		return fail(CommandError::NotApplicable, std::format("cannot read the project file: {}", iEx.what()));
	}
	const auto plan = project_upgrade::scan(iContext.projectDirectory, recorded);
	CommandResult result{.entity = core::UUID{0},
						 .description = "Upgrade the project",
						 .data = {{"scanned", static_cast<int64_t>(plan.scannedFiles)},
								  {"older", static_cast<int64_t>(plan.countOf(UpgradeState::Older))},
								  {"newer", static_cast<int64_t>(plan.countOf(UpgradeState::Newer))},
								  {"invalid", static_cast<int64_t>(plan.countOf(UpgradeState::Invalid))}}};
	if (iArgs.getBool("check"))
		return result;
	const auto report = project_upgrade::apply(plan, iArgs.getBool("backup"));
	if (!report)
		return fail(CommandError::NotApplicable, std::string{project_upgrade::describe(report.error())});
	if (iContext.onProjectUpgraded)
		iContext.onProjectUpgraded();
	result.data.insert_or_assign("migrated", static_cast<int64_t>(report->migrated));
	result.data.insert_or_assign("backup", report->backup.generic_string());
	return result;
}

// Append a layer of a type to the project stack when it has none.
void ensureLayer(const CommandContext& iContext, const std::string& iType, const int64_t iPosition,
				 const std::string_view iReason) {
	if (std::ranges::any_of(iContext.projectStack->entries, [&](const renderer::RendererStackEntry& iEntry) -> bool {
			return iEntry.typeKey == iType;
		}))
		return;
	if (!renderer::RenderLayerFactory::hasType(iType))
		return;
	CommandArgs args;
	args.set("type", iType);
	args.set("position", iPosition);
	if (const auto added = addRenderLayer(iContext, args); added)
		OWL_INFO("Render stack: {}, for the {} of the scene.", added->description, iReason)
}

auto saveScene(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const std::filesystem::path path =
			iArgs.has("path") ? std::filesystem::path{iArgs.getText("path")} : iContext.scenePath;
	if (path.empty())
		return fail(CommandError::MissingArgument, "the scene was never saved, give `path`");
	if (const scene::SceneSerializer serializer{iContext.scene}; !serializer.serialize(path))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	iContext.undo->markSaved();
	// The scenes drawing a HUD that was just saved read it again from the file.
	if (iContext.scene->getDocumentKind() == scene::DocumentKind::Hud && iContext.scene->getEngineContext() != nullptr)
		iContext.scene->getEngineContext()->getHudLibrary().clear();
	if (iContext.onSaved)
		iContext.onSaved(path);
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Save {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

// A macro is one undo entry of one scene: it cannot move to another.
auto switchRefused(const CommandContext& iContext) -> std::optional<CommandFailure> {
	if (iContext.source == CommandSource::Replay)
		return CommandFailure{.error = CommandError::NotApplicable, .message = "a macro cannot change of scene"};
	return std::nullopt;
}

auto newScene(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	if (const auto refused = switchRefused(iContext); refused)
		return unexpected<CommandFailure>{*refused};
	if (!iContext.newScene)
		return fail(CommandError::NotApplicable, "no session to open a scene in");
	const bool hud = iArgs.getText("kind", "scene") == "hud";
	iContext.newScene(hud ? scene::DocumentKind::Hud : scene::DocumentKind::Scene);
	return CommandResult{.entity = core::UUID{0},
						 .description = hud ? "New HUD" : "New scene",
						 .data = {{"kind", std::string{hud ? "hud" : "scene"}}}};
}

auto openScene(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	if (const auto refused = switchRefused(iContext); refused)
		return unexpected<CommandFailure>{*refused};
	if (!iContext.openScene)
		return fail(CommandError::NotApplicable, "no session to open a scene in");
	const std::filesystem::path path{iArgs.getText("path")};
	if (const auto extension = path.extension();
		extension != ".owl" && extension != ".owlhud" && extension != ".owlprefab")
		return fail(CommandError::InvalidArgument, "`path` must be a `.owl`, `.owlhud` or `.owlprefab` file");
	if (const auto opened = iContext.openScene(path); !opened)
		return fail(CommandError::NotApplicable, opened.error());
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Open {}", path.filename().string()),
						 .data = {{"path", path.generic_string()}}};
}

auto createProject(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (const auto refused = switchRefused(iContext); refused)
		return unexpected<CommandFailure>{*refused};
	if (!iContext.createProject)
		return fail(CommandError::NotApplicable, "no session to create a project in");
	const std::filesystem::path directory{iArgs.getText("path")};
	if (!directory.is_absolute())
		return fail(CommandError::InvalidArgument, "`path` must be an absolute folder");
	const auto name = iArgs.getText("name", directory.filename().string());
	if (const auto created = iContext.createProject(iArgs.getText("template"), directory, name); !created)
		return fail(CommandError::NotApplicable, created.error());
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("Create project {}", name),
						 .data = {{"path", directory.generic_string()}, {"name", name}}};
}

auto setFirstScene(const CommandContext& iContext, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	if (iContext.projectDirectory.empty())
		return fail(CommandError::NotApplicable, "no project is open");
	const std::filesystem::path scenePath{iArgs.getText("path")};
	if (scenePath.extension() != ".owl" || !exists(scenePath))
		return fail(CommandError::InvalidArgument, "`path` must be a scene (`.owl`) of the project");
	const auto relative = scenePath.lexically_relative(iContext.projectDirectory).generic_string();
	if (relative.empty() || relative.starts_with(".."))
		return fail(CommandError::InvalidArgument, "the scene is not inside the project");
	const auto file = iContext.projectDirectory / "owl_project.yml";
	try {
		core::YamlDocument document{platform::fileToString(file), file.string()};
		const auto project = document.getEditableRoot()["OwlProject"];
		if (!project.isMap())
			return fail(CommandError::NotApplicable, "the project file has no `OwlProject` map");
		if (const auto current = project["firstScene"]; current && current.as<std::string>() == relative)
			return fail(CommandError::NotApplicable, "nothing changes");
		project.getOrAdd("firstScene").set(relative);
		if (const auto written = platform::writeFileAtomic(file, document.emit()); !written)
			return fail(CommandError::NotApplicable, std::format("cannot write {}", file.string()));
	} catch (const std::exception& iEx) {
		return fail(CommandError::NotApplicable, std::format("cannot read {} ({})", file.string(), iEx.what()));
	}
	if (iContext.onProjectFileChanged)
		iContext.onProjectFileChanged();
	return CommandResult{.entity = core::UUID{0},
						 .description = std::format("First scene {}", relative),
						 .data = {{"path", relative}}};
}

auto historyResult(const SceneUndoManager& iUndo, std::string iDescription) -> CommandResult {
	CommandResult result{.entity = iUndo.lastSelectionHint(), .description = std::move(iDescription), .data = {}};
	result.data = {{"can_undo", iUndo.canUndo()}, {"can_redo", iUndo.canRedo()}};
	if (result.entity != core::UUID{0})
		result.data.emplace("entity", toArg(result.entity));
	return result;
}

auto undoEdit(const CommandContext& iContext, const CommandArgs& /*iArgs*/) -> expected<CommandResult, CommandFailure> {
	if (!iContext.undo->canUndo())
		return fail(CommandError::NotApplicable, "nothing to undo");
	auto description = iContext.undo->undoDescription();
	iContext.undo->undo(*iContext.scene);
	return historyResult(*iContext.undo, std::move(description));
}

auto redoEdit(const CommandContext& iContext, const CommandArgs& /*iArgs*/) -> expected<CommandResult, CommandFailure> {
	if (!iContext.undo->canRedo())
		return fail(CommandError::NotApplicable, "nothing to redo");
	auto description = iContext.undo->redoDescription();
	iContext.undo->redo(*iContext.scene);
	return historyResult(*iContext.undo, std::move(description));
}

}// namespace

// A scene holding particles, trails or planets needs their layer: append one to the project stack when it has none.
void ensureEffectLayers(const CommandContext& iContext) {
	if (iContext.projectStack == nullptr || !iContext.scene)
		return;
	const auto& activeScene = *iContext.scene;
	if (!activeScene.view<scene::component::ParticleEmitter>().empty() ||
		!activeScene.view<scene::component::Trail>().empty())
		ensureLayer(iContext, "RendererParticles", std::numeric_limits<int64_t>::max(), "particles");
	if (!activeScene.view<scene::component::Planet>().empty())
		ensureLayer(iContext, "RendererPlanet", std::numeric_limits<int64_t>::max(), "planets");
}

void registerProjectCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add(
			{.name = "material.create",
			 .description = "Create a `.owlmat` material file: a root material with the default values (or a material "
							"graph), or an "
							"instance of `parent` inheriting everything.",
			 .args = {{.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Material file to write (`.owlmat`, must not exist).",
					   .projectPath = true},
					  {.name = "parent",
					   .type = ArgType::Text,
					   .description = "Asset path of the parent `.owlmat` (a root material when empty)."},
					  {.name = "graph",
					   .type = ArgType::Bool,
					   .description =
							   "Give a root material a graph (its parameter surface linked to the surface node).",
					   .defaultValue = ArgValue{false}}},
			 .factory = {},
			 .run = createMaterial,
			 .allowedInPlay = true});
	ioRegistry.add({.name = "sound.create",
					.description = "Create a `.owlsound` sound cue, empty or with one take playing a whole audio file.",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Sound cue file to write (`.owlsound`, must not exist).",
							  .projectPath = true},
							 {.name = "file",
							  .type = ArgType::Text,
							  .description = "Asset path of the audio file of the first take (none when empty)."}},
					.factory = {},
					.run = createSoundCue,
					.allowedInPlay = true,
					.needsScene = false});
	ioRegistry.add({.name = "scene.save",
					.description = "Save the scene to its file, or to `path`.",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .description = "File written (the scene file when absent).",
							  .projectPath = true}},
					.factory = {},
					.run = saveScene});
	ioRegistry.add({.name = "scene.new",
					.description = "Start a new scene, or a new HUD with its root canvas, that the next commands edit "
								   "(a new tab in the editor; not inside a macro).",
					.args = {{.name = "kind",
							  .type = ArgType::Enum,
							  .description = "What it starts.",
							  .defaultValue = std::string{"scene"},
							  .choices = {"scene", "hud"}}},
					.factory = {},
					.run = newScene,
					.allowedInPlay = false,
					.needsScene = false});
	ioRegistry.add({.name = "scene.open",
					.description = "Open a scene, a HUD or a prefab file that the next commands edit (its tab when "
								   "already open; not inside a macro).",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "`.owl`, `.owlhud` or `.owlprefab` file.",
							  .projectPath = true}},
					.factory = {},
					.run = openScene,
					.allowedInPlay = false,
					.needsScene = false});
	ioRegistry.add(
			{.name = "project.create",
			 .description = "Create a project from a template, or a bare one, and open it at the next frame "
							"(not an undo entry; not inside a macro).",
			 .args = {{.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Absolute folder of the new project, absent or empty."},
					  {.name = "template",
					   .type = ArgType::Text,
					   .description = "Id of an engine template (`voxel`, `platformer_2d`...); a bare project "
									  "when absent."},
					  {.name = "name", .type = ArgType::Text, .description = "Name (the folder name when absent)."}},
			 .factory = {},
			 .run = createProject,
			 .allowedInPlay = false,
			 .needsScene = false});
	ioRegistry.add({.name = "project.set_first_scene",
					.description = "Set the scene a game starts on and save the project file (not an undo entry).",
					.args = {{.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Scene of the project (`.owl`).",
							  .projectPath = true}},
					.factory = {},
					.run = setFirstScene,
					.allowedInPlay = false,
					.needsScene = false});
	ioRegistry.add(
			{.name = "project.add_render_layer",
			 .description = "Add a layer to the render stack of the project and save the project (not an undo entry).",
			 .args = {{.name = "type",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Layer type (`RendererMesh`, `RendererVoxel`...)."},
					  {.name = "name", .type = ArgType::Text, .description = "Layer name (the type when absent)."},
					  {.name = "position",
					   .type = ArgType::Integer,
					   .description = "Index in the stack (after the first layer when absent, clamped to the stack)."},
					  {.name = "config",
					   .type = ArgType::Text,
					   .description = "Settings of the layer, a YAML or JSON map as `DefaultConfig` in the project "
									  "(`{Projection: Raycast, Fov: 75}`); none when absent."}},
			 .factory = {},
			 .run = addRenderLayer});
	const ArgSpec layerName{.name = "name",
							.type = ArgType::Text,
							.required = true,
							.description = "Name of the layer in the project stack."};
	ioRegistry.add({.name = "project.move_render_layer",
					.description = "Move a layer of the project render stack and save the project (not an undo entry).",
					.args = {layerName,
							 {.name = "position",
							  .type = ArgType::Integer,
							  .required = true,
							  .description = "New index in the stack, from 0 (clamped to the stack)."}},
					.factory = {},
					.run = moveRenderLayer});
	ioRegistry.add(
			{.name = "project.remove_render_layer",
			 .description = "Remove a layer from the project render stack and save the project (not an undo entry).",
			 .args = {layerName},
			 .factory = {},
			 .run = removeRenderLayer});
	ioRegistry.add({.name = "project.set_render_layer_config",
					.description = "Replace the settings of a layer of the project render stack and save the project "
								   "(not an undo entry).",
					.args = {layerName,
							 {.name = "config",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Settings of the layer, a YAML or JSON map as `DefaultConfig` in the "
											 "project; empty for none."}},
					.factory = {},
					.run = setRenderLayerConfig});
	ioRegistry.add({.name = "project.upgrade",
					.description =
							"Migrate every document of the project written in an earlier format version, after a copy "
							"of the project folder next to it, and record the engine version (not an undo entry).",
					.args = {{.name = "backup",
							  .type = ArgType::Bool,
							  .description = "Copy the project folder aside before migrating.",
							  .defaultValue = ArgValue{true}},
							 {.name = "check",
							  .type = ArgType::Bool,
							  .description = "Only count the documents to migrate, change nothing.",
							  .defaultValue = ArgValue{false}}},
					.factory = {},
					.run = upgradeProject,
					.allowedInPlay = false,
					.needsScene = false});
	ioRegistry.add({.name = "edit.undo",
					.description = "Undo the last change of the scene.",
					.args = {},
					.factory = {},
					.run = undoEdit});
	ioRegistry.add({.name = "edit.redo",
					.description = "Redo the last change undone.",
					.args = {},
					.factory = {},
					.run = redoEdit});
}

}// namespace owl::nest::commands
