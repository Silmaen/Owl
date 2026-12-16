/**
 * @file EntityRegistration.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "BuiltinCommands.h"

#include "CommandRegistry.h"
#include "CommandSupport.h"
#include "EntityCommands.h"
#include "HierarchyCommands.h"

#include <core/utils/LookupTable.h>
#include <scene/component/components.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace owl::nest::commands {

namespace {

auto createEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	std::optional<scene::Entity> parent;
	if (iArgs.has("parent")) {
		auto found = entityArg(*ioScene, iArgs, "parent");
		if (!found)
			return unexpected<CommandFailure>{found.error()};
		parent = *found;
	}
	auto entity = ioScene->createEntity(iArgs.getText("name", "Empty Entity"));
	if (parent)
		ioScene->setParent(entity, *parent);
	return PreparedCommand{.command = mkUniq<CreateEntityCommand>(entity), .applied = true, .entity = entity.getUUID()};
}

auto deleteEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (iArgs.getBool("children"))
		return PreparedCommand{.command = mkUniq<DeleteSubtreeCommand>(*entity, *ioScene), .applied = false};
	return PreparedCommand{.command = mkUniq<DeleteEntityCommand>(*entity, *ioScene), .applied = false};
}

auto duplicateEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (iArgs.getBool("children")) {
		const auto copy = ioScene->duplicateSubtree(*entity);
		return PreparedCommand{.command = mkUniq<DuplicateSubtreeCommand>(*entity, copy, *ioScene),
							   .applied = true,
							   .entity = copy.getUUID()};
	}
	const auto copy = ioScene->duplicateEntity(*entity);
	return PreparedCommand{.command = mkUniq<DuplicateEntityCommand>(*entity, copy),
						   .applied = true,
						   .entity = copy.getUUID()};
}

auto reparentEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!iArgs.has("parent"))
		return PreparedCommand{.command = mkUniq<UnparentCommand>(*entity, *ioScene),
							   .applied = false,
							   .entity = entity->getUUID()};
	const auto parent = entityArg(*ioScene, iArgs, "parent");
	if (!parent)
		return unexpected<CommandFailure>{parent.error()};
	if (*parent == *entity)
		return fail(CommandError::NotApplicable, "an entity cannot be its own parent");
	return PreparedCommand{.command = mkUniq<ReparentCommand>(*entity, parent->getUUID(), *ioScene),
						   .applied = false,
						   .entity = entity->getUUID()};
}

auto attachSocket(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto owner = entityArg(*ioScene, iArgs, "owner");
	if (!owner)
		return unexpected<CommandFailure>{owner.error()};
	const auto socket = iArgs.getText("socket");
	if (*owner == *entity ||
		ioScene->isInSubtree(static_cast<entt::entity>(*owner), static_cast<entt::entity>(*entity)))
		return fail(CommandError::NotApplicable, "an entity cannot be attached to itself or to one of its children");
	if (!ioScene->getSocketTransform(*owner, socket))
		return fail(CommandError::InvalidArgument, std::format("`{}` has no socket `{}`", owner->getName(), socket));
	return PreparedCommand{.command = mkUniq<SocketCommand>(*entity, owner->getUUID(), socket, *ioScene),
						   .applied = false,
						   .entity = entity->getUUID()};
}

auto detachSocket(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!entity->hasComponent<scene::component::SocketAttachment>())
		return fail(CommandError::NotApplicable, std::format("`{}` is attached to no socket", entity->getName()));
	return PreparedCommand{.command = mkUniq<SocketCommand>(*entity, core::UUID{0}, std::string{}, *ioScene),
						   .applied = false,
						   .entity = entity->getUUID()};
}

auto setSocket(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("socket");
	if (!entity->hasComponent<scene::component::MeshSockets>() ||
		entity->getComponent<scene::component::MeshSockets>().find(name) == nullptr)
		return fail(CommandError::NotApplicable,
					std::format("`{}` has no socket `{}` in its Mesh Sockets", entity->getName(), name));
	return modifyEntity(ioScene, *entity, std::format("Move socket {} of '{}'", name, entity->getName()),
						[&iArgs, &name](scene::Entity& ioEntity) -> void {
							auto& sockets = ioEntity.getComponent<scene::component::MeshSockets>().sockets;
							const auto found =
									std::ranges::find(sockets, name, &scene::component::MeshSockets::Socket::name);
							if (const auto translation = iArgs.getVec3("translation"); translation)
								found->offset.translation() = *translation;
							if (const auto rotation = iArgs.getVec3("rotation"); rotation)
								found->offset.rotation() = *rotation;
							if (const auto scale = iArgs.getVec3("scale"); scale)
								found->offset.scale() = *scale;
							if (iArgs.has("bone"))
								found->bone = iArgs.getText("bone");
						});
}

auto renameEntity(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("name");
	return modifyEntity(
			ioScene, *entity, std::format("Rename '{}'", entity->getName()),
			[&name](scene::Entity& ioEntity) -> void { ioEntity.getComponent<scene::component::Tag>().tag = name; });
}

auto setTransform(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto translation = iArgs.getVec3("translation");
	const auto rotation = iArgs.getVec3("rotation");
	const auto scale = iArgs.getVec3("scale");
	if (!translation && !rotation && !scale)
		return fail(CommandError::MissingArgument, "give `translation`, `rotation` or `scale`");
	return modifyEntity(ioScene, *entity, std::format("Move '{}'", entity->getName()),
						[&](scene::Entity& ioEntity) -> void {
							auto& transform = ioEntity.getComponent<scene::component::Transform>().transform;
							if (translation)
								transform.translation() = *translation;
							if (rotation)
								transform.rotation() = *rotation;
							if (scale)
								transform.scale() = *scale;
						});
}

// The navigation profile of the tilemap of an entity, or the failure when it has none.
auto navigationOf(const scene::Entity& iEntity) -> expected<scene::nav::NavProfile*, CommandFailure> {
	if (!iEntity.hasComponent<scene::component::Tilemap>())
		return fail(CommandError::InvalidArgument, "the entity has no Tilemap component");
	auto& profile = iEntity.getComponent<scene::component::Tilemap>().navigation;
	if (profile.isEmpty())
		return fail(CommandError::NotApplicable, "navigation is not enabled on this tilemap");
	return &profile;
}

auto cellOf(const CommandArgs& iArgs) -> std::optional<std::pair<uint32_t, uint32_t>> {
	const auto x = iArgs.get<int64_t>("x");
	const auto y = iArgs.get<int64_t>("y");
	if (!x || !y || *x < 0 || *y < 0)
		return std::nullopt;
	return std::pair{static_cast<uint32_t>(*x), static_cast<uint32_t>(*y)};
}

auto setNavEdge(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto cell = cellOf(iArgs);
	const auto side = scene::nav::parseDirection(iArgs.getText("side"));
	const auto stateName = iArgs.getText("state");
	const auto* const state = core::utils::findEntry(scene::nav::sideStateNames, stateName, std::identity{});
	if (!cell || !side || state == nullptr)
		return fail(CommandError::InvalidArgument, "give a cell (`x`, `y`), a `side` and a `state`");
	const auto profile = navigationOf(*entity);
	if (!profile)
		return unexpected<CommandFailure>{profile.error()};
	const auto value = static_cast<scene::nav::SideState>(std::distance(scene::nav::sideStateNames.data(), state));
	return modifyEntity(ioScene, *entity, std::format("Set side of cell ({}, {})", cell->first, cell->second),
						[&](scene::Entity& ioEntity) -> void {
							ioEntity.getComponent<scene::component::Tilemap>().navigation.setEdgeState(
									cell->first, cell->second, *side, value);
						});
}

auto setNavCellCost(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto cell = cellOf(iArgs);
	if (!cell)
		return fail(CommandError::InvalidArgument, "give a cell (`x`, `y`)");
	const auto profile = navigationOf(*entity);
	if (!profile)
		return unexpected<CommandFailure>{profile.error()};
	const double cost = iArgs.get<double>("cost").value_or(static_cast<double>(iArgs.get<int64_t>("cost").value_or(0)));
	return modifyEntity(ioScene, *entity, std::format("Set cost of cell ({}, {})", cell->first, cell->second),
						[&](scene::Entity& ioEntity) -> void {
							ioEntity.getComponent<scene::component::Tilemap>().navigation.setCellCost(
									cell->first, cell->second, static_cast<float>(cost));
						});
}

auto clearNavCell(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto cell = cellOf(iArgs);
	if (!cell)
		return fail(CommandError::InvalidArgument, "give a cell (`x`, `y`)");
	const auto profile = navigationOf(*entity);
	if (!profile)
		return unexpected<CommandFailure>{profile.error()};
	return modifyEntity(ioScene, *entity, std::format("Clear cell ({}, {})", cell->first, cell->second),
						[&](scene::Entity& ioEntity) -> void {
							auto& navigation = ioEntity.getComponent<scene::component::Tilemap>().navigation;
							for (const auto side: scene::nav::directions)
								navigation.setEdgeState(cell->first, cell->second, side, scene::nav::SideState::TwoWay);
							navigation.setCellCost(cell->first, cell->second, 0.f);
						});
}

}// namespace

void registerEntityCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add(
			{.name = "entity.create",
			 .description = "Create an empty entity, at the root or under a parent.",
			 .args = {{.name = "name",
					   .type = ArgType::Text,
					   .description = "Tag of the entity.",
					   .defaultValue = std::string{"Empty Entity"}},
					  {.name = "parent", .type = ArgType::Entity, .description = "Parent entity (root when absent)."}},
			 .factory = createEntity});
	ioRegistry.add({.name = "entity.delete",
					.description = "Delete an entity; its children move to its parent unless `children` is true.",
					.args = {entitySpec("Entity to delete."),
							 {.name = "children",
							  .type = ArgType::Bool,
							  .description = "Delete the children too.",
							  .defaultValue = false}},
					.factory = deleteEntity});
	ioRegistry.add({.name = "entity.duplicate",
					.description = "Duplicate an entity next to it, with its children when `children` is true.",
					.args = {entitySpec("Entity to duplicate."),
							 {.name = "children",
							  .type = ArgType::Bool,
							  .description = "Duplicate the children too.",
							  .defaultValue = false}},
					.factory = duplicateEntity});
	ioRegistry.add(
			{.name = "entity.reparent",
			 .description = "Move an entity under another one, or to the root without `parent`; the world position "
							"is kept.",
			 .args = {entitySpec("Entity to move."),
					  {.name = "parent", .type = ArgType::Entity, .description = "New parent (root when absent)."}},
			 .factory = reparentEntity});
	ioRegistry.add({.name = "entity.attach_socket",
					.description =
							"Snap an entity on a socket of another one: it becomes its child and follows the socket "
							"(and its bone).",
					.args = {entitySpec("Entity to attach."),
							 {.name = "owner",
							  .type = ArgType::Entity,
							  .required = true,
							  .description = "Entity owning the socket."},
							 {.name = "socket",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Name of the socket."}},
					.factory = attachSocket});
	ioRegistry.add({.name = "entity.detach_socket",
					.description = "Release an entity from its socket: it keeps its parent and stays where it is.",
					.args = {entitySpec("Entity to release.")},
					.factory = detachSocket});
	ioRegistry.add(
			{.name = "entity.set_socket",
			 .description =
					 "Move, turn or rebind a socket of the Mesh Sockets of an entity, relative to its bone (or to "
					 "the entity without bone).",
			 .args = {entitySpec("Entity owning the socket."),
					  {.name = "socket", .type = ArgType::Text, .required = true, .description = "Name of the socket."},
					  {.name = "translation", .type = ArgType::Vec3, .description = "Offset from the bone."},
					  {.name = "rotation", .type = ArgType::Vec3, .description = "Rotation from the bone, in radians."},
					  {.name = "scale", .type = ArgType::Vec3, .description = "Scale."},
					  {.name = "bone", .type = ArgType::Text, .description = "Bone followed, empty for the entity."}},
			 .factory = setSocket});
	ioRegistry.add({.name = "entity.rename",
					.description = "Change the tag of an entity.",
					.args = {entitySpec("Entity to rename."),
							 {.name = "name", .type = ArgType::Text, .required = true, .description = "New tag."}},
					.factory = renameEntity});
	ioRegistry.add({.name = "entity.set_transform",
					.description = "Set the local translation, rotation (radians) or scale of an entity.",
					.args = {entitySpec("Entity to move."),
							 {.name = "translation", .type = ArgType::Vec3, .description = "Local translation."},
							 {.name = "rotation", .type = ArgType::Vec3, .description = "Local rotation, in radians."},
							 {.name = "scale", .type = ArgType::Vec3, .description = "Local scale."}},
					.factory = setTransform});
	ioRegistry.add(
			{.name = "nav.set_edge",
			 .description =
					 "Set how one side of a road cell can be crossed (the edge to its neighbour): two ways, exit "
					 "only, enter only or closed. The neighbour cell is updated to agree.",
			 .args = {entitySpec("Tilemap entity."),
					  {.name = "x", .type = ArgType::Integer, .required = true, .description = "Cell column."},
					  {.name = "y", .type = ArgType::Integer, .required = true, .description = "Cell row."},
					  {.name = "side",
					   .type = ArgType::Enum,
					   .required = true,
					   .description = "Side of the cell, towards its neighbour.",
					   .choices = {"east", "south", "west", "north"}},
					  {.name = "state",
					   .type = ArgType::Enum,
					   .required = true,
					   .description = "Movers leave and enter (two_way), only leave (exit_only), only enter "
									  "(enter_only) or neither (closed) the cell by this side.",
					   .choices = {"two_way", "exit_only", "enter_only", "closed"}}},
			 .factory = setNavEdge});
	ioRegistry.add(
			{.name = "nav.set_cell_cost",
			 .description = "Give a cell of the navigation graph its own crossing cost (0 keeps the cost of its tile).",
			 .args = {entitySpec("Tilemap entity."),
					  {.name = "x", .type = ArgType::Integer, .required = true, .description = "Cell column."},
					  {.name = "y", .type = ArgType::Integer, .required = true, .description = "Cell row."},
					  {.name = "cost", .type = ArgType::Number, .required = true, .description = "Cost in cells."}},
			 .factory = setNavCellCost});
	ioRegistry.add({.name = "nav.clear_cell",
					.description = "Remove the navigation exceptions of a cell: its closed sides and its own cost.",
					.args = {entitySpec("Tilemap entity."),
							 {.name = "x", .type = ArgType::Integer, .required = true, .description = "Cell column."},
							 {.name = "y", .type = ArgType::Integer, .required = true, .description = "Cell row."}},
					.factory = clearNavCell});
}

}// namespace owl::nest::commands
