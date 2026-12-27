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
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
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

// Most blocks one `voxel.fill` writes.
constexpr int64_t g_maxFillBlocks = int64_t{1} << 21;

auto voxelEntity(const shared<scene::Scene>& iScene, const CommandArgs& iArgs)
		-> expected<scene::Entity, CommandFailure> {
	const auto entity = entityArg(*iScene, iArgs, "entity");
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	if (!entity->hasComponent<scene::component::VoxelWorld>())
		return fail(CommandError::NotApplicable, std::format("`{}` has no Voxel World", entity->getName()));
	return *entity;
}

// A block given by its id or its name in the palette; `air` and 0 erase.
auto blockArg(const data::voxel::BlockRegistry& iRegistry, const std::string& iText)
		-> expected<data::voxel::BlockId, CommandFailure> {
	if (iText == "air")
		return data::voxel::g_AirBlock;
	if (const auto id = iRegistry.findByName(iText); id)
		return *id;
	uint32_t value = 0;
	if (const auto [end, error] = std::from_chars(iText.data(), iText.data() + iText.size(), value);
		error == std::errc{} && end == iText.data() + iText.size() && value < iRegistry.count())
		return static_cast<data::voxel::BlockId>(value);
	return fail(CommandError::InvalidArgument, std::format("no block `{}` in the palette", iText));
}

auto toBlock(const math::vec3& iPoint) -> math::vec3i {
	return {static_cast<int32_t>(std::lround(iPoint.x())), static_cast<int32_t>(std::lround(iPoint.y())),
			static_cast<int32_t>(std::lround(iPoint.z()))};
}

auto fillBlocks(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = voxelEntity(ioScene, iArgs);
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto& voxelWorld = entity->getComponent<scene::component::VoxelWorld>();
	const auto block = blockArg(voxelWorld.registry, iArgs.getText("block"));
	if (!block)
		return unexpected<CommandFailure>{block.error()};
	const auto meta = iArgs.get<int64_t>("meta").value_or(data::voxel::g_DefaultMeta);
	if (meta < 0 || meta > std::numeric_limits<data::voxel::PackedMeta>::max())
		return fail(CommandError::InvalidArgument, "`meta` is out of range");
	const auto first = toBlock(iArgs.get<math::vec3>("from").value_or(math::vec3{}));
	const auto last = toBlock(iArgs.get<math::vec3>("to").value_or(math::vec3{}));
	const math::vec3i low{std::min(first.x(), last.x()), std::min(first.y(), last.y()), std::min(first.z(), last.z())};
	const math::vec3i high{std::max(first.x(), last.x()), std::max(first.y(), last.y()), std::max(first.z(), last.z())};
	const int64_t volume =
			(int64_t{high.x()} - low.x() + 1) * (int64_t{high.y()} - low.y() + 1) * (int64_t{high.z()} - low.z() + 1);
	if (volume > g_maxFillBlocks)
		return fail(CommandError::InvalidArgument,
					std::format("the box holds {} blocks, more than {}", volume, g_maxFillBlocks));
	const bool hollow = iArgs.getBool("hollow");
	const auto packed = static_cast<data::voxel::PackedMeta>(meta);
	std::vector<VoxelBlockEdit> edits;
	for (int32_t x = low.x(); x <= high.x(); ++x) {
		for (int32_t y = low.y(); y <= high.y(); ++y) {
			for (int32_t z = low.z(); z <= high.z(); ++z) {
				const bool shell =
						x == low.x() || x == high.x() || y == low.y() || y == high.y() || z == low.z() || z == high.z();
				if (hollow && !shell)
					continue;
				const math::vec3i coord{x, y, z};
				const auto before = voxelWorld.world.getBlock(coord);
				const auto beforeMeta = voxelWorld.world.getMeta(coord);
				if (before != *block || beforeMeta != packed)
					edits.push_back({.coord = coord,
									 .before = before,
									 .after = *block,
									 .beforeMeta = beforeMeta,
									 .afterMeta = packed});
			}
		}
	}
	if (edits.empty())
		return fail(CommandError::NotApplicable, "no block changes");
	const auto count = static_cast<int64_t>(edits.size());
	return PreparedCommand{
			.command = mkUniq<VoxelEditCommand>(entity->getUUID(), std::move(edits), iArgs.getText("description")),
			.applied = false,
			.entity = entity->getUUID(),
			.data = {{"count", count}}};
}

// Six face tiles `XNeg XPos YNeg YPos ZNeg ZPos`, or one for every face.
auto parseFaces(const std::string& iText) -> std::optional<std::array<uint16_t, data::voxel::g_FaceCount>> {
	std::vector<uint16_t> tiles;
	std::istringstream fields{iText};
	for (int32_t tile = 0; fields >> tile;) {
		if (tile < 0 || tile > std::numeric_limits<uint16_t>::max())
			return std::nullopt;
		tiles.push_back(static_cast<uint16_t>(tile));
	}
	if (!fields.eof() || (tiles.size() != 1 && tiles.size() != data::voxel::g_FaceCount))
		return std::nullopt;
	std::array<uint16_t, data::voxel::g_FaceCount> faces{};
	for (size_t face = 0; face < faces.size(); ++face) faces[face] = tiles.size() == 1 ? tiles[0] : tiles[face];
	return faces;
}

auto sameType(const data::voxel::BlockType& iA, const data::voxel::BlockType& iB) -> bool {
	return iA.name == iB.name && iA.renderKind == iB.renderKind && iA.solid == iB.solid &&
		   iA.breakable == iB.breakable && iA.faceTextures == iB.faceTextures && iA.surface == iB.surface;
}

auto setBlockType(const shared<scene::Scene>& ioScene, const CommandArgs& iArgs) -> Prepared {
	const auto entity = voxelEntity(ioScene, iArgs);
	if (!entity)
		return unexpected<CommandFailure>{entity.error()};
	const auto name = iArgs.getText("name");
	if (name.empty() || name == "air")
		return fail(CommandError::InvalidArgument, "`name` must name a block other than air");
	const auto& registry = entity->getComponent<scene::component::VoxelWorld>().registry;
	const auto existing = registry.findByName(name);
	auto type = existing ? registry.get(*existing) : data::voxel::BlockType{};
	type.name = name;
	if (iArgs.has("faces")) {
		const auto faces = parseFaces(iArgs.getText("faces"));
		if (!faces)
			return fail(CommandError::InvalidArgument, "`faces` must be one tile index or six");
		type.faceTextures = *faces;
	}
	if (const auto render = iArgs.getText("render"); render == "transparent")
		type.renderKind = data::voxel::BlockRenderKind::Transparent;
	else if (render == "water")
		type.renderKind = data::voxel::BlockRenderKind::Water;
	else if (render == "cutout")
		type.renderKind = data::voxel::BlockRenderKind::Cutout;
	else if (render == "opaque")
		type.renderKind = data::voxel::BlockRenderKind::Opaque;
	if (iArgs.has("solid"))
		type.solid = iArgs.getBool("solid");
	if (iArgs.has("breakable"))
		type.breakable = iArgs.getBool("breakable");
	const auto unit = [&iArgs](const char* iName, float& ioValue) -> void {
		if (const auto value = iArgs.get<double>(iName); value)
			ioValue = std::clamp(static_cast<float>(*value), 0.f, 1.f);
	};
	unit("metallic", type.surface.metallic);
	unit("roughness", type.surface.roughness);
	if (const auto emissive = iArgs.get<double>("emissive"); emissive)
		type.surface.emissive = std::clamp(static_cast<float>(*emissive), 0.f, data::voxel::g_MaxBlockLuminance);
	if (existing && sameType(registry.get(*existing), type))
		return fail(CommandError::NotApplicable, "the block is already so");
	int64_t id = existing ? *existing : static_cast<int64_t>(registry.count());
	auto prepared = modifyEntity(ioScene, *entity, std::format("{} block {}", existing ? "Edit" : "Add", name),
								 [&](scene::Entity& ioEntity) -> void {
									 auto& blocks = ioEntity.getComponent<scene::component::VoxelWorld>().registry;
									 if (existing)
										 std::ignore = blocks.setBlock(*existing, type);
									 else
										 id = blocks.registerBlock(type);
								 });
	if (prepared)
		prepared->data = {{"id", id}};
	return prepared;
}

}// namespace

void addVoxelCommands(CommandRegistry& ioRegistry) {
	ioRegistry.add(
			{.name = "voxel.fill",
			 .description = "Fill a box of a Voxel World with one block, or erase it with `air`, as one undo entry.",
			 .args = {entitySpec("Entity carrying the Voxel World."),
					  {.name = "from", .type = ArgType::Vec3, .required = true, .description = "One corner block."},
					  {.name = "to", .type = ArgType::Vec3, .required = true, .description = "The opposite corner."},
					  {.name = "block",
					   .type = ArgType::Text,
					   .required = true,
					   .description = "Block written: its name in the palette, its id, or `air` to erase."},
					  {.name = "meta",
					   .type = ArgType::Integer,
					   .description = "Packed metadata (orientation, state) of the blocks written."},
					  {.name = "hollow",
					   .type = ArgType::Bool,
					   .description = "Only the shell of the box (walls, floor and ceiling).",
					   .defaultValue = false},
					  {.name = "description",
					   .type = ArgType::Text,
					   .description = "Label of the undo entry.",
					   .defaultValue = std::string{"Fill voxels"}}},
			 .factory = fillBlocks});
	ioRegistry.add(
			{.name = "voxel.set_block_type",
			 .description = "Add a block to the palette of a Voxel World, or change the one of that name.",
			 .args = {entitySpec("Entity carrying the Voxel World."),
					  {.name = "name", .type = ArgType::Text, .required = true, .description = "Name of the block."},
					  {.name = "faces",
					   .type = ArgType::Text,
					   .description = "Tile of the atlas on every face, or six (`XNeg XPos YNeg YPos ZNeg ZPos`)."},
					  {.name = "render",
					   .type = ArgType::Enum,
					   .description = "How it is drawn (opaque when added).",
					   .choices = {"opaque", "transparent", "water", "cutout"}},
					  {.name = "solid", .type = ArgType::Bool, .description = "Whether it collides (yes when added)."},
					  {.name = "breakable",
					   .type = ArgType::Bool,
					   .description = "Whether a player breaks it (yes when added)."},
					  {.name = "metallic", .type = ArgType::Number, .description = "Metalness, 0 to 1."},
					  {.name = "roughness", .type = ArgType::Number, .description = "Roughness, 0 to 1."},
					  {.name = "emissive", .type = ArgType::Number, .description = "Glow, cd/m²."}},
			 .factory = setBlockType});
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
