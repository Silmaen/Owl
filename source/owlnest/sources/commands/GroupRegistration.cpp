/**
 * @file GroupRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "../UndoManager.h"
#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "EntityCommands.h"
#include "HierarchyCommands.h"

#include <core/YamlEmitter.h>
#include <scene/SceneSerializer.h>
#include <scene/component/Hierarchy.h>
#include <scene/component/PrefabLink.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace owl::nest::commands {

namespace {

using Group = UndoGroupCommand<scene::Scene>;

// Name of the key holding the copied entities in the clipboard text.
constexpr auto g_clipboardKey = "OwlCopy";

auto entitiesSpec(std::string iDescription) -> ArgSpec {
	return {.name = "entities", .type = ArgType::Text, .required = true, .description = std::move(iDescription)};
}

auto describeGroup(const std::string& iVerb, const std::vector<scene::Entity>& iEntities) -> std::string {
	if (iEntities.size() == 1)
		return std::format("{} '{}'", iVerb, iEntities.front().getName());
	return std::format("{} {} entities", iVerb, iEntities.size());
}

// The UUIDs of entities as an `entities` argument value.
auto formatEntities(const std::vector<scene::Entity>& iEntities) -> std::string {
	std::string text;
	for (const auto& entity: iEntities)
		text += std::format("{}{}", text.empty() ? "" : " ", static_cast<uint64_t>(entity.getUUID()));
	return text;
}

auto isAncestorOrSelf(const scene::Scene& iScene, const core::UUID iAncestor, scene::Entity iEntity) -> bool {
	for (size_t depth = 0; iEntity && depth <= iScene.getEntityCount(); ++depth) {
		if (iEntity.getUUID() == iAncestor)
			return true;
		iEntity = iScene.findEntityByUUID(iEntity.getComponent<scene::component::Hierarchy>().parentId);
	}
	return false;
}

auto deleteMany(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto entities = entitiesArg(*ioScene, iArgs, "entities");
	if (!entities)
		return unexpected<CommandFailure>{entities.error()};
	const bool withChildren = iArgs.getBool("children");
	if (withChildren)
		*entities = topLevelOf(*ioScene, *entities);
	// Named before the entities go away.
	const auto description = describeGroup("Delete", *entities);
	std::vector<uniq<SceneUndoCommand>> done;
	for (const auto& listed: *entities) {
		// An earlier deletion of the group may already have taken the entity away.
		const auto entity = ioScene->findEntityByUUID(listed.getUUID());
		if (!entity)
			continue;
		uniq<SceneUndoCommand> command =
				withChildren ? uniq<SceneUndoCommand>{mkUniq<DeleteSubtreeCommand>(entity, *ioScene)}
							 : uniq<SceneUndoCommand>{mkUniq<DeleteEntityCommand>(entity, *ioScene)};
		command->redo(*ioScene);
		done.push_back(std::move(command));
	}
	const auto count = static_cast<int64_t>(done.size());
	return PreparedCommand{.command = mkUniq<Group>(std::move(done), description),
						   .applied = true,
						   .data = {{"count", count}}};
}

auto reparentMany(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	auto listed = entitiesArg(*ioScene, iArgs, "entities");
	if (!listed)
		return unexpected<CommandFailure>{listed.error()};
	const auto entities = topLevelOf(*ioScene, *listed);
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		const auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
		for (const auto& entity: entities) {
			if (isAncestorOrSelf(*ioScene, entity.getUUID(), *parent))
				return fail(CommandError::NotApplicable,
							std::format("`{}` cannot move under `{}`, one of its descendants", entity.getName(),
										parent->getName()));
		}
	}
	const core::UUID newParent = parent ? parent->getUUID() : core::UUID{0};
	std::vector<uniq<SceneUndoCommand>> done;
	for (const auto& entity: entities) {
		if (entity.getComponent<scene::component::Hierarchy>().parentId == newParent)
			continue;
		uniq<SceneUndoCommand> command =
				parent ? uniq<SceneUndoCommand>{mkUniq<ReparentCommand>(entity, newParent, *ioScene)}
					   : uniq<SceneUndoCommand>{mkUniq<UnparentCommand>(entity, *ioScene)};
		command->redo(*ioScene);
		done.push_back(std::move(command));
	}
	if (done.empty())
		return fail(CommandError::NotApplicable, "nothing to move");
	const auto count = static_cast<int64_t>(done.size());
	return PreparedCommand{.command = mkUniq<Group>(std::move(done), describeGroup("Move", entities)),
						   .applied = true,
						   .data = {{"count", count}}};
}

auto copyEntities(const CommandContext& iContext, const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
	const auto& scene = *iContext.scene;
	const auto listed = entitiesArg(scene, iArgs, "entities");
	if (!listed)
		return unexpected<CommandFailure>{listed.error()};
	const auto roots = topLevelOf(scene, *listed);
	core::YamlEmitter emitter;
	emitter << core::yaml::BeginMap << core::yaml::Key << g_clipboardKey << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& root: roots) {
		for (const auto& member: SubtreeSnapshot::capture(root, scene).entities) {
			const core::YamlDocument document{member.yamlData};
			emitter << document.getRoot();
		}
	}
	emitter << core::yaml::EndSeq << core::yaml::EndMap;
	return CommandResult{.entity = core::UUID{0},
						 .description = describeGroup("Copy", roots),
						 .data = {{"text", std::string{emitter.str()}}, {"count", static_cast<int64_t>(roots.size())}}};
}

// The copied entity written again with a new UUID; the links inside the copy follow, the root goes under iParent.
auto pastedYaml(const core::YamlNode& iEntity, const std::unordered_map<uint64_t, uint64_t>& iRemap,
				const core::UUID iParent) -> std::string {
	core::YamlDocument document{iEntity.emit()};
	const auto root = document.getEditableRoot();
	root.getOrAdd("Entity").set(iRemap.at(iEntity["Entity"].as<uint64_t>()));
	std::ignore = root.remove(scene::component::PrefabLink::key());
	std::ignore = root.remove(scene::component::Hierarchy::key());
	auto parent = static_cast<uint64_t>(iParent);
	if (const auto link = iEntity[scene::component::Hierarchy::key()]; link && link["parentId"]) {
		if (const auto mapped = iRemap.find(link["parentId"].as<uint64_t>()); mapped != iRemap.end())
			parent = mapped->second;
	}
	if (parent != 0)
		root.getOrAdd(scene::component::Hierarchy::key()).getOrAdd("parentId").set(parent);
	return document.emit();
}

auto pasteEntities(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	core::UUID parent{0};
	if (iArgs.has("parent")) {
		const auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = found->getUUID();
	}
	const auto bad = [] -> unexpected<CommandFailure> {
		return fail(CommandError::InvalidArgument, "`text` holds no copied entities");
	};
	std::vector<scene::Entity> created;
	std::vector<scene::Entity> roots;
	try {
		const core::YamlDocument document{iArgs.getText("text")};
		const auto entities = document.getRoot()[g_clipboardKey];
		if (!entities || !entities.isSequence() || entities.size() == 0)
			return bad();
		std::unordered_map<uint64_t, uint64_t> remap;
		for (const auto entity: entities) {
			if (!entity.isMap() || !entity["Entity"].isScalar())
				return bad();
			remap.emplace(entity["Entity"].as<uint64_t>(), static_cast<uint64_t>(core::UUID{}));
		}
		for (const auto entity: entities) {
			if (!scene::SceneSerializer::deserializeEntityFromString(ioScene, pastedYaml(entity, remap, parent)))
				throw core::YamlError{"an entity cannot be created"};
			created.push_back(ioScene->findEntityByUUID(core::UUID{remap.at(entity["Entity"].as<uint64_t>())}));
		}
		std::unordered_map<core::UUID, core::UUID> linkRemap;
		for (const auto& [from, to]: remap) linkRemap.emplace(core::UUID{from}, core::UUID{to});
		scene::Scene::remapEntityLinks(created, linkRemap);
	} catch (const std::exception&) {
		for (auto entity: created | std::views::reverse) ioScene->destroyEntity(entity);
		return bad();
	}
	for (const auto& entity: created) {
		if (entity && entity.getComponent<scene::component::Hierarchy>().parentId == parent)
			roots.push_back(entity);
	}
	std::vector<uniq<SceneUndoCommand>> done;
	done.reserve(roots.size());
	for (const auto& root: roots) done.push_back(mkUniq<PasteSubtreeCommand>(root, *ioScene));
	const auto count = static_cast<int64_t>(roots.size());
	return PreparedCommand{.command = mkUniq<Group>(std::move(done), describeGroup("Paste", roots)),
						   .applied = true,
						   .entity = roots.empty() ? core::UUID{0} : roots.front().getUUID(),
						   .data = {{"count", count}, {"entities", formatEntities(roots)}}};
}

}// namespace

void registerGroupCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add({.name = "entity.delete_many",
					.description = "Delete several entities as one undo step; their children move to the parent of "
								   "each unless `children` is true.",
					.args = {entitiesSpec("UUIDs or tags of the entities to delete, separated by spaces or commas."),
							 {.name = "children",
							  .type = ArgType::Bool,
							  .description = "Delete the descendants of each entity too.",
							  .defaultValue = false}},
					.factory = deleteMany});
	ioRegistry.add(
			{.name = "entity.reparent_many",
			 .description = "Move several entities under a parent (the root when `parent` is absent) as one "
							"undo step.",
			 .args = {entitiesSpec("UUIDs or tags of the entities to move, separated by spaces or commas."),
					  {.name = "parent", .type = ArgType::Entity, .description = "New parent (root when absent)."}},
			 .factory = reparentMany});
	ioRegistry.add({.name = "entity.copy",
					.description = "Copy entities with their descendants: the result field `text` is the clipboard "
								   "text `entity.paste` takes. The scene does not change.",
					.args = {entitiesSpec("UUIDs or tags of the entities to copy, separated by spaces or commas.")},
					.factory = {},
					.run = copyEntities,
					.allowedInPlay = true});
	ioRegistry.add({.name = "entity.paste",
					.description = "Paste entities copied by `entity.copy`, with new UUIDs, as one undo step.",
					.args = {{.name = "text",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "The clipboard text `entity.copy` returned."},
							 {.name = "parent",
							  .type = ArgType::Entity,
							  .description = "Parent of the pasted roots (the scene root when absent)."}},
					.factory = pasteEntities});
}

}// namespace owl::nest::commands
