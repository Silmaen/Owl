/**
 * @file HeadlessDocuments.cpp
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "HeadlessDocuments.h"
#include "AppContext.h"

#include "core/Log.h"

#include <platform/AtomicFile.h>
#include <platform/FileUtils.h>
#include <scene/pcg/PcgTilemap.h>

#include <filesystem>
#include <functional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::nest::session {

namespace {

// Width of a glyph of the canvas text without a font, as the editor measures it without a window.
constexpr float g_glyphWidth = 7.f;

}// namespace

HeadlessDocuments::HeadlessDocuments() = default;

HeadlessDocuments::~HeadlessDocuments() = default;

void HeadlessDocuments::setProjectDirectory(const std::filesystem::path& iProject) {
	if (iProject == m_project)
		return;
	m_project = iProject;
	m_sequences.clear();
	m_scripts.clear();
	m_tilemaps.clear();
	m_tilesets.clear();
}

auto HeadlessDocuments::resolve(const std::filesystem::path& iPath) const -> std::filesystem::path {
	const auto path = iPath.is_relative() && !m_project.empty() ? m_project / iPath : iPath;
	return std::filesystem::weakly_canonical(std::filesystem::absolute(path));
}

auto HeadlessDocuments::openSoundCue(const std::filesystem::path& /*iPath*/) -> commands::SoundCueEditor* {
	return nullptr;
}

auto HeadlessDocuments::openLocalisation(const std::filesystem::path& /*iPath*/) -> commands::LocalisationEditor* {
	return nullptr;
}

auto HeadlessDocuments::openDataTable(const std::filesystem::path& /*iPath*/) -> commands::DataTableEditor* {
	return nullptr;
}

auto HeadlessDocuments::openDialogue(const std::filesystem::path& /*iPath*/) -> commands::DialogueEditor* {
	return nullptr;
}

auto HeadlessDocuments::openSequence(const std::filesystem::path& iPath) -> commands::SequenceEditor* {
	const auto path = resolve(iPath);
	if (const auto found = m_sequences.find(path); found != m_sequences.end())
		return &found->second;
	auto loaded = data::sequence::Sequence::loadFile(path);
	if (!loaded)
		return nullptr;
	return &m_sequences.try_emplace(path, path, std::move(*loaded)).first->second;
}

auto HeadlessDocuments::openBehaviourTree(const std::filesystem::path& /*iPath*/) -> commands::BehaviourTreeEditor* {
	return nullptr;
}

auto HeadlessDocuments::openVisualScript(const std::filesystem::path& iPath) -> commands::VisualScriptEditor* {
	const auto path = resolve(iPath);
	if (const auto found = m_scripts.find(path); found != m_scripts.end())
		return &found->second;
	if (!std::filesystem::exists(path))
		return nullptr;
	auto loaded = script::visual::deserialize(platform::fileToString(path), path.string());
	if (!loaded)
		return nullptr;
	return &m_scripts.try_emplace(path, path, std::move(*loaded)).first->second;
}

auto HeadlessDocuments::openHudTheme(const std::filesystem::path& /*iPath*/) -> commands::HudThemeEditor* {
	return nullptr;
}

auto HeadlessDocuments::openMaterial(const std::filesystem::path& /*iPath*/) -> commands::MaterialEditor* {
	return nullptr;
}

auto HeadlessDocuments::openTilemap(const std::filesystem::path& iPath) -> commands::TilemapEditor* {
	const auto path = resolve(iPath);
	if (const auto found = m_tilemaps.find(path); found != m_tilemaps.end())
		return &found->second;
	scene::TilemapAsset asset;
	if (!std::filesystem::exists(path) || !asset.loadFromFile(path))
		return nullptr;
	return &m_tilemaps.try_emplace(path, path, std::move(asset)).first->second;
}

auto HeadlessDocuments::openTileset(const std::filesystem::path& iPath) -> commands::TilesetEditor* {
	const auto path = resolve(iPath);
	if (const auto found = m_tilesets.find(path); found != m_tilesets.end())
		return &found->second;
	scene::Tileset tileset;
	if (!std::filesystem::exists(path) || !tileset.loadFromFile(appRenderer(), path))
		return nullptr;
	return &m_tilesets.try_emplace(path, path, std::move(tileset)).first->second;
}

HeadlessDocuments::TilesetFile::TilesetFile(std::filesystem::path iPath, scene::Tileset iTileset)
	: m_path{std::move(iPath)}, m_tileset{std::move(iTileset)} {}

auto HeadlessDocuments::TilesetFile::edit(const std::string& /*iDescription*/,
										  const std::function<void(scene::Tileset&)>& iMutate) -> bool {
	const auto before = m_tileset.serializeToString();
	iMutate(m_tileset);
	if (m_tileset.serializeToString() == before)
		return false;
	if (m_tileset.saveToFile(m_path, m_path.stem().string()))
		return true;
	OWL_WARN("HeadlessDocuments: Cannot write '{}'.", m_path.string())
	return false;
}

auto HeadlessDocuments::TilesetFile::insertTileImages(const uint32_t /*iFrom*/,
													  const std::vector<std::filesystem::path>& /*iImages*/) -> bool {
	OWL_WARN("HeadlessDocuments: The atlas of '{}' is composed in the editor only.", m_path.string())
	return false;
}

auto HeadlessDocuments::TilesetFile::clearTiles(const std::vector<uint32_t>& /*iTiles*/) -> bool {
	OWL_WARN("HeadlessDocuments: The atlas of '{}' is composed in the editor only.", m_path.string())
	return false;
}

auto HeadlessDocuments::TilesetFile::moveTiles(const std::vector<uint32_t>& /*iTiles*/, const int32_t /*iOffset*/)
		-> bool {
	OWL_WARN("HeadlessDocuments: The atlas of '{}' is composed in the editor only.", m_path.string())
	return false;
}

void HeadlessDocuments::TilesetFile::resizeGrid(const uint32_t /*iColumns*/, const uint32_t /*iRows*/){
		OWL_WARN("HeadlessDocuments: The atlas of '{}' is composed in the editor only.", m_path.string())}

HeadlessDocuments::SequenceFile::SequenceFile(std::filesystem::path iPath, data::sequence::Sequence iSequence)
	: m_path{std::move(iPath)}, m_sequence{std::move(iSequence)} {}

auto HeadlessDocuments::SequenceFile::apply(data::sequence::Sequence iNext, const std::string& /*iDescription*/,
											const bool /*iMerge*/) -> bool {
	if (iNext.serializeToString() == m_sequence.serializeToString())
		return false;
	if (!iNext.saveToFile(m_path)) {
		OWL_WARN("HeadlessDocuments: Cannot write '{}'.", m_path.string())
		return false;
	}
	m_sequence = std::move(iNext);
	return true;
}

HeadlessDocuments::ScriptFile::ScriptFile(std::filesystem::path iPath, script::visual::VisualScript iScript)
	: m_path{std::move(iPath)}, m_script{std::move(iScript)} {}

auto HeadlessDocuments::ScriptFile::applyGraph(script::visual::VisualScript iNext, const std::string& /*iDescription*/,
											   const bool /*iMerge*/) -> bool {
	const auto text = script::visual::serialize(iNext);
	if (text == script::visual::serialize(m_script))
		return false;
	if (const auto written = platform::writeFileAtomic(m_path, text); !written) {
		OWL_WARN("HeadlessDocuments: Cannot write '{}': {}.", m_path.string(), platform::describe(written.error()))
		return false;
	}
	m_script = std::move(iNext);
	return true;
}

auto HeadlessDocuments::ScriptFile::measureText(const std::string_view iText) const -> float {
	return g_glyphWidth * static_cast<float>(iText.size());
}

HeadlessDocuments::TilemapFile::TilemapFile(std::filesystem::path iPath, scene::TilemapAsset iAsset)
	: m_path{std::move(iPath)}, m_asset{std::move(iAsset)} {}

auto HeadlessDocuments::TilemapFile::write() const -> bool {
	if (m_asset.saveToFile(m_path, m_path.stem().string()))
		return true;
	OWL_WARN("HeadlessDocuments: Cannot write '{}'.", m_path.string())
	return false;
}

auto HeadlessDocuments::TilemapFile::edit(const std::string& /*iDescription*/,
										  const std::function<void(scene::TilemapAsset&)>& iMutate) -> bool {
	const scene::TilemapAsset before = m_asset;
	iMutate(m_asset);
	if (before.hasSameContent(m_asset))
		return false;
	return write();
}

auto HeadlessDocuments::TilemapFile::writeCells(const std::string& /*iDescription*/,
												const std::span<const commands::CellWrite> iCells) -> bool {
	bool changed = false;
	for (const auto& cell: iCells) {
		if (cell.layer >= m_asset.layers.size() || cell.x >= m_asset.width || cell.y >= m_asset.height)
			continue;
		auto& layer = m_asset.layers[cell.layer];
		if (layer.getCell(cell.x, cell.y) != cell.cell)
			changed = layer.setCell(cell.x, cell.y, cell.cell) || changed;
	}
	return changed && write();
}

auto HeadlessDocuments::TilemapFile::setCornerHeights(const std::string& /*iDescription*/,
													  const std::span<const commands::CornerWrite> iCorners) -> bool {
	std::vector<scene::CornerHeightChange> changes;
	for (const auto& corner: iCorners) {
		if (corner.x > m_asset.width || corner.y > m_asset.height)
			continue;
		if (const auto before = m_asset.getCornerHeight(corner.x, corner.y); before != corner.height)
			changes.push_back(
					{.index = corner.y * (m_asset.width + 1) + corner.x, .before = before, .after = corner.height});
	}
	if (changes.empty())
		return false;
	m_asset.applyCornerChanges(changes, false);
	return write();
}

void HeadlessDocuments::TilemapFile::setGenerator(const std::optional<scene::TilemapGenerator>& iGenerator) {
	if (m_asset.generator == iGenerator)
		return;
	m_asset.generator = iGenerator;
	std::ignore = write();
}

auto HeadlessDocuments::TilemapFile::generate(const std::optional<uint64_t> iSeed) -> bool {
	if (!m_asset.generator)
		return false;
	const auto graph = scene::pcg::loadGraphAsset(m_asset.generator->graphPath);
	if (!graph) {
		OWL_WARN("HeadlessDocuments: Cannot read the graph '{}'.", m_asset.generator->graphPath.string())
		return false;
	}
	if (iSeed)
		m_asset.generator->seed = *iSeed;
	const auto written = scene::pcg::generateTilemap(*graph, m_asset, *m_asset.generator);
	return written.has_value() && *written > 0 && write();
}

}// namespace owl::nest::session
