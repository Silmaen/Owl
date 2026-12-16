/**
 * @file FileDocument.h
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Document.h"

#include <filesystem>
#include <optional>
#include <string>

namespace owl::nest {

/**
 * @brief
 *  Document backed by one text file: it keeps the path and saves its content atomically.
 *
 * A concrete document gives its content through `fileContent()`; `save` and `saveAs` write it with
 * `platform::writeFileAtomic`, keep the new path and call `onSaved`.
 */
class FileDocument : public Document {
public:
	FileDocument(const FileDocument&) = delete;

	FileDocument(FileDocument&&) = delete;

	auto operator=(const FileDocument&) -> FileDocument& = delete;

	auto operator=(FileDocument&&) -> FileDocument& = delete;

	FileDocument() = default;

	~FileDocument() override;

	/**
	 * @brief
	 *  On-disk path of the document.
	 * @return The path, empty when the document was never saved.
	 */
	[[nodiscard]] auto filePath() const -> std::filesystem::path override { return m_path; }

	/**
	 * @brief
	 *  Save to the current path.
	 * @return False when the document has no path or the write failed.
	 */
	auto save() -> bool override;

	/**
	 * @brief
	 *  Save to a path; it becomes the path of the document.
	 * @param[in] iPath The destination file.
	 * @return False when the content cannot be produced or the write failed.
	 */
	auto saveAs(const std::filesystem::path& iPath) -> bool override;

	/**
	 * @brief
	 *  Scene history: unused, a file document has its own.
	 * @return An empty history.
	 */
	[[nodiscard]] auto undoManager() -> SceneUndoManager& override { return m_emptySceneUndo; }

	/**
	 * @brief
	 *  Scene history: unused, a file document has its own.
	 * @return An empty history.
	 */
	[[nodiscard]] auto undoManager() const -> const SceneUndoManager& override { return m_emptySceneUndo; }

protected:
	/**
	 * @brief
	 *  Content of the file, as `saveAs` writes it.
	 * @return The text, or nothing when the document cannot be saved now.
	 */
	[[nodiscard]] virtual auto fileContent() const -> std::optional<std::string> = 0;

	/**
	 * @brief
	 *  Called by `saveAs` before the content is read.
	 */
	virtual void beforeSave() {}

	/**
	 * @brief
	 *  Called by `saveAs` once the file is written and the path updated; the place to mark the history as saved and
	 *  to tell whoever reads the file.
	 * @param[in] iPath The file written.
	 */
	virtual void onSaved([[maybe_unused]] const std::filesystem::path& iPath) {}

	/// Disk path of the document, empty until it is saved or loaded.
	std::filesystem::path m_path;

private:
	/// Placeholder required by `Document::undoManager()`.
	SceneUndoManager m_emptySceneUndo;
};

}// namespace owl::nest
