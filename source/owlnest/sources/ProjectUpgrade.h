/**
 * @file ProjectUpgrade.h
 * @author Silmaen
 * @date 16/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include <core/FormatVersion.h>
#include <core/expected.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::nest {

/**
 * @brief
 *  Where a document of a project stands against the formats of this Owl.
 */
enum struct UpgradeState : uint8_t {
	Older,///< Written in an earlier format version: the upgrade migrates it.
	Newer,///< Written by a newer Owl: nothing is migrated while one is present.
	Invalid,///< Its `FormatVersion` is not a positive integer, or the file cannot be read.
};

/**
 * @brief
 *  A document of a project that is not in the current version of its format.
 */
struct UpgradeFile {
	/// Path of the file, relative to the project folder.
	std::filesystem::path path;
	/// Name of its format (`"Scene"`, `"Prefab"`...).
	std::string_view format;
	/// Its format version, 0 when unreadable.
	uint32_t version = 0;
	/// The current version of its format.
	uint32_t current = 0;
	/// Its state.
	UpgradeState state = UpgradeState::Older;
};

/**
 * @brief
 *  The documents of a project to migrate, found by `project_upgrade::scan`.
 */
struct UpgradePlan {
	/// The project folder.
	std::filesystem::path projectDirectory;
	/// Engine version recorded by the project (`engineVersion`), empty when it has none.
	std::string recordedEngineVersion;
	/// Documents not in the current version of their format, sorted by path.
	std::vector<UpgradeFile> files;
	/// Number of documents read.
	size_t scannedFiles = 0;

	/**
	 * @brief
	 *  Count the documents in a state.
	 * @param[in] iState The state.
	 * @return The count.
	 */
	[[nodiscard]] auto countOf(UpgradeState iState) const -> size_t;

	/**
	 * @brief
	 *  Whether some document is to migrate.
	 * @return True when a document is in an older version.
	 */
	[[nodiscard]] auto hasWork() const -> bool { return countOf(UpgradeState::Older) > 0; }

	/**
	 * @brief
	 *  Whether the upgrade is refused: a document was written by a newer Owl.
	 * @return True when a document is in a newer version.
	 */
	[[nodiscard]] auto isBlocked() const -> bool { return countOf(UpgradeState::Newer) > 0; }
};

/**
 * @brief
 *  Why an upgrade did not run to its end.
 */
enum struct UpgradeError : uint8_t {
	NoProject,///< The folder holds no `owl_project.yml`.
	Blocked,///< A document was written by a newer Owl.
	BackupFailed,///< The backup copy cannot be written.
	MigrationFailed,///< A document could not be migrated or written back (the others were).
};

/**
 * @brief
 *  What an upgrade did.
 */
struct UpgradeReport {
	/// The backup copy of the project folder, empty when none was made.
	std::filesystem::path backup;
	/// Documents migrated and written back.
	size_t migrated = 0;
	/// Documents that could not be migrated or written back.
	size_t failed = 0;
};

/**
 * @brief
 *  The upgrade of a project written by an earlier Owl: every document migrated to the current version of its format,
 *  after a backup of the project.
 */
namespace project_upgrade {

/// Name of the project file at the root of a project folder.
inline constexpr std::string_view g_projectFile{"owl_project.yml"};

/**
 * @brief
 *  The format of the project file.
 * @return The format descriptor.
 */
[[nodiscard]] auto projectFormat() -> const core::DocumentFormat&;

/**
 * @brief
 *  Describe an upgrade error for the user.
 * @param[in] iError The error.
 * @return The message.
 */
[[nodiscard]] auto describe(UpgradeError iError) -> std::string_view;

/**
 * @brief
 *  The format of a project file, by its name (`owl_project.yml`, `game_settings.yml`, `input_actions.yml`,
 *  `localisation.yml`, `extension.yml`) or its extension.
 * @param[in] iFile The file.
 * @return The format, null for a file that is not a versioned document.
 */
[[nodiscard]] auto findFormat(const std::filesystem::path& iFile) -> const core::DocumentFormat*;

/**
 * @brief
 *  Read the format version of a document from its text: the root `FormatVersion` key, 1 without one.
 * @param[in] iText The YAML text.
 * @return The version, nothing when the key is not a positive integer.
 */
[[nodiscard]] auto readFileVersion(std::string_view iText) -> std::optional<uint32_t>;

/**
 * @brief
 *  Set the `engineVersion` key of the `OwlProject` map of a project file, its other lines kept as they are.
 * @param[in] iText The text of `owl_project.yml`.
 * @param[in] iVersion The engine version to record.
 * @return The text, nothing when it has no `OwlProject` map.
 */
[[nodiscard]] auto withEngineVersion(std::string_view iText, std::string_view iVersion) -> std::optional<std::string>;

/**
 * @brief
 *  Whether a project recorded by this engine version needs a scan.
 * @param[in] iRecordedEngineVersion The `engineVersion` of the project, empty when it has none.
 * @return True when the recorded version differs from the one of this Owl.
 */
[[nodiscard]] auto needsScan(std::string_view iRecordedEngineVersion) -> bool;

/**
 * @brief
 *  List the documents of a project not in the current version of their format; hidden folders are skipped.
 * @param[in] iProjectDirectory The project folder.
 * @param[in] iRecordedEngineVersion The `engineVersion` of the project.
 * @return The plan.
 */
[[nodiscard]] auto scan(const std::filesystem::path& iProjectDirectory, std::string_view iRecordedEngineVersion)
		-> UpgradePlan;

/**
 * @brief
 *  Copy a project folder next to it: `<folder>_backup_<version>_<date>`.
 * @param[in] iProjectDirectory The project folder.
 * @param[in] iVersionTag Engine version recorded by the project, `unknown` when empty.
 * @return The copy, or the error.
 */
[[nodiscard]] auto backup(const std::filesystem::path& iProjectDirectory, std::string_view iVersionTag)
		-> expected<std::filesystem::path, UpgradeError>;

/**
 * @brief
 *  Run a plan: copy the project aside when asked and some document is older, migrate and write back every older document, then record the engine
 *  version in `owl_project.yml`.
 * @param[in] iPlan The plan of `scan`.
 * @param[in] iBackup Whether to copy the project first.
 * @return What was done, or why nothing (blocked, no backup) or not everything (a document failed) was.
 */
[[nodiscard]] auto apply(const UpgradePlan& iPlan, bool iBackup = true) -> expected<UpgradeReport, UpgradeError>;

}// namespace project_upgrade

}// namespace owl::nest
