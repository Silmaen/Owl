/**
 * @file PrefabRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "../EntitySnapshot.h"
#include "../UndoManager.h"
#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "ComponentCommands.h"
#include "HierarchyCommands.h"
#include "PrefabCommands.h"

#include <scene/ComponentRegistry.h>
#include <scene/PrefabSerializer.h>
#include <scene/component/components.h>

#include <filesystem>
#include <format>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

auto instantiatePrefab(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const std::filesystem::path path = iArgs.getText("path");
	if (!exists(path))
		return fail(CommandError::InvalidArgument, std::format("prefab {} not found", path.string()));
	const auto assetPath = iArgs.has("asset_path") ? iArgs.getText("asset_path") : assetRelativePath(path);
	const auto root = scene::PrefabSerializer::instantiate(path, ioScene, assetPath);
	if (!root)
		return fail(CommandError::NotApplicable, std::format("prefab {} could not be instantiated", path.string()));
	const auto info = scene::PrefabSerializer::readInfo(path);
	const auto name = info.has_value() ? info->name : path.stem().string();
	return PreparedCommand{.command = mkUniq<InstantiatePrefabCommand>(root, *ioScene, name),
						   .applied = true,
						   .entity = root.getUUID()};
}

// The prefab file an instance command reads, or the failure when it does not exist.
auto prefabFile(const CommandArgs& iArgs) -> expected<std::filesystem::path, CommandFailure> {
	std::filesystem::path path{iArgs.getText("path")};
	if (!exists(path))
		return fail(CommandError::InvalidArgument, std::format("prefab {} not found", path.string()));
	return path;
}

// The root of a prefab instance named by the `entity` argument.
auto instanceRootArg(const scene::Scene& iScene, const CommandArgs& iArgs) -> expected<scene::Entity, CommandFailure> {
	const auto entity = entityArg(iScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!entity->hasComponent<scene::component::PrefabLink>())
		return fail(CommandError::NotApplicable,
					std::format("`{}` is not the root of a prefab instance", entity->getName()));
	return *entity;
}

auto applyPrefab(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs, const bool iRevert) -> Prepared {
	const auto root = instanceRootArg(*ioScene, iArgs);
	if (!root)
		return unexpected<CommandFailure>{root.error()};
	const auto path = prefabFile(iArgs);
	if (!path)
		return unexpected<CommandFailure>{path.error()};
	auto before = SubtreeSnapshot::capture(*root, *ioScene);
	const bool done = iRevert ? scene::PrefabSerializer::revertInstance(*path, *root, *ioScene)
							  : scene::PrefabSerializer::applyToInstance(*path, *root, *ioScene);
	if (!done)
		return fail(CommandError::NotApplicable, std::format("prefab {} could not be applied", path->string()));
	return PreparedCommand{.command = mkUniq<ApplyPrefabCommand>(std::move(before),
																 SubtreeSnapshot::capture(*root, *ioScene),
																 iRevert ? "Revert to Prefab" : "Update from Prefab"),
						   .applied = true,
						   .entity = root->getUUID()};
}

auto createPrefab(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	if (!iContext.scene)
		return fail(CommandError::NotApplicable, "no scene");
	const auto entity = entityArg(*iContext.scene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != ".owlprefab")
		return fail(CommandError::InvalidArgument, "`path` must end with `.owlprefab`");
	std::error_code error;
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), error);
	const auto name = iArgs.has("name") ? iArgs.getText("name") : entity->getName();
	if (!scene::PrefabSerializer::serialize(*entity, *iContext.scene, path, name))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path.string()));
	return CommandResult{.entity = entity->getUUID(),
						 .description = std::format("Create prefab {}", name),
						 .data = {{"path", path.generic_string()}}};
}

auto updateFromPrefab(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	return applyPrefab(ioScene, iArgs, false);
}

auto revertToPrefab(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	return applyPrefab(ioScene, iArgs, true);
}

auto revertComponentToPrefab(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto root = scene::PrefabSerializer::findInstanceRoot(*entity, *ioScene);
	if (!root)
		return fail(CommandError::NotApplicable,
					std::format("`{}` is not part of a prefab instance", entity->getName()));
	const auto path = prefabFile(iArgs);
	if (!path)
		return unexpected<CommandFailure>{path.error()};
	const auto key = iArgs.getText("component");
	const auto* desc = scene::ComponentRegistry::find(key);
	const std::string label = desc != nullptr ? desc->name : key;
	auto before = EntitySnapshot::capture(*entity);
	auto change = PrefabOverrideChange::capture(*entity, *ioScene);
	if (!scene::PrefabSerializer::revertComponent(*path, root, *entity, key))
		return fail(CommandError::NotApplicable, std::format("`{}` could not be reverted to the prefab", key));
	change.captureAfter(*ioScene);
	auto command = mkUniq<ModifyEntityCommand>(entity->getUUID(), std::move(before),
											   std::format("Revert {} to Prefab", label));
	command->captureAfter(*entity);
	command->setPrefabOverrides(std::move(change));
	return PreparedCommand{.command = std::move(command), .applied = true, .entity = entity->getUUID()};
}

auto setLayer(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto found = entityArg(*ioScene, iArgs, "entity");
	if (!found)
		return unexpected<CommandFailure>{found.error()};
	auto entity = *found;
	const auto layer = iArgs.getText("layer");
	const auto description = std::format("Route to layer '{}'", layer);
	std::vector<uniq<SceneUndoCommand>> done;
	// A layer holds root entities: an entity with a parent leaves it first.
	if (entity.getComponent<scene::component::Hierarchy>().parentId != core::UUID{0}) {
		auto unparent = mkUniq<UnparentCommand>(entity, *ioScene);
		unparent->redo(*ioScene);
		done.push_back(std::move(unparent));
	}
	auto before = EntitySnapshot::capture(entity);
	const auto beforeYaml = before.yamlData;
	auto& tag = entity.hasComponent<scene::component::RendererTag>()
						? entity.getComponent<scene::component::RendererTag>()
						: entity.addComponent<scene::component::RendererTag>();
	tag.rendererName = layer;
	auto command = mkUniq<ModifyEntityCommand>(entity.getUUID(), std::move(before), description);
	command->setPrefabOverrides(PrefabOverrideChange::record(entity, *ioScene, beforeYaml));
	command->captureAfter(entity);
	if (done.empty())
		return PreparedCommand{.command = std::move(command), .applied = true, .entity = entity.getUUID()};
	done.push_back(std::move(command));
	return PreparedCommand{.command = mkUniq<UndoGroupCommand<scene::Scene>>(std::move(done), description),
						   .applied = true,
						   .entity = entity.getUUID()};
}

}// namespace

void registerPrefabCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add(
			{.name = "prefab.instantiate",
			 .description = "Instantiate a prefab file in the scene.",
			 .args = {{.name = "path",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Prefab file.",
					   .projectPath = true},
					  {.name = "asset_path",
					   .type = ArgType::Text,
					   .description = "Path recorded in the instance link (relative to the asset folder holding the "
									  "file when absent)."}},
			 .factory = instantiatePrefab});
	ioRegistry.add({.name = "prefab.create",
					.description = "Write an entity and its children to a prefab file (the scene is not changed).",
					.args = {entitySpec("Root entity of the prefab."),
							 {.name = "path",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Prefab file written (`.owlprefab`), replaced when it exists.",
							  .projectPath = true},
							 {.name = "name",
							  .type = ArgType::Text,
							  .description = "Name of the prefab (the entity name when absent)."}},
					.factory = {},
					.run = createPrefab,
					.allowedInPlay = false,
					.needsScene = true});
	const ArgSpec prefabPath{.name = "path",
							 .type = ArgType::Text,
							 .required = true,
							 .description = "Prefab file the instance comes from.",
							 .projectPath = true};
	ioRegistry.add({.name = "prefab.update",
					.description = "Update a prefab instance from its prefab file, keeping its overrides.",
					.args = {entitySpec("Root of the prefab instance."), prefabPath},
					.factory = updateFromPrefab});
	ioRegistry.add({.name = "prefab.revert",
					.description = "Revert a prefab instance to its prefab file, dropping its overrides.",
					.args = {entitySpec("Root of the prefab instance."), prefabPath},
					.factory = revertToPrefab});
	ioRegistry.add({.name = "prefab.revert_component",
					.description = "Revert one component of a prefab instance entity to its prefab state.",
					.args = {entitySpec("Entity of a prefab instance."),
							 {.name = "component",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Key of the component (`SpriteRenderer`, `Tag`...)."},
							 prefabPath},
					.factory = revertComponentToPrefab});
	ioRegistry.add(
			{.name = "entity.set_layer",
			 .description = "Route a root entity to a renderer layer by name (an entity with a parent leaves it).",
			 .args = {entitySpec("Entity to route."),
					  {.name = "layer",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Name of the renderer layer."}},
			 .factory = setLayer});
}

}// namespace owl::nest::commands
