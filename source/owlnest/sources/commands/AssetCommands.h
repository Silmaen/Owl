/**
 * @file AssetCommands.h
 * @author Silmaen
 * @date 26/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../UndoCommand.h"

#include <data/assets/AssetMeta.h>

#include <filesystem>
#include <string>
#include <vector>

namespace owl::nest::commands {

class CommandRegistry;

/**
 * @brief
 *  Change of the import settings of assets: their sidecars before and after, written back on undo and redo.
 *
 * The scene the command is recorded in is not touched: the command only rides its undo history.
 */
class SetImportSettingsCommand final : public SceneUndoCommand {
public:
	SetImportSettingsCommand(const SetImportSettingsCommand&) = delete;

	SetImportSettingsCommand(SetImportSettingsCommand&&) = default;

	/**
	 * @brief
	 *  Deleted copy affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(const SetImportSettingsCommand&) -> SetImportSettingsCommand& = delete;

	/**
	 * @brief
	 *  Default move affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(SetImportSettingsCommand&&) -> SetImportSettingsCommand& = default;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iBefore Sidecars before the change.
	 * @param[in] iAfter Sidecars after the change, in the same order.
	 */
	SetImportSettingsCommand(std::vector<data::assets::AssetMeta> iBefore, std::vector<data::assets::AssetMeta> iAfter);

	~SetImportSettingsCommand() override;

	/**
	 * @brief
	 *  Write the sidecars back as they were.
	 * @param[in,out] ioScene The scene of the history (unchanged).
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Write the changed sidecars.
	 * @param[in,out] ioScene The scene of the history (unchanged).
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

private:
	/**
	 * @brief
	 *  Write sidecars and refilter the loaded textures they describe.
	 * @param[in] iMetas The sidecars.
	 */
	static void apply(const std::vector<data::assets::AssetMeta>& iMetas);

	/// Sidecars before the change.
	std::vector<data::assets::AssetMeta> m_before;
	/// Sidecars after the change.
	std::vector<data::assets::AssetMeta> m_after;
};

/**
 * @brief
 *  Files and folders copied into an asset folder (a content browser import or drop, a scene import).
 *
 * Undo removes the copies and puts back what they replaced; redo copies the sources again. What an import replaces
 * waits in a backup folder until the command is forgotten. The scene the command is recorded in is not touched.
 */
class ImportAssetsCommand final : public SceneUndoCommand {
public:
	ImportAssetsCommand(const ImportAssetsCommand&) = delete;

	ImportAssetsCommand(ImportAssetsCommand&&) = delete;

	/**
	 * @brief
	 *  Deleted copy affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(const ImportAssetsCommand&) -> ImportAssetsCommand& = delete;

	/**
	 * @brief
	 *  Deleted move affectation operator.
	 * @return A reference to this object.
	 */
	auto operator=(ImportAssetsCommand&&) -> ImportAssetsCommand& = delete;

	/**
	 * @brief
	 *  Constructor.
	 * @param[in] iSources The files and folders to copy.
	 * @param[in] iFolder The folder that receives them.
	 */
	ImportAssetsCommand(const std::vector<std::filesystem::path>& iSources, std::filesystem::path iFolder);

	~ImportAssetsCommand() override;

	/**
	 * @brief
	 *  Copy the sources into the folder, setting aside what they replace, and register the copies in the asset registry,
	 *  which gives each new asset its sidecar (a replaced asset keeps its own, hence its GUID).
	 * @return The failure message, empty when everything was copied.
	 */
	auto apply() -> std::string;

	/**
	 * @brief
	 *  Remove the copies with the sidecars the import created and put back what they replaced.
	 */
	void revert();

	/**
	 * @brief
	 *  Remove the copies and put back what they replaced.
	 * @param[in,out] ioScene The scene of the history (unchanged).
	 */
	void undo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Copy the sources again.
	 * @param[in,out] ioScene The scene of the history (unchanged).
	 */
	void redo(scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Description.
	 * @return Human-readable description for menus and tooltips.
	 */
	[[nodiscard]] auto description() const -> std::string override;

	/**
	 * @brief
	 *  The files and folders the import wrote.
	 * @return Their paths in the destination folder.
	 */
	[[nodiscard]] auto getDestinations() const -> std::vector<std::filesystem::path>;

private:
	/// One copied source.
	struct Item {
		/// The file or folder copied.
		std::filesystem::path source;
		/// Where the copy lives.
		std::filesystem::path destination;
		/// Where what the copy replaced waits, empty when it replaced nothing.
		std::filesystem::path displaced;
	};

	/// The copies, in order.
	std::vector<Item> m_items;
	/// The folder that receives the copies.
	std::filesystem::path m_folder;
	/// The outermost folder the import created (empty when the destination existed).
	std::filesystem::path m_createdFolder;
	/// Folder holding what the copies replaced.
	std::filesystem::path m_backup;
	/// The copied files registered as assets.
	std::vector<std::filesystem::path> m_registered;
	/// The sidecars the registration created.
	std::vector<std::filesystem::path> m_createdSidecars;

	/**
	 * @brief
	 *  Register a copied file, or every file of a copied folder, in the asset registry.
	 * @param[in] iPath The copy.
	 */
	void registerCopy(const std::filesystem::path& iPath);
};

/**
 * @brief
 *  Register the asset commands: import settings, rename, move, delete, cook, cache and reference upgrade.
 * @param[in,out] ioRegistry The registry.
 */
void addAssetCommands(CommandRegistry& ioRegistry);

}// namespace owl::nest::commands
