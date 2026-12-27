/**
 * @file HeadlessDocuments.h
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../commands/AssetEditCommands.h"
#include "../commands/DataTableCommands.h"
#include "../commands/DocumentCommands.h"
#include "../commands/PcgGraphCommands.h"
#include "../commands/SequenceCommands.h"
#include "../commands/VisualScriptCommands.h"

#include <data/sequence/Sequence.h>
#include <scene/TilemapAsset.h>
#include <scene/Tileset.h>
#include <script/visual/VisualScript.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest::session {

/**
 * @brief
 *  The documents a headless session edits: sequences and visual scripts, each change written to its file at once.
 *
 * The other documents of the editor need its window: their commands are refused without one.
 */
class HeadlessDocuments final : public commands::DocumentHost {
public:
	/**
	 * @brief
	 *  Constructor.
	 */
	HeadlessDocuments();

	HeadlessDocuments(const HeadlessDocuments&) = delete;

	HeadlessDocuments(HeadlessDocuments&&) = delete;

	auto operator=(const HeadlessDocuments&) -> HeadlessDocuments& = delete;

	auto operator=(HeadlessDocuments&&) -> HeadlessDocuments& = delete;

	/**
	 * @brief
	 *  Destructor.
	 */
	~HeadlessDocuments() override;

	/**
	 * @brief
	 *  Set the folder the relative paths are read from.
	 * @param[in] iProject The folder of the project, empty for the working directory.
	 */
	void setProjectDirectory(const std::filesystem::path& iProject);

	/**
	 * @brief
	 *  Not available without a window.
	 * @return Nothing.
	 */
	auto openSoundCue(const std::filesystem::path& iPath) -> commands::SoundCueEditor* override;

	/**
	 * @brief
	 *  Not available without a window.
	 * @return Nothing.
	 */
	auto openLocalisation(const std::filesystem::path& iPath) -> commands::LocalisationEditor* override;

	/**
	 * @brief
	 *  A data table, read from its file at the first call and written back at each change.
	 * @param[in] iPath The `.owltable` file, relative to the project or absolute.
	 * @return Its editor; null when the file cannot be read.
	 */
	auto openDataTable(const std::filesystem::path& iPath) -> commands::DataTableEditor* override;

	/**
	 * @brief
	 *  Not available without a window.
	 * @return Nothing.
	 */
	auto openDialogue(const std::filesystem::path& iPath) -> commands::DialogueEditor* override;

	/**
	 * @brief
	 *  Open a sequence file.
	 * @param[in] iPath The `.owlseq` file, relative to the project or absolute.
	 * @return Its editor, or nothing when it cannot be read.
	 */
	auto openSequence(const std::filesystem::path& iPath) -> commands::SequenceEditor* override;

	/**
	 * @brief
	 *  Not available without a window.
	 * @return Nothing.
	 */
	auto openBehaviourTree(const std::filesystem::path& iPath) -> commands::BehaviourTreeEditor* override;

	/**
	 * @brief
	 *  Open a visual script file.
	 * @param[in] iPath The `.owlvs` file, relative to the project or absolute.
	 * @return Its editor, or nothing when it cannot be read.
	 */
	auto openVisualScript(const std::filesystem::path& iPath) -> commands::VisualScriptEditor* override;

	/**
	 * @brief
	 *  Not available without a window.
	 * @return Nothing.
	 */
	auto openHudTheme(const std::filesystem::path& iPath) -> commands::HudThemeEditor* override;

	/**
	 * @brief
	 *  Not available without a window.
	 * @return Nothing.
	 */
	auto openMaterial(const std::filesystem::path& iPath) -> commands::MaterialEditor* override;

	/**
	 * @brief
	 *  A tilemap, read from its file at the first call and written back at each change.
	 * @param[in] iPath The `.owltilemap` file, relative to the project or absolute.
	 * @return Its editor; null when the file cannot be read.
	 */
	auto openTilemap(const std::filesystem::path& iPath) -> commands::TilemapEditor* override;

	/**
	 * @brief
	 *  The tileset of a file, loaded at the first edit; its edits write the file (no atlas composition).
	 * @param[in] iPath The `.owltileset` file.
	 * @return Its editor, or null when the file cannot be read.
	 */
	auto openTileset(const std::filesystem::path& iPath) -> commands::TilesetEditor* override;

	/**
	 * @brief
	 *  A PCG graph, read from its file at the first call and written back at each change.
	 * @param[in] iPath The `.owlpcg` file, relative to the project or absolute.
	 * @return Its editor; null when the file cannot be read.
	 */
	auto openPcgGraph(const std::filesystem::path& iPath) -> commands::PcgGraphEditor* override;

private:
	/// A sequence file and its content.
	class SequenceFile final : public commands::SequenceEditor {
	public:
		SequenceFile(std::filesystem::path iPath, data::sequence::Sequence iSequence);
		[[nodiscard]] auto sequence() const -> const data::sequence::Sequence& override { return m_sequence; }
		auto apply(data::sequence::Sequence iNext, const std::string& iDescription, bool iMerge) -> bool override;

	private:
		/// The file.
		std::filesystem::path m_path;
		/// Its content.
		data::sequence::Sequence m_sequence;
	};

	/// A visual script file and its graph.
	class ScriptFile final : public commands::VisualScriptEditor {
	public:
		ScriptFile(std::filesystem::path iPath, script::visual::VisualScript iScript);
		[[nodiscard]] auto visualScript() const -> const script::visual::VisualScript& override { return m_script; }
		auto applyGraph(script::visual::VisualScript iNext, const std::string& iDescription, bool iMerge)
				-> bool override;
		[[nodiscard]] auto measureText(std::string_view iText) const -> float override;

	private:
		/// The file.
		std::filesystem::path m_path;
		/// Its graph.
		script::visual::VisualScript m_script;
	};

	/// A data table file and its content.
	class TableFile final : public commands::DataTableEditor {
	public:
		TableFile(std::filesystem::path iPath, data::table::DataTable iTable);
		[[nodiscard]] auto table() const -> const data::table::DataTable& override { return m_table; }
		auto addRow(const std::string& iKey, size_t iIndex) -> bool override;
		auto removeRows(std::span<const size_t> iIndices) -> bool override;
		auto duplicateRows(std::span<const size_t> iIndices) -> bool override;
		auto moveRows(std::span<const size_t> iIndices, bool iDown) -> bool override;
		auto setRowKey(size_t iIndex, const std::string& iKey) -> bool override;
		auto setCell(size_t iRow, size_t iColumn, const data::table::CellValue& iValue, bool iMerge) -> bool override;
		auto addColumn(const data::table::Column& iColumn, size_t iIndex) -> bool override;
		auto removeColumn(size_t iIndex) -> bool override;
		auto moveColumn(size_t iFrom, size_t iTo) -> bool override;
		auto setColumn(size_t iIndex, const data::table::Column& iColumn) -> bool override;

	private:
		/**
		 * @brief
		 *  Write the table when it changed.
		 * @param[in] iNext The table after the edit.
		 * @return True when the table changed and was written.
		 */
		auto write(data::table::DataTable iNext) -> bool;
		/// The file.
		std::filesystem::path m_path;
		/// Its content.
		data::table::DataTable m_table;
	};

	/// A PCG graph file and its graph.
	class PcgFile final : public commands::PcgGraphEditor {
	public:
		PcgFile(std::filesystem::path iPath, scene::pcg::Graph iGraph);
		[[nodiscard]] auto pcgGraph() const -> const scene::pcg::Graph& override { return m_graph; }
		auto applyPcgGraph(scene::pcg::Graph iNext, const std::string& iDescription, bool iMerge) -> bool override;

	private:
		/// The file.
		std::filesystem::path m_path;
		/// Its graph.
		scene::pcg::Graph m_graph;
	};

	/// A tilemap file and its content.
	class TilesetFile final : public commands::TilesetEditor {
	public:
		TilesetFile(std::filesystem::path iPath, scene::Tileset iTileset);
		[[nodiscard]] auto tileset() const -> const scene::Tileset& override { return m_tileset; }
		auto edit(const std::string& iDescription, const std::function<void(scene::Tileset&)>& iMutate)
				-> bool override;
		auto insertTileImages(uint32_t iFrom, const std::vector<std::filesystem::path>& iImages) -> bool override;
		auto clearTiles(const std::vector<uint32_t>& iTiles) -> bool override;
		auto moveTiles(const std::vector<uint32_t>& iTiles, int32_t iOffset) -> bool override;
		void resizeGrid(uint32_t iColumns, uint32_t iRows) override;

	private:
		/// The file.
		std::filesystem::path m_path;
		/// Its content.
		scene::Tileset m_tileset;
	};

	class TilemapFile final : public commands::TilemapEditor {
	public:
		TilemapFile(std::filesystem::path iPath, scene::TilemapAsset iAsset);
		[[nodiscard]] auto tilemap() const -> const scene::TilemapAsset& override { return m_asset; }
		auto edit(const std::string& iDescription, const std::function<void(scene::TilemapAsset&)>& iMutate)
				-> bool override;
		auto writeCells(const std::string& iDescription, std::span<const commands::CellWrite> iCells) -> bool override;
		auto setCornerHeights(const std::string& iDescription, std::span<const commands::CornerWrite> iCorners)
				-> bool override;
		void setGenerator(const std::optional<scene::TilemapGenerator>& iGenerator) override;
		auto generate(std::optional<uint64_t> iSeed) -> bool override;

	private:
		/**
		 * @brief
		 *  Write the tilemap to its file.
		 * @return False when the file cannot be written.
		 */
		[[nodiscard]] auto write() const -> bool;
		/// The file.
		std::filesystem::path m_path;
		/// Its content.
		scene::TilemapAsset m_asset;
	};

	/**
	 * @brief
	 *  The file a path names.
	 * @param[in] iPath The path, relative to the project or absolute.
	 * @return The absolute file.
	 */
	[[nodiscard]] auto resolve(const std::filesystem::path& iPath) const -> std::filesystem::path;

	/// Folder of the relative paths.
	std::filesystem::path m_project;
	/// The sequences opened, by file.
	std::map<std::filesystem::path, SequenceFile> m_sequences;
	/// The visual scripts opened, by file.
	std::map<std::filesystem::path, ScriptFile> m_scripts;
	/// The tilemaps opened, by file.
	std::map<std::filesystem::path, TilemapFile> m_tilemaps;
	/// Tilesets edited in the session, by absolute file.
	std::map<std::filesystem::path, TilesetFile> m_tilesets;
	/// The data tables opened, by file.
	std::map<std::filesystem::path, TableFile> m_tables;
	/// The PCG graphs opened, by file.
	std::map<std::filesystem::path, PcgFile> m_pcgGraphs;
};

}// namespace owl::nest::session
