/**
 * @file AssetEditCommands.cpp
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AssetEditCommands.h"

#include "AppContext.h"
#include "CommandRegistry.h"
#include "DocumentCommands.h"

#include <scene/TilemapTerrain.h>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::commands {

FontEditor::~FontEditor() = default;

TilesetEditor::~TilesetEditor() = default;

TilemapEditor::~TilemapEditor() = default;

NodeGraphEditor::~NodeGraphEditor() = default;

namespace {

using data::fonts::CodePointRange;

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto done(const std::filesystem::path& iPath, std::string iDescription) -> CommandResult {
	CommandResult result{.entity = core::UUID{0}, .description = std::move(iDescription), .data = {}};
	result.data.emplace("path", iPath.generic_string());
	return result;
}

auto unchanged() -> unexpected<CommandFailure> { return fail(CommandError::NotApplicable, "nothing changes"); }

auto pathSpec(const char* iExtension) -> ArgSpec {
	return {.name = "path",
			.type = ArgType::Text,
			.required = true,
			.description = std::format("The `{}` file, opened in a tab when it is not.", iExtension),
			.projectPath = true};
}

auto integer(const char* iName, const char* iDescription, const bool iRequired = false) -> ArgSpec {
	return {.name = iName, .type = ArgType::Integer, .required = iRequired, .description = iDescription};
}

auto text(const char* iName, const char* iDescription, const bool iRequired = false) -> ArgSpec {
	return {.name = iName, .type = ArgType::Text, .required = iRequired, .description = iDescription};
}

auto flag(const char* iName, const char* iDescription) -> ArgSpec {
	return {.name = iName, .type = ArgType::Bool, .description = iDescription, .defaultValue = ArgValue{false}};
}

auto real(const char* iName, const char* iDescription) -> ArgSpec {
	return {.name = iName, .type = ArgType::Number, .description = iDescription};
}

auto index(const CommandArgs& iArgs, const char* iName, const size_t iCount) -> expected<size_t, CommandFailure> {
	const auto value = iArgs.get<int64_t>(iName).value_or(-1);
	if (value < 0 || static_cast<size_t>(value) >= iCount)
		return fail(CommandError::InvalidArgument, std::format("no `{}` {}", iName, value));
	return static_cast<size_t>(value);
}

auto number(const CommandArgs& iArgs, const std::string& iName) -> std::optional<float> {
	if (const auto value = iArgs.get<double>(iName); value)
		return static_cast<float>(*value);
	if (const auto value = iArgs.get<int64_t>(iName); value)
		return static_cast<float>(*value);
	return std::nullopt;
}

// --- New assets ---------------------------------------------------------------------------------------------------

// The file a `*.create` command writes: of its extension, absent; its folder is made when missing.
auto newFile(const CommandArgs& iArgs, const std::string_view iExtension)
		-> expected<std::filesystem::path, CommandFailure> {
	std::filesystem::path path{iArgs.getText("path")};
	if (path.extension() != iExtension)
		return fail(CommandError::InvalidArgument, std::format("`path` must end with `{}`", iExtension));
	if (exists(path))
		return fail(CommandError::InvalidArgument, std::format("{} exists already", path.string()));
	std::error_code error;
	if (path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), error);
	return path;
}

// A size argument, at least 1.
auto count(const CommandArgs& iArgs, const char* iName, const int64_t iDefault) -> expected<uint32_t, CommandFailure> {
	const auto value = iArgs.get<int64_t>(iName).value_or(iDefault);
	if (value < 1 || value > 4096)
		return fail(CommandError::InvalidArgument, std::format("`{}` must be 1 to 4096", iName));
	return static_cast<uint32_t>(value);
}

auto createTileset(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto path = newFile(iArgs, scene::Tileset::fileExtension());
	if (!path)
		return unexpected<CommandFailure>{path.error()};
	const auto columns = count(iArgs, "columns", 4);
	const auto rows = count(iArgs, "rows", 4);
	const auto width = count(iArgs, "tile_width", 32);
	const auto height = count(iArgs, "tile_height", 32);
	for (const auto* value: {&columns, &rows, &width, &height})
		if (!*value)
			return unexpected<CommandFailure>{value->error()};
	scene::Tileset tileset;
	tileset.tileWidth = *width;
	tileset.tileHeight = *height;
	tileset.resize(*columns, *rows);
	if (!tileset.saveToFile(*path, path->stem().string()))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path->string()));
	return done(*path, "Create tileset");
}

auto createTilemap(const CommandContext& /*iContext*/, const CommandArgs& iArgs)
		-> expected<CommandResult, CommandFailure> {
	const auto path = newFile(iArgs, scene::TilemapAsset::fileExtension());
	if (!path)
		return unexpected<CommandFailure>{path.error()};
	const auto width = count(iArgs, "width", 16);
	const auto height = count(iArgs, "height", 16);
	if (!width || !height)
		return unexpected<CommandFailure>{(!width ? width : height).error()};
	const auto cellSize = number(iArgs, "cell_size").value_or(1.f);
	if (cellSize <= 0.f)
		return fail(CommandError::InvalidArgument, "`cell_size` must be positive");
	scene::TilemapAsset tilemap;
	tilemap.width = *width;
	tilemap.height = *height;
	tilemap.cellSize = cellSize;
	tilemap.tilesetPath = iArgs.getText("tileset");
	tilemap.addLayer(iArgs.getText("layer", "layer0"));
	if (!tilemap.saveToFile(*path, path->stem().string()))
		return fail(CommandError::NotApplicable, std::format("cannot write {}", path->string()));
	return done(*path, "Create tilemap");
}

// --- Font ---------------------------------------------------------------------------------------------------------

auto fontRunner(auto iEdit) -> CommandSpec::Runner {
	return [edit = iEdit](const CommandContext& iContext,
						  const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		const std::filesystem::path path{iArgs.getText("path")};
		auto* editor = iContext.documents != nullptr ? iContext.documents->openFont(path) : nullptr;
		if (editor == nullptr)
			return fail(CommandError::NotApplicable, std::format("cannot open {} in an editor tab", path.string()));
		const auto before = editor->settings();
		auto description = edit(*editor, iArgs);
		if (!description)
			return unexpected<CommandFailure>{description.error()};
		if (editor->settings() == before)
			return unchanged();
		return done(path, std::move(*description));
	};
}

auto rangeOf(const CommandArgs& iArgs) -> CodePointRange {
	return {.first = static_cast<uint32_t>(std::max<int64_t>(0, iArgs.get<int64_t>("first").value_or(0))),
			.last = static_cast<uint32_t>(std::max<int64_t>(0, iArgs.get<int64_t>("last").value_or(0)))};
}

auto fontAddRange(FontEditor& ioEditor, const CommandArgs& iArgs) -> expected<std::string, CommandFailure> {
	ioEditor.addRange(rangeOf(iArgs));
	return std::string{"Add range"};
}

auto fontSetRange(FontEditor& ioEditor, const CommandArgs& iArgs) -> expected<std::string, CommandFailure> {
	const auto where = index(iArgs, "index", ioEditor.settings().extraRanges.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	ioEditor.setRange(*where, rangeOf(iArgs));
	return std::format("Edit range {}", *where + 1);
}

auto fontRemoveRanges(FontEditor& ioEditor, const CommandArgs& iArgs) -> expected<std::string, CommandFailure> {
	const auto indices = parseIndices(iArgs.getText("indices"));
	if (!indices)
		return fail(CommandError::InvalidArgument, "`indices` must be a list of numbers such as `0, 2`");
	ioEditor.removeRanges({indices->begin(), indices->end()});
	return std::string{"Remove ranges"};
}

// --- Tileset ------------------------------------------------------------------------------------------------------

auto tilesetRunner(auto iEdit) -> CommandSpec::Runner {
	return [edit = iEdit](const CommandContext& iContext,
						  const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		const std::filesystem::path path{iArgs.getText("path")};
		auto* editor = iContext.documents != nullptr ? iContext.documents->openTileset(path) : nullptr;
		if (editor == nullptr)
			return fail(CommandError::NotApplicable, std::format("cannot open {} in an editor tab", path.string()));
		auto changed = edit(*editor, iArgs);
		if (!changed)
			return unexpected<CommandFailure>{changed.error()};
		if (!changed->second)
			return unchanged();
		return done(path, std::move(changed->first));
	};
}

using TilesetResult = expected<std::pair<std::string, bool>, CommandFailure>;

auto setFilter(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	using renderer::gpu::FilterMode;
	const auto name = iArgs.getText("filter");
	FilterMode mode = FilterMode::Linear;
	if (name == "Nearest")
		mode = FilterMode::Nearest;
	else if (name == "PixelArt")
		mode = FilterMode::PixelArt;
	const auto description = std::format("Set filter to {}", name);
	return std::pair{description, ioEditor.edit(description, [mode](scene::Tileset& ioTileset) -> void {
						 ioTileset.filterMode = mode;
						 ioTileset.applyFilterMode();
					 })};
}

auto setKind(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto kind =
			iArgs.getText("kind") == "Isometric" ? scene::Tileset::Kind::Isometric : scene::Tileset::Kind::Orthogonal;
	const auto description = std::format("Set kind to {}", iArgs.getText("kind"));
	return std::pair{description,
					 ioEditor.edit(description, [kind](scene::Tileset& ioTileset) -> void { ioTileset.kind = kind; })};
}

auto addSlopeSet(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto id = static_cast<int>(std::max<int64_t>(0, iArgs.get<int64_t>("id").value_or(0)));
	return std::pair{std::string{"Add slope table"},
					 ioEditor.edit("Add slope table", [id](scene::Tileset& ioTileset) -> void {
						 scene::SlopeSet set;
						 set.id = id;
						 set.tiles[scene::terrain::flatSlope] = id;
						 ioTileset.slopeSets.push_back(set);
					 })};
}

auto removeSlopeSet(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto where = index(iArgs, "index", ioEditor.tileset().slopeSets.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	return std::pair{std::string{"Delete slope table"},
					 ioEditor.edit("Delete slope table", [at = *where](scene::Tileset& ioTileset) -> void {
						 ioTileset.slopeSets.erase(ioTileset.slopeSets.begin() + static_cast<std::ptrdiff_t>(at));
					 })};
}

auto setSlopeSetId(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto where = index(iArgs, "index", ioEditor.tileset().slopeSets.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	const auto id = static_cast<int>(iArgs.get<int64_t>("id").value_or(0));
	return std::pair{std::string{"Set slope table id"},
					 ioEditor.edit("Set slope table id", [at = *where, id](scene::Tileset& ioTileset) -> void {
						 ioTileset.slopeSets[at].id = id;
					 })};
}

auto setSlopeTile(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto where = index(iArgs, "index", ioEditor.tileset().slopeSets.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	const auto slopeIdx = index(iArgs, "slope", scene::terrain::slopeCount);
	if (!slopeIdx)
		return unexpected<CommandFailure>{slopeIdx.error()};
	const auto tile = static_cast<int>(iArgs.get<int64_t>("tile").value_or(-1));
	const bool foundation = iArgs.get<bool>("foundation").value_or(false);
	const char* description = foundation ? "Set foundation tile" : "Set slope tile";
	return std::pair{
			std::string{description},
			ioEditor.edit(description,
						  [at = *where, slope = *slopeIdx, tile, foundation](scene::Tileset& ioTileset) -> void {
							  auto& set = ioTileset.slopeSets[at];
							  (foundation ? set.foundations : set.tiles)[slope] = tile;
						  })};
}

auto setTileConnections(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto tileIdx = index(iArgs, "tile", ioEditor.tileset().tiles.size());
	if (!tileIdx)
		return unexpected<CommandFailure>{tileIdx.error()};
	const auto mask = iArgs.get<int64_t>("connections").value_or(-1);
	if (mask > 15)
		return fail(CommandError::InvalidArgument,
					"`connections` is -1 (no road) or a mask of the four sides, 0 to 15");
	const char* description = mask < 0 ? "Make tile no road" : "Change tile connections";
	return std::pair{std::string{description},
					 ioEditor.edit(description, [tile = *tileIdx, mask](scene::Tileset& ioTileset) -> void {
						 ioTileset.tiles[tile].connections =
								 mask < 0 ? std::optional<uint8_t>{}
										  : std::optional<uint8_t>{static_cast<uint8_t>(mask)};
					 })};
}

// Unsigned integers separated by spaces or commas.
auto parseIndices(std::string iText) -> std::optional<std::vector<uint32_t>> {
	std::ranges::replace(iText, ',', ' ');
	std::vector<uint32_t> values;
	std::istringstream items{iText};
	for (std::string item; items >> item;) {
		uint32_t value = 0;
		if (const auto [end, error] = std::from_chars(item.data(), item.data() + item.size(), value);
			error != std::errc{} || end != item.data() + item.size())
			return std::nullopt;
		values.push_back(value);
	}
	return values;
}

auto tilesFrom(const TilesetEditor& iEditor, const CommandArgs& iArgs)
		-> expected<std::vector<uint32_t>, CommandFailure> {
	const auto tiles = parseIndices(iArgs.getText("tiles"));
	if (!tiles || tiles->empty())
		return fail(CommandError::InvalidArgument, "`tiles` must be tile indices separated by spaces");
	const auto count = iEditor.tileset().tileCount();
	for (const auto tile: *tiles) {
		if (tile >= count)
			return fail(CommandError::InvalidArgument, std::format("no tile {}", tile));
	}
	return *tiles;
}

auto insertTileImages(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto from = index(iArgs, "from", ioEditor.tileset().tileCount());
	if (!from)
		return unexpected<CommandFailure>{from.error()};
	std::vector<std::filesystem::path> images;
	for (auto&& part: iArgs.getText("images") | std::views::split(';')) {
		std::string item{part.begin(), part.end()};
		std::erase_if(item, [](const char iChar) -> bool { return iChar == '\n'; });
		if (const auto first = item.find_first_not_of(' '); first != std::string::npos)
			images.emplace_back(item.substr(first, item.find_last_not_of(' ') - first + 1));
	}
	if (images.empty())
		return fail(CommandError::InvalidArgument, "`images` must be image files or folders separated by `;`");
	return std::pair{images.size() == 1 ? std::format("Set the image of tile {}", *from)
										: std::format("Insert {} tile images", images.size()),
					 ioEditor.insertTileImages(static_cast<uint32_t>(*from), images)};
}

auto clearTiles(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto tiles = tilesFrom(ioEditor, iArgs);
	if (!tiles)
		return unexpected<CommandFailure>{tiles.error()};
	return std::pair{std::string{"Clear tiles"}, ioEditor.clearTiles(*tiles)};
}

auto moveTiles(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto tiles = tilesFrom(ioEditor, iArgs);
	if (!tiles)
		return unexpected<CommandFailure>{tiles.error()};
	const auto offset = static_cast<int32_t>(iArgs.get<int64_t>("offset").value_or(0));
	return std::pair{std::string{"Move tiles"}, ioEditor.moveTiles(*tiles, offset)};
}

auto resizeTilesetGrid(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto& tileset = ioEditor.tileset();
	const auto columns = iArgs.get<int64_t>("columns").value_or(tileset.columns);
	const auto rows = iArgs.get<int64_t>("rows").value_or(tileset.rows);
	if (columns < 1 || rows < 1 || columns > 1024 || rows > 1024)
		return fail(CommandError::InvalidArgument, "`columns` and `rows` go from 1 to 1024");
	if (static_cast<uint32_t>(columns) == tileset.columns && static_cast<uint32_t>(rows) == tileset.rows)
		return std::pair{std::string{}, false};
	ioEditor.resizeGrid(static_cast<uint32_t>(columns), static_cast<uint32_t>(rows));
	return std::pair{std::format("Resize the grid to {}x{}", columns, rows), true};
}

auto setTileSize(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto& tileset = ioEditor.tileset();
	const auto width = iArgs.get<int64_t>("width").value_or(tileset.tileWidth);
	const auto height = iArgs.get<int64_t>("height").value_or(tileset.tileHeight);
	if (width < 1 || height < 1 || width > 1024 || height > 1024)
		return fail(CommandError::InvalidArgument, "`width` and `height` go from 1 to 1024 pixels");
	return std::pair{std::string{"Set tile size"},
					 ioEditor.edit("Set tile size", [width, height](scene::Tileset& ioTileset) -> void {
						 ioTileset.tileWidth = static_cast<uint32_t>(width);
						 ioTileset.tileHeight = static_cast<uint32_t>(height);
						 ioTileset.applyFilterMode();
					 })};
}

auto setTilesetTexture(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto map = iArgs.getText("map");
	using Member = shared<renderer::gpu::Texture2D> scene::Tileset::*;
	Member member = nullptr;
	if (map.empty() || map == "texture")
		member = &scene::Tileset::texture;
	else if (map == "normal")
		member = &scene::Tileset::normalTexture;
	else if (map == "roughness")
		member = &scene::Tileset::roughnessTexture;
	else if (map == "opacity")
		member = &scene::Tileset::opacityTexture;
	else
		return fail(CommandError::InvalidArgument, "`map` is texture, normal, roughness or opacity");
	const auto name = iArgs.getText("texture");
	shared<renderer::gpu::Texture2D> texture;
	if (!name.empty()) {
		texture = renderer::gpu::Texture2D::createFromSerializedForDeserialize(appRenderer(), name);
		if (!texture)
			return fail(CommandError::InvalidArgument, std::format("no texture `{}`", name));
	}
	return std::pair{std::string{"Set texture"},
					 ioEditor.edit("Set texture", [member, &texture](scene::Tileset& ioTileset) -> void {
						 ioTileset.*member = texture;
						 ioTileset.applyFilterMode();
					 })};
}

auto setTileMeta(TilesetEditor& ioEditor, const CommandArgs& iArgs) -> TilesetResult {
	const auto tile = index(iArgs, "tile", ioEditor.tileset().tiles.size());
	if (!tile)
		return unexpected<CommandFailure>{tile.error()};
	auto meta = ioEditor.tileset().tiles[*tile];
	if (iArgs.has("name"))
		meta.name = iArgs.getText("name");
	if (const auto value = iArgs.get<bool>("collidable"); value)
		meta.collidable = *value;
	if (const auto value = number(iArgs, "wall_height"); value)
		meta.wallHeight = std::clamp(*value, 0.f, 8.f);
	if (const auto value = iArgs.get<bool>("transparent"); value)
		meta.transparent = *value;
	const auto description = std::format("Edit tile {}", *tile);
	return std::pair{description, ioEditor.edit(description, [at = *tile, &meta](scene::Tileset& ioTileset) -> void {
						 ioTileset.tiles[at] = meta;
					 })};
}

// --- Tilemap ------------------------------------------------------------------------------------------------------

auto tilemapRunner(auto iEdit) -> CommandSpec::Runner {
	return [edit = iEdit](const CommandContext& iContext,
						  const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		const std::filesystem::path path{iArgs.getText("path")};
		auto* editor = iContext.documents != nullptr ? iContext.documents->openTilemap(path) : nullptr;
		if (editor == nullptr)
			return fail(CommandError::NotApplicable, std::format("cannot open {} in an editor tab", path.string()));
		auto changed = edit(*editor, iArgs);
		if (!changed)
			return unexpected<CommandFailure>{changed.error()};
		if (!changed->second)
			return unchanged();
		return done(path, std::move(changed->first));
	};
}

using TilemapResult = expected<std::pair<std::string, bool>, CommandFailure>;

auto addLayer(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	auto name = iArgs.getText("name");
	if (name.empty())
		name = std::format("layer{}", ioEditor.tilemap().layers.size());
	return std::pair{std::string{"Add layer"}, ioEditor.edit("Add layer", [name](scene::TilemapAsset& ioAsset) -> void {
						 ioAsset.addLayer(name);
					 })};
}

auto renameLayer(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto where = index(iArgs, "index", ioEditor.tilemap().layers.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	return std::pair{std::string{"Rename layer"},
					 ioEditor.edit("Rename layer",
								   [at = *where, name = iArgs.getText("name")](scene::TilemapAsset& ioAsset) -> void {
									   ioAsset.layers[at].name = name;
								   })};
}

auto setLayerVisible(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto where = index(iArgs, "index", ioEditor.tilemap().layers.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	const bool visible = iArgs.get<bool>("visible").value_or(true);
	return std::pair{
			std::string{"Toggle layer visibility"},
			ioEditor.edit("Toggle layer visibility", [at = *where, visible](scene::TilemapAsset& ioAsset) -> void {
				ioAsset.layers[at].visible = visible;
			})};
}

auto setLayerParallax(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto where = index(iArgs, "index", ioEditor.tilemap().layers.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	const auto current = ioEditor.tilemap().layers[*where].parallax;
	const float x = std::clamp(number(iArgs, "x").value_or(current.x()), 0.f, 4.f);
	const float y = std::clamp(number(iArgs, "y").value_or(current.y()), 0.f, 4.f);
	return std::pair{std::string{"Set layer parallax"},
					 ioEditor.edit("Set layer parallax", [at = *where, x, y](scene::TilemapAsset& ioAsset) -> void {
						 ioAsset.layers[at].parallax = math::vec2{x, y};
					 })};
}

auto removeLayer(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto where = index(iArgs, "index", ioEditor.tilemap().layers.size());
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	return std::pair{std::string{"Delete layer"},
					 ioEditor.edit("Delete layer", [at = *where](scene::TilemapAsset& ioAsset) -> void {
						 ioAsset.layers.erase(ioAsset.layers.begin() + static_cast<std::ptrdiff_t>(at));
					 })};
}

auto moveLayer(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto count = ioEditor.tilemap().layers.size();
	const auto where = index(iArgs, "index", count);
	if (!where)
		return unexpected<CommandFailure>{where.error()};
	const bool down = iArgs.get<bool>("down").value_or(false);
	if ((down && *where + 1 >= count) || (!down && *where == 0))
		return unchanged();
	const char* description = down ? "Move layer down" : "Move layer up";
	return std::pair{std::string{description},
					 ioEditor.edit(description, [at = *where, down](scene::TilemapAsset& ioAsset) -> void {
						 std::swap(ioAsset.layers[at], ioAsset.layers[down ? at + 1 : at - 1]);
					 })};
}

auto setTilemapTileset(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const std::filesystem::path tileset{iArgs.getText("tileset")};
	const char* description = tileset.empty() ? "Clear tileset" : "Set tileset";
	return std::pair{std::string{description},
					 ioEditor.edit(description, [tileset](scene::TilemapAsset& ioAsset) -> void {
						 ioAsset.tilesetPath = tileset;
						 ioAsset.tileset.reset();
					 })};
}


// Cells written `layer x y terrain [overlay [flags]]`, several separated by `;`.
auto parseCells(const std::string& iText) -> std::optional<std::vector<CellWrite>> {
	std::vector<CellWrite> cells;
	std::istringstream items{iText};
	for (std::string item; std::getline(items, item, ';');) {
		if (item.find_first_not_of(" \t") == std::string::npos)
			continue;
		std::istringstream fields{item};
		int64_t layer = 0;
		int64_t x = 0;
		int64_t y = 0;
		int64_t terrain = 0;
		if (!(fields >> layer >> x >> y >> terrain) || layer < 0 || x < 0 || y < 0 ||
			terrain < scene::component::g_EmptyTileIndex || terrain > scene::component::g_MaxTileIndex)
			return std::nullopt;
		int64_t overlay = scene::component::g_EmptyTileIndex;
		int64_t flags = 0;
		if (fields >> overlay)
			std::ignore = static_cast<bool>(fields >> flags);
		if (overlay < scene::component::g_EmptyTileIndex || overlay > scene::component::g_MaxTileIndex || flags < 0 ||
			flags > 255)
			return std::nullopt;
		cells.push_back({.layer = static_cast<uint32_t>(layer),
						 .x = static_cast<uint32_t>(x),
						 .y = static_cast<uint32_t>(y),
						 .cell = {.terrain = static_cast<int32_t>(terrain),
								  .overlay = static_cast<int32_t>(overlay),
								  .flags = static_cast<uint8_t>(flags)}});
	}
	if (cells.empty())
		return std::nullopt;
	return cells;
}

auto setCells(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto cells = parseCells(iArgs.getText("cells"));
	if (!cells)
		return fail(CommandError::InvalidArgument,
					"`cells` must be `layer x y terrain [overlay [flags]]` items separated by `;`");
	const auto& asset = ioEditor.tilemap();
	for (const auto& cell: *cells) {
		if (cell.layer >= asset.layers.size() || cell.x >= asset.width || cell.y >= asset.height)
			return fail(CommandError::InvalidArgument,
						std::format("no cell {} {} on layer {}", cell.x, cell.y, cell.layer));
	}
	auto description = iArgs.getText("description");
	if (description.empty())
		description = "Paint tiles";
	return std::pair{description, ioEditor.writeCells(description, *cells)};
}

auto setCornerHeights(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	std::vector<CornerWrite> corners;
	std::istringstream items{iArgs.getText("corners")};
	const auto& asset = ioEditor.tilemap();
	for (std::string item; std::getline(items, item, ';');) {
		if (item.find_first_not_of(" \t") == std::string::npos)
			continue;
		std::istringstream fields{item};
		int64_t x = 0;
		int64_t y = 0;
		int64_t height = 0;
		if (!(fields >> x >> y >> height) || x < 0 || y < 0 || x > asset.width || y > asset.height || height < 0 ||
			height > scene::TilemapAsset::maxCornerHeight)
			return fail(CommandError::InvalidArgument,
						std::format("`corners` must be `x y height` items separated by `;`, x up to {}, y up to {}, "
									"height up to {}",
									asset.width, asset.height, scene::TilemapAsset::maxCornerHeight));
		corners.push_back(
				{.x = static_cast<uint32_t>(x), .y = static_cast<uint32_t>(y), .height = static_cast<uint8_t>(height)});
	}
	if (corners.empty())
		return fail(CommandError::InvalidArgument, "`corners` is empty");
	auto description = iArgs.getText("description");
	if (description.empty())
		description = "Terraform";
	return std::pair{description, ioEditor.setCornerHeights(description, corners)};
}

auto resizeTilemap(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto& asset = ioEditor.tilemap();
	const auto width = iArgs.get<int64_t>("width").value_or(asset.width);
	const auto height = iArgs.get<int64_t>("height").value_or(asset.height);
	if (width < 1 || height < 1 || width > scene::TilemapAsset::maxGridSide ||
		height > scene::TilemapAsset::maxGridSide)
		return fail(CommandError::InvalidArgument,
					std::format("`width` and `height` go from 1 to {}", scene::TilemapAsset::maxGridSide));
	return std::pair{std::string{"Resize grid"},
					 ioEditor.edit("Resize grid", [width, height](scene::TilemapAsset& ioAsset) -> void {
						 ioAsset.resize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
					 })};
}

auto setCellSize(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto size = number(iArgs, "size");
	if (!size || *size <= 0.f)
		return fail(CommandError::InvalidArgument, "`size` must be positive");
	return std::pair{
			std::string{"Set cell size"},
			ioEditor.edit("Set cell size", [value = std::max(0.0001f, *size)](scene::TilemapAsset& ioAsset) -> void {
				ioAsset.cellSize = value;
			})};
}

auto cellsOf(const CommandArgs& iArgs, const char* iName, const math::vec2ui& iDefault) -> math::vec2ui {
	const auto value = iArgs.get<math::vec2>(iName);
	if (!value)
		return iDefault;
	return {static_cast<uint32_t>(std::max(0.f, value->x())), static_cast<uint32_t>(std::max(0.f, value->y()))};
}

auto setGenerator(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	const auto& current = ioEditor.tilemap().generator;
	if (iArgs.get<bool>("remove").value_or(false)) {
		if (!current)
			return std::pair{std::string{}, false};
		ioEditor.setGenerator(std::nullopt);
		return std::pair{std::string{"Remove the generator"}, true};
	}
	auto generator = current.value_or(scene::TilemapGenerator{});
	if (iArgs.has("graph"))
		generator.graphPath = iArgs.getText("graph");
	if (const auto seed = iArgs.get<int64_t>("seed"); seed && *seed >= 0)
		generator.seed = static_cast<uint64_t>(*seed);
	if (const auto layer = iArgs.get<int64_t>("layer"); layer && *layer >= 0)
		generator.layer = static_cast<uint32_t>(*layer);
	generator.origin = cellsOf(iArgs, "origin", generator.origin);
	generator.size = cellsOf(iArgs, "size", generator.size);
	if (current == generator)
		return std::pair{std::string{}, false};
	ioEditor.setGenerator(generator);
	return std::pair{std::string{"Change the generator"}, true};
}

auto generateTilemap(TilemapEditor& ioEditor, const CommandArgs& iArgs) -> TilemapResult {
	if (!ioEditor.tilemap().generator)
		return fail(CommandError::NotApplicable, "the tilemap has no generator");
	std::optional<uint64_t> seed;
	if (const auto value = iArgs.get<int64_t>("seed"); value && *value >= 0)
		seed = static_cast<uint64_t>(*value);
	return std::pair{std::string{"Generate from the graph"}, ioEditor.generate(seed)};
}

// --- Node graph ---------------------------------------------------------------------------------------------------

#if OWL_WITH_GUI
auto linkOf(const CommandArgs& iArgs) -> std::optional<core::UUID> {
	const auto value = iArgs.getText("link");
	uint64_t id = 0;
	if (const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), id);
		error != std::errc{} || end != value.data() + value.size())
		return std::nullopt;
	return core::UUID{id};
}

// Points written `x,y; x,y`.
auto parsePoints(const std::string_view iText) -> std::optional<std::vector<math::vec2f>> {
	std::vector<math::vec2f> points;
	for (const auto part: iText | std::views::split(';')) {
		const std::string_view item{part.begin(), part.end()};
		if (item.find_first_not_of(' ') == std::string_view::npos)
			continue;
		const auto comma = item.find(',');
		if (comma == std::string_view::npos)
			return std::nullopt;
		const auto trim = [](std::string_view iValue) -> std::string_view {
			while (!iValue.empty() && iValue.front() == ' ') iValue.remove_prefix(1);
			while (!iValue.empty() && iValue.back() == ' ') iValue.remove_suffix(1);
			return iValue;
		};
		const auto x = trim(item.substr(0, comma));
		const auto y = trim(item.substr(comma + 1));
		float px = 0.f;
		float py = 0.f;
		if (std::from_chars(x.data(), x.data() + x.size(), px).ec != std::errc{} ||
			std::from_chars(y.data(), y.data() + y.size(), py).ec != std::errc{})
			return std::nullopt;
		points.emplace_back(px, py);
	}
	return points;
}

auto nodeGraphRunner(const bool iColor) -> CommandSpec::Runner {
	return [iColor](const CommandContext& iContext,
					const CommandArgs& iArgs) -> expected<CommandResult, CommandFailure> {
		const std::filesystem::path path{iArgs.getText("path")};
		auto* editor = iContext.documents != nullptr ? iContext.documents->openNodeGraph(path) : nullptr;
		if (editor == nullptr)
			return fail(CommandError::NotApplicable, std::format("cannot open {} in an editor tab", path.string()));
		const auto link = linkOf(iArgs);
		if (!link || editor->graph().findLink(*link) == nullptr)
			return fail(CommandError::InvalidArgument, std::format("no link `{}`", iArgs.getText("link")));
		if (iColor) {
			if (!editor->setLinkColor(*link, iArgs.getText("color")))
				return unchanged();
			return done(path, "Set link colour");
		}
		const auto points = parsePoints(iArgs.getText("points"));
		if (!points)
			return fail(CommandError::InvalidArgument, "`points` must be written `x,y; x,y`");
		if (!editor->setLinkWaypoints(*link, *points))
			return unchanged();
		return done(path, "Set link waypoints");
	};
}
#else
// The node graphs are documents of the GUI module: without it the commands exist and refuse.
auto nodeGraphRunner(const bool /*iColor*/) -> CommandSpec::Runner {
	return [](const CommandContext& /*iContext*/,
			  const CommandArgs& /*iArgs*/) -> expected<CommandResult, CommandFailure> {
		return fail(CommandError::NotApplicable, "the node graphs need the GUI module");
	};
}
#endif

}// namespace

void addAssetEditCommands(CommandRegistry& ioRegistry) {
	const auto add = [&ioRegistry](const char* iName, const char* iDescription, std::vector<ArgSpec> iArgs,
								   CommandSpec::Runner iRunner) -> void {
		ioRegistry.add({.name = iName,
						.description = iDescription,
						.args = std::move(iArgs),
						.factory = {},
						.run = std::move(iRunner),
						.allowedInPlay = true,
						.needsScene = false});
	};
	const auto withPath = [](const char* iExtension, std::vector<ArgSpec> iArgs) -> std::vector<ArgSpec> {
		iArgs.insert(iArgs.begin(), pathSpec(iExtension));
		return iArgs;
	};
	const char* font = "`.ttf`, `.otf` or `.owlfont`";
	add("font.add_range", "Add an extra code point range to the charset of a font.",
		withPath(font, {integer("first", "First code point.", true), integer("last", "Last code point.", true)}),
		fontRunner(fontAddRange));
	add("font.set_range", "Replace an extra code point range of a font.",
		withPath(font, {integer("index", "Index of the range, from 0.", true),
						integer("first", "First code point.", true), integer("last", "Last code point.", true)}),
		fontRunner(fontSetRange));
	add("font.remove_ranges", "Remove extra code point ranges of a font.",
		withPath(font, {text("indices", "Indices of the ranges, such as `0, 2`.", true)}),
		fontRunner(fontRemoveRanges));

	const char* tileset = "`.owltileset`";
	const auto newPath = [](const char* iExtension) -> ArgSpec {
		return {.name = "path",
				.type = ArgType::Text,
				.required = true,
				.description = std::format("File to write ({}, must not exist).", iExtension),
				.projectPath = true};
	};
	add("tileset.create", "Create an empty `.owltileset` tileset: its grid and its tile size, no texture yet.",
		{newPath(tileset), integer("columns", "Columns of tiles (4 when absent)."),
		 integer("rows", "Rows of tiles (4 when absent)."),
		 integer("tile_width", "Width of a tile in texture pixels (32 when absent)."),
		 integer("tile_height", "Height of a tile in texture pixels (32 when absent).")},
		createTileset);
	add("tileset.set_filter", "Set the texture filter of a tileset.",
		withPath(tileset, {{.name = "filter",
							.type = ArgType::Enum,
							.required = true,
							.description = "Linear, Nearest or PixelArt.",
							.choices = {"Linear", "Nearest", "PixelArt"}}}),
		tilesetRunner(setFilter));
	add("tileset.set_kind", "Set the kind of a tileset: square tiles or isometric diamonds.",
		withPath(tileset, {{.name = "kind",
							.type = ArgType::Enum,
							.required = true,
							.description = "Orthogonal or Isometric.",
							.choices = {"Orthogonal", "Isometric"}}}),
		tilesetRunner(setKind));
	add("tileset.add_slope_set", "Add a terrain slope table to an isometric tileset.",
		withPath(tileset, {integer("id", "Terrain or overlay id the table is for.")}), tilesetRunner(addSlopeSet));
	add("tileset.remove_slope_set", "Remove a terrain slope table.",
		withPath(tileset, {integer("index", "Index of the table, from 0.", true)}), tilesetRunner(removeSlopeSet));
	add("tileset.set_slope_set_id", "Set the terrain id of a slope table.",
		withPath(tileset, {integer("index", "Index of the table, from 0.", true), integer("id", "Terrain id.", true)}),
		tilesetRunner(setSlopeSetId));
	add("tileset.set_slope_tile", "Set the tile drawn on a slope by a table, or its foundation tile.",
		withPath(tileset, {integer("index", "Index of the table, from 0.", true),
						   integer("slope", "Slope number, from 0.", true),
						   integer("tile", "Tile index, -1 for the flat tile (none for a foundation).", true),
						   flag("foundation", "Set the foundation tile instead of the terrain tile.")}),
		tilesetRunner(setSlopeTile));
	add("tileset.set_tile_connections", "Make a tile a road joining the given sides, or no road.",
		withPath(tileset, {integer("tile", "Index of the tile, from 0.", true),
						   integer("connections", "Mask of the joined sides (0 to 15), -1 for no road.", true)}),
		tilesetRunner(setTileConnections));
	add("tileset.insert_tile_images", "Compose images into the atlas from a slot on; a folder brings its images.",
		withPath(tileset, {integer("from", "First slot written, from 0.", true),
						   text("images", "Image files or folders, separated by `;`.", true)}),
		tilesetRunner(insertTileImages));
	add("tileset.clear_tiles", "Clear the pixels and the metadata of tiles.",
		withPath(tileset, {text("tiles", "Tile indices separated by spaces.", true)}), tilesetRunner(clearTiles));
	add("tileset.move_tiles", "Move tiles by an offset in the grid, pixels and metadata.",
		withPath(tileset, {text("tiles", "Tile indices separated by spaces.", true),
						   integer("offset", "Signed number of slots.", true)}),
		tilesetRunner(moveTiles));
	add("tileset.resize_grid", "Resize the grid of a tileset; each tile keeps its column and row.",
		withPath(tileset, {integer("columns", "Columns, 1 to 1024."), integer("rows", "Rows, 1 to 1024.")}),
		tilesetRunner(resizeTilesetGrid));
	add("tileset.set_tile_size", "Set the size of the tiles of a tileset, in pixels.",
		withPath(tileset, {integer("width", "Width, 1 to 1024."), integer("height", "Height, 1 to 1024.")}),
		tilesetRunner(setTileSize));
	add("tileset.set_texture",
		"Set or clear a texture of a tileset: the atlas or its normal, roughness or opacity map.",
		withPath(tileset, {text("map", "texture (default), normal, roughness or opacity."),
						   text("texture", "The texture, empty to clear.")}),
		tilesetRunner(setTilesetTexture));
	add("tileset.set_tile_meta", "Set the metadata of a tile; absent fields are kept.",
		withPath(tileset,
				 {integer("tile", "Index of the tile, from 0.", true),
				  text("name", "Name of the tile."),
				  {.name = "collidable", .type = ArgType::Bool, .description = "Solid for the physics."},
				  real("wall_height", "Raycast wall height in cells, 0 to 8."),
				  {.name = "transparent", .type = ArgType::Bool, .description = "Seen through by the raycast."}}),
		tilesetRunner(setTileMeta));

	const char* tilemap = "`.owltilemap`";
	add("tilemap.add_layer", "Add a layer at the top of a tilemap.",
		withPath(tilemap, {text("name", "Name of the layer.")}), tilemapRunner(addLayer));
	add("tilemap.rename_layer", "Rename a layer of a tilemap.",
		withPath(tilemap, {integer("index", "Index of the layer, from 0.", true), text("name", "New name.", true)}),
		tilemapRunner(renameLayer));
	add("tilemap.set_layer_visible", "Show or hide a layer of a tilemap.",
		withPath(tilemap,
				 {integer("index", "Index of the layer, from 0.", true),
				  {.name = "visible", .type = ArgType::Bool, .required = true, .description = "Shown or not."}}),
		tilemapRunner(setLayerVisible));
	add("tilemap.set_layer_parallax", "Set the parallax factor of a layer of a tilemap; absent axes are kept.",
		withPath(tilemap, {integer("index", "Index of the layer, from 0.", true),
						   real("x", "Horizontal factor, 0 to 4."), real("y", "Vertical factor, 0 to 4.")}),
		tilemapRunner(setLayerParallax));
	add("tilemap.remove_layer", "Delete a layer of a tilemap.",
		withPath(tilemap, {integer("index", "Index of the layer, from 0.", true)}), tilemapRunner(removeLayer));
	add("tilemap.move_layer", "Move a layer of a tilemap one place up or down.",
		withPath(tilemap,
				 {integer("index", "Index of the layer, from 0.", true), flag("down", "Move down instead of up.")}),
		tilemapRunner(moveLayer));
	add("tilemap.create", "Create an empty `.owltilemap` tilemap with one layer.",
		{newPath(tilemap), integer("width", "Columns of cells (16 when absent)."),
		 integer("height", "Rows of cells (16 when absent)."), real("cell_size", "Size of a cell in world units (1)."),
		 text("layer", "Name of its layer (`layer0` when absent)."),
		 text("tileset", "Its `.owltileset`, relative to an asset folder.")},
		createTilemap);
	add("tilemap.set_tileset", "Set the tileset of a tilemap, or clear it with an empty path.",
		withPath(tilemap, {text("tileset", "The `.owltileset` file, empty to clear.")}),
		tilemapRunner(setTilemapTileset));
	add("tilemap.set_cells", "Write cells of a tilemap (paint, erase, overlay, flags), one undo entry.",
		withPath(tilemap, {text("cells",
								"Cells as `layer x y terrain [overlay [flags]]`, tile -1 for none, several "
								"separated by `;`.",
								true),
						   text("description", "Label of the undo entry.")}),
		tilemapRunner(setCells));
	add("tilemap.set_corner_heights", "Set corner heights of an isometric tilemap as given, one undo entry.",
		withPath(tilemap, {text("corners", "Corners as `x y height`, several separated by `;`.", true),
						   text("description", "Label of the undo entry.")}),
		tilemapRunner(setCornerHeights));
	add("tilemap.resize", "Resize the grid of a tilemap; the content is kept.",
		withPath(tilemap, {integer("width", "Columns of cells."), integer("height", "Rows of cells.")}),
		tilemapRunner(resizeTilemap));
	add("tilemap.set_cell_size", "Set the side of a cell of a tilemap, in world units.",
		withPath(tilemap,
				 {{.name = "size", .type = ArgType::Number, .required = true, .description = "Side, above 0."}}),
		tilemapRunner(setCellSize));
	add("tilemap.set_generator", "Add, change or remove the procedural generator of a tilemap; absent fields are kept.",
		withPath(tilemap, {text("graph", "The `.owlpcg` graph."),
						   integer("seed", "Seed of the generation."),
						   integer("layer", "Layer written."),
						   {.name = "origin", .type = ArgType::Vec2, .description = "Top-left cell of the region."},
						   {.name = "size", .type = ArgType::Vec2, .description = "Size of the region, 0 to the end."},
						   flag("remove", "Remove the generator.")}),
		tilemapRunner(setGenerator));
	add("tilemap.generate", "Fill the region of the generator of a tilemap from its graph.",
		withPath(tilemap, {integer("seed", "New seed kept in the generator; absent keeps the seed.")}),
		tilemapRunner(generateTilemap));

	const char* flow = "`.owlflow`";
	add("nodegraph.set_link_waypoints", "Replace the waypoints of a link of a node graph.",
		withPath(flow, {text("link", "Id of the link.", true), text("points", "Waypoints written `x,y; x,y`.", true)}),
		nodeGraphRunner(false));
	add("nodegraph.set_link_color", "Recolour a link of a node graph.",
		withPath(flow, {text("link", "Id of the link.", true), text("color", "Colour name, empty for the default.")}),
		nodeGraphRunner(true));
}

}// namespace owl::nest::commands
