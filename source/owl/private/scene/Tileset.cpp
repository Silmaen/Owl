/**
 * @file Tileset.cpp
 * @author Silmaen
 * @date 02/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/FormatVersionYaml.h"
#include "core/YamlEmitter.h"
#include "platform/AtomicFile.h"
#include "scene/Tileset.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {
constexpr std::array<core::MigrationStep, 0> g_tilesetMigrations{};
constexpr core::DocumentFormat g_tilesetFormat{.name = "Tileset", .migrations = g_tilesetMigrations};

void emitSlopeRow(core::YamlEmitter& ioEmitter, const char* iKey,
				  const std::array<int32_t, terrain::slopeCount>& iRow) {
	ioEmitter << core::yaml::Key << iKey << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
	for (const int32_t tile: iRow) ioEmitter << tile;
	ioEmitter << core::yaml::EndSeq;
}

void emitSlopeSets(core::YamlEmitter& ioEmitter, const std::vector<SlopeSet>& iSets) {
	if (iSets.empty())
		return;
	ioEmitter << core::yaml::Key << "slopes" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& set: iSets) {
		ioEmitter << core::yaml::BeginMap << core::yaml::Key << "id" << core::yaml::Value << set.id;
		emitSlopeRow(ioEmitter, "tiles", set.tiles);
		if (std::ranges::any_of(set.foundations, [](const int32_t iTile) -> bool { return iTile >= 0; }))
			emitSlopeRow(ioEmitter, "foundations", set.foundations);
		ioEmitter << core::yaml::EndMap;
	}
	ioEmitter << core::yaml::EndSeq;
}

void readSlopeRow(const core::YamlNode& iNode, std::array<int32_t, terrain::slopeCount>& oRow) {
	if (!iNode || !iNode.isSequence())
		return;
	for (size_t i = 0; i < std::min<size_t>(iNode.size(), terrain::slopeCount); ++i)
		oRow[i] = std::max(-1, iNode[i].as<int32_t>());
}

void readSlopeSets(const core::YamlNode& iNode, std::vector<SlopeSet>& oSets) {
	if (!iNode || !iNode.isSequence())
		return;
	for (const auto entry: iNode) {
		if (!entry.isMap() || !entry["id"])
			continue;
		SlopeSet set;
		set.id = entry["id"].as<int32_t>();
		readSlopeRow(entry["tiles"], set.tiles);
		readSlopeRow(entry["foundations"], set.foundations);
		oSets.push_back(set);
	}
}

auto readTileMeta(const core::YamlNode& iEntry) -> TileMeta {
	TileMeta meta;
	if (iEntry["collidable"])
		meta.collidable = iEntry["collidable"].as<bool>();
	if (iEntry["name"])
		meta.name = iEntry["name"].as<std::string>();
	if (iEntry["wallHeight"])
		meta.wallHeight = std::clamp(iEntry["wallHeight"].as<float>(), 0.f, 8.f);
	if (iEntry["transparent"])
		meta.transparent = iEntry["transparent"].as<bool>();
	if (const auto connections = iEntry["connections"]; connections && connections.isSequence()) {
		uint8_t mask = 0;
		for (const auto side: connections) {
			if (const auto direction = nav::parseDirection(side.as<std::string>()); direction.has_value())
				mask = static_cast<uint8_t>(mask | nav::directionBit(*direction));
		}
		meta.connections = mask;
	}
	return meta;
}

void readTileMetas(const core::YamlNode& iTiles, std::vector<TileMeta>& ioTiles) {
	if (!iTiles || !iTiles.isSequence())
		return;
	for (const auto entry: iTiles) {
		if (!entry.isMap() || !entry["index"])
			continue;
		const auto idx = entry["index"].as<uint32_t>();
		if (idx >= ioTiles.size())
			continue;
		ioTiles[idx] = readTileMeta(entry);
	}
}

void readTextures(renderer::Renderer& ioRenderer, const core::YamlNode& iRoot, Tileset& ioTileset) {
	for (auto [key, map]:
		 {std::pair{"texture", &ioTileset.texture}, std::pair{"normalTexture", &ioTileset.normalTexture},
		  std::pair{"roughnessTexture", &ioTileset.roughnessTexture},
		  std::pair{"opacityTexture", &ioTileset.opacityTexture}}) {
		if (iRoot[key])
			*map = renderer::gpu::Texture2D::createFromSerializedForDeserialize(ioRenderer,
																				iRoot[key].as<std::string>());
	}
}

// A grid of 1024x1024 tiles, a 16384-pixel atlas at 16 pixels per tile; beyond it a file is refused.
constexpr uint64_t g_maxTiles = uint64_t{1} << 20u;

void readGrid(const core::YamlNode& iRoot, Tileset& ioTileset) {
	if (iRoot["tileWidth"])
		ioTileset.tileWidth = std::max(1u, iRoot["tileWidth"].as<uint32_t>());
	if (iRoot["tileHeight"])
		ioTileset.tileHeight = std::max(1u, iRoot["tileHeight"].as<uint32_t>());
	if (iRoot["columns"])
		ioTileset.columns = std::max(1u, iRoot["columns"].as<uint32_t>());
	if (iRoot["rows"])
		ioTileset.rows = std::max(1u, iRoot["rows"].as<uint32_t>());
}

}// namespace

auto Tileset::format() -> const core::DocumentFormat& { return g_tilesetFormat; }

namespace {
constexpr auto g_FullAtlasUv = std::array<math::vec2, 4>{math::vec2{0.f, 0.f}, math::vec2{1.f, 0.f},
														 math::vec2{1.f, 1.f}, math::vec2{0.f, 1.f}};

const TileMeta g_DefaultTileMeta{};

}// namespace

void Tileset::resize(const uint32_t iColumns, const uint32_t iRows) {
	columns = std::max(1u, iColumns);
	rows = std::max(1u, iRows);
	tiles.assign(static_cast<size_t>(columns) * rows, TileMeta{});
}

void Tileset::addRow() {
	rows++;
	tiles.resize(static_cast<size_t>(columns) * rows);
}

void Tileset::removeRow() {
	if (rows <= 1)
		return;
	rows--;
	tiles.resize(static_cast<size_t>(columns) * rows);
}

void Tileset::addColumn() {
	const uint32_t newCols = columns + 1;
	std::vector<TileMeta> next(static_cast<size_t>(newCols) * rows);
	for (uint32_t r = 0; r < rows; ++r) {
		for (uint32_t c = 0; c < columns; ++c) {
			const size_t src = static_cast<size_t>(r) * columns + c;
			if (src < tiles.size())
				next[static_cast<size_t>(r) * newCols + c] = std::move(tiles[src]);
		}
	}
	columns = newCols;
	tiles = std::move(next);
}

void Tileset::removeColumn() {
	if (columns <= 1)
		return;
	const uint32_t newCols = columns - 1;
	std::vector<TileMeta> next(static_cast<size_t>(newCols) * rows);
	for (uint32_t r = 0; r < rows; ++r) {
		for (uint32_t c = 0; c < newCols; ++c) {
			const size_t src = static_cast<size_t>(r) * columns + c;
			if (src < tiles.size())
				next[static_cast<size_t>(r) * newCols + c] = std::move(tiles[src]);
		}
	}
	columns = newCols;
	tiles = std::move(next);
}

void Tileset::swapTiles(const uint32_t iLhs, const uint32_t iRhs) {
	if (iLhs == iRhs)
		return;
	if (iLhs >= tiles.size() || iRhs >= tiles.size())
		return;
	std::swap(tiles[iLhs], tiles[iRhs]);
}

auto Tileset::getTileUv(const uint32_t iIndex) const -> std::array<math::vec2, 4> {
	const uint32_t total = tileCount();
	if (total == 0 || iIndex >= total)
		return g_FullAtlasUv;
	const uint32_t col = iIndex % columns;
	const uint32_t row = iIndex / columns;
	const float atlasW = static_cast<float>(columns) * static_cast<float>(std::max(1u, tileWidth));
	const float atlasH = static_cast<float>(rows) * static_cast<float>(std::max(1u, tileHeight));
	const float halfU = 0.5f / atlasW;
	const float halfV = 0.5f / atlasH;
	const float u0 = static_cast<float>(col) / static_cast<float>(columns) + halfU;
	const float u1 = static_cast<float>(col + 1) / static_cast<float>(columns) - halfU;
	const float v0 = 1.f - static_cast<float>(row + 1) / static_cast<float>(rows) + halfV;
	const float v1 = 1.f - static_cast<float>(row) / static_cast<float>(rows) - halfV;
	return {math::vec2{u0, v0}, math::vec2{u1, v0}, math::vec2{u1, v1}, math::vec2{u0, v1}};
}

auto Tileset::getTileMeta(const uint32_t iIndex) const -> const TileMeta& {
	if (iIndex >= tiles.size())
		return g_DefaultTileMeta;
	return tiles[iIndex];
}

auto Tileset::isCollidable(const uint32_t iIndex) const -> bool { return getTileMeta(iIndex).collidable; }

auto Tileset::findSlopeSet(const int32_t iId) const -> const SlopeSet* {
	const auto found = std::ranges::find(slopeSets, iId, &SlopeSet::id);
	return found == slopeSets.end() ? nullptr : &*found;
}

auto Tileset::resolveTile(const int32_t iId, const uint8_t iSlope, const bool iFoundation) const -> int32_t {
	const auto* set = findSlopeSet(iId);
	if (set == nullptr || iSlope >= terrain::slopeCount)
		return iId;
	if (iFoundation && set->foundations[iSlope] >= 0)
		return set->foundations[iSlope];
	if (set->tiles[iSlope] >= 0)
		return set->tiles[iSlope];
	if (set->tiles[terrain::flatSlope] >= 0)
		return set->tiles[terrain::flatSlope];
	return iId;
}

void Tileset::applyFilterMode() const {
	for (const auto& map: {texture, normalTexture, roughnessTexture, opacityTexture}) {
		if (!map)
			continue;
		if (filterMode != renderer::gpu::FilterMode::PixelArt)
			map->setFilterMode(filterMode);
		else if (map->getSpecification().atlasCell != math::vec2ui{tileWidth, tileHeight})
			std::ignore = map->setPixelArtCells({tileWidth, tileHeight});
	}
}

auto Tileset::serializeToString(const std::string_view iName) const -> std::string {
	core::YamlEmitter emitter;
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "Tileset" << core::yaml::Value << std::string{iName};
	core::emitFormatVersion(emitter, g_tilesetFormat);
	if (texture)
		emitter << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	if (normalTexture)
		emitter << core::yaml::Key << "normalTexture" << core::yaml::Value << normalTexture->getSerializeString();
	if (roughnessTexture)
		emitter << core::yaml::Key << "roughnessTexture" << core::yaml::Value << roughnessTexture->getSerializeString();
	if (opacityTexture)
		emitter << core::yaml::Key << "opacityTexture" << core::yaml::Value << opacityTexture->getSerializeString();
	emitter << core::yaml::Key << "tileWidth" << core::yaml::Value << tileWidth;
	emitter << core::yaml::Key << "tileHeight" << core::yaml::Value << tileHeight;
	emitter << core::yaml::Key << "columns" << core::yaml::Value << columns;
	emitter << core::yaml::Key << "rows" << core::yaml::Value << rows;
	if (filterMode != renderer::gpu::FilterMode::Linear)
		emitter << core::yaml::Key << "filterMode" << core::yaml::Value
				<< std::string{magic_enum::enum_name(filterMode)};
	if (kind == Kind::Isometric)
		emitter << core::yaml::Key << "kind" << core::yaml::Value << "Isometric";
	emitSlopeSets(emitter, slopeSets);

	// Sparse: emit only the entries that differ from the default.
	const uint32_t total = tileCount();
	const auto count = static_cast<std::vector<TileMeta>::difference_type>(std::min<size_t>(tiles.size(), total));
	const auto isSpecial = [](const TileMeta& m) -> bool {
		return m.collidable || !m.name.empty() || m.transparent || m.wallHeight != 1.f || m.connections.has_value();
	};
	if (std::any_of(tiles.begin(), tiles.begin() + count, isSpecial)) {
		emitter << core::yaml::Key << "tiles" << core::yaml::Value << core::yaml::BeginSeq;
		for (uint32_t i = 0; i < total && i < tiles.size(); ++i) {
			const auto& meta = tiles[i];
			if (!isSpecial(meta))
				continue;
			emitter << core::yaml::BeginMap;
			emitter << core::yaml::Key << "index" << core::yaml::Value << i;
			if (meta.collidable)
				emitter << core::yaml::Key << "collidable" << core::yaml::Value << true;
			if (!meta.name.empty())
				emitter << core::yaml::Key << "name" << core::yaml::Value << meta.name;
			if (meta.wallHeight != 1.f)
				emitter << core::yaml::Key << "wallHeight" << core::yaml::Value << meta.wallHeight;
			if (meta.transparent)
				emitter << core::yaml::Key << "transparent" << core::yaml::Value << true;
			if (meta.connections.has_value()) {
				emitter << core::yaml::Key << "connections" << core::yaml::Value << core::yaml::Flow
						<< core::yaml::BeginSeq;
				for (const auto direction: nav::directions) {
					if ((*meta.connections & nav::directionBit(direction)) != 0)
						emitter << nav::directionNames[static_cast<size_t>(direction)];
				}
				emitter << core::yaml::EndSeq;
			}
			emitter << core::yaml::EndMap;
		}
		emitter << core::yaml::EndSeq;
	}

	emitter << core::yaml::EndMap;
	return std::string{emitter.str()};
}

auto Tileset::deserializeFromString(renderer::Renderer& ioRenderer, const std::string_view iYaml) -> bool {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("Tileset: Failed to parse YAML: {}.", e.what())
		return false;
	}
	const auto root = rootDocument->getEditableRoot();
	if (!root || !root.isMap() || !root["Tileset"]) {
		OWL_CORE_WARN("Tileset: Document is not a tileset.")
		return false;
	}
	if (!core::upgradeYamlDocument(g_tilesetFormat, root, "<buffer>")) {
		OWL_CORE_ERROR("Tileset: Document cannot be read.")
		return false;
	}
	Tileset parsed;
	try {
		if (const auto fm = root["filterMode"]; fm && fm.isScalar())
			parsed.filterMode = magic_enum::enum_cast<renderer::gpu::FilterMode>(fm.as<std::string>())
										.value_or(renderer::gpu::FilterMode::Linear);
		if (const auto kindNode = root["kind"]; kindNode && kindNode.isScalar())
			parsed.kind = kindNode.as<std::string>() == "Isometric" ? Kind::Isometric : Kind::Orthogonal;
		readGrid(root, parsed);
		// In 64 bits: a 32-bit size_t (wasm32) wraps 65536x65536 to zero.
		if (static_cast<uint64_t>(parsed.columns) * parsed.rows > g_maxTiles) {
			OWL_CORE_ERROR("Tileset: {}x{} tiles exceed the limit of {}.", parsed.columns, parsed.rows, g_maxTiles)
			return false;
		}
		readTextures(ioRenderer, root, parsed);
		parsed.applyFilterMode();
		parsed.tiles.assign(static_cast<size_t>(parsed.columns) * parsed.rows, TileMeta{});
		readTileMetas(root["tiles"], parsed.tiles);
		readSlopeSets(root["slopes"], parsed.slopeSets);
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("Tileset: Invalid value: {}.", e.what())
		return false;
	}
	*this = std::move(parsed);
	return true;
}

auto Tileset::saveToFile(const std::filesystem::path& iPath, const std::string_view iName) const -> bool {
	const auto displayName = iName.empty() ? iPath.stem().string() : std::string{iName};
	if (const auto written = platform::writeFileAtomic(iPath, serializeToString(displayName)); !written) {
		OWL_CORE_ERROR("Tileset: Failed to write '{}': {}.", iPath.string(), describe(written.error()))
		return false;
	}
	return true;
}

auto Tileset::loadFromFile(renderer::Renderer& ioRenderer, const std::filesystem::path& iPath) -> bool {
	std::ifstream in(iPath, std::ios::binary);
	if (!in.is_open()) {
		OWL_CORE_ERROR("Tileset: Failed to open '{}' for reading.", iPath.string())
		return false;
	}
	std::stringstream buffer;
	buffer << in.rdbuf();
	return deserializeFromString(ioRenderer, buffer.str());
}

}// namespace owl::scene
