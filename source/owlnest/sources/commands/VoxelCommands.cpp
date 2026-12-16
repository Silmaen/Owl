/**
 * @file VoxelCommands.cpp
 * @author Silmaen
 * @date 12/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "VoxelCommands.h"

#include "CommandRegistry.h"
#include "CommandSupport.h"

#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/VoxelWorld.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <sstream>
#include <string_view>
#include <tuple>
#include <utility>

namespace owl::nest::commands {

VoxelEditCommand::VoxelEditCommand(const core::UUID iEntityUuid, std::vector<VoxelBlockEdit> iEdits,
								   std::string iDescription)
	: m_entityUuid{iEntityUuid}, m_edits{std::move(iEdits)}, m_description{std::move(iDescription)} {
	m_selectAfterUndo = m_entityUuid;
	m_selectAfterRedo = m_entityUuid;
}

void VoxelEditCommand::apply(scene::Scene& ioScene, const bool iUseAfter) const {
	const auto entity = ioScene.findEntityByUUID(m_entityUuid);
	if (!entity || !entity.hasComponent<scene::component::VoxelWorld>())
		return;
	auto& voxelWorld = entity.getComponent<scene::component::VoxelWorld>();
	const auto applyOne = [&](const VoxelBlockEdit& iEdit) -> void {
		std::ignore = voxelWorld.editBlock(iEdit.coord, iUseAfter ? iEdit.after : iEdit.before,
										   iUseAfter ? iEdit.afterMeta : iEdit.beforeMeta);
	};
	if (iUseAfter) {
		for (const auto& edit: m_edits) applyOne(edit);
	} else {
		for (const auto& edit: std::views::reverse(m_edits)) applyOne(edit);
	}
}

void VoxelEditCommand::undo(scene::Scene& ioScene) { apply(ioScene, /*iUseAfter=*/false); }

void VoxelEditCommand::redo(scene::Scene& ioScene) { apply(ioScene, /*iUseAfter=*/true); }

auto VoxelEditCommand::description() const -> std::string { return m_description; }

auto VoxelEditCommand::mergeWith(const SceneUndoCommand& iOther) -> bool {
	const auto* other = dynamic_cast<const VoxelEditCommand*>(&iOther);
	if (other == nullptr || other->m_entityUuid != m_entityUuid)
		return false;
	m_edits.insert(m_edits.end(), other->m_edits.begin(), other->m_edits.end());
	return true;
}

auto VoxelEditCommand::typeId() const -> size_t {
	const size_t typeHash = std::hash<std::string_view>{}("VoxelEdit");
	return typeHash ^ std::hash<uint64_t>{}(static_cast<uint64_t>(m_entityUuid));
}

namespace {

// One block written by `voxel.set_blocks`: its coordinates, its id and its packed metadata.
struct BlockWrite {
	math::vec3i coord;
	data::voxel::BlockId id = 0;
	data::voxel::PackedMeta meta = data::voxel::g_DefaultMeta;
};

// Blocks written `x y z id [meta]`, several separated by `;`.
auto parseBlocks(const std::string& iText) -> std::optional<std::vector<BlockWrite>> {
	std::vector<BlockWrite> blocks;
	std::istringstream items{iText};
	for (std::string item; std::getline(items, item, ';');) {
		if (item.find_first_not_of(" \t") == std::string::npos)
			continue;
		std::istringstream fields{item};
		int32_t x = 0;
		int32_t y = 0;
		int32_t z = 0;
		int32_t id = 0;
		int32_t meta = 0;
		if (!(fields >> x >> y >> z >> id) || id < 0 || id > std::numeric_limits<data::voxel::BlockId>::max())
			return std::nullopt;
		if (!(fields >> meta))
			meta = data::voxel::g_DefaultMeta;
		if (meta < 0 || meta > std::numeric_limits<data::voxel::PackedMeta>::max())
			return std::nullopt;
		blocks.push_back({.coord = {x, y, z},
						  .id = static_cast<data::voxel::BlockId>(id),
						  .meta = static_cast<data::voxel::PackedMeta>(meta)});
	}
	if (blocks.empty())
		return std::nullopt;
	return blocks;
}

auto setBlocks(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = entityArg(*ioScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!entity->hasComponent<scene::component::VoxelWorld>())
		return fail(CommandError::NotApplicable, std::format("`{}` has no Voxel World", entity->getName()));
	const auto blocks = parseBlocks(iArgs.getText("blocks"));
	if (!blocks)
		return fail(CommandError::InvalidArgument, "`blocks` must be `x y z id [meta]` items separated by `;`");
	const auto& world = entity->getComponent<scene::component::VoxelWorld>().world;
	std::vector<VoxelBlockEdit> edits;
	for (const auto& block: *blocks) {
		const auto before = world.getBlock(block.coord);
		const auto beforeMeta = world.getMeta(block.coord);
		if (before != block.id || beforeMeta != block.meta)
			edits.push_back({.coord = block.coord,
							 .before = before,
							 .after = block.id,
							 .beforeMeta = beforeMeta,
							 .afterMeta = block.meta});
	}
	if (edits.empty())
		return fail(CommandError::NotApplicable, "no block changes");
	return PreparedCommand{
			.command = mkUniq<VoxelEditCommand>(entity->getUUID(), std::move(edits), iArgs.getText("description")),
			.applied = false,
			.entity = entity->getUUID()};
}

}// namespace

void addVoxelCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add({.name = "voxel.set_blocks",
					.description = "Write blocks of a Voxel World (paint, erase, stamp), one undo entry.",
					.args = {entitySpec("Entity carrying the Voxel World."),
							 {.name = "blocks",
							  .type = ArgType::Text,
							  .required = true,
							  .description = "Blocks as `x y z id [meta]` (world coordinates, block id, packed "
											 "metadata), several separated by `;`."},
							 {.name = "description",
							  .type = ArgType::Text,
							  .description = "Label of the undo entry.",
							  .defaultValue = std::string{"Edit voxels"}}},
					.factory = setBlocks});
}

}// namespace owl::nest::commands
