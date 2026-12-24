/**
 * @file HeadlessDocuments.h
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "../commands/DocumentCommands.h"
#include "../commands/SequenceCommands.h"
#include "../commands/VisualScriptCommands.h"

#include <data/sequence/Sequence.h>
#include <script/visual/VisualScript.h>

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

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
	 *  Not available without a window.
	 * @return Nothing.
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
};

}// namespace owl::nest::session
