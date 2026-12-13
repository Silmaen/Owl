/**
 * @file OutputFile.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

namespace owl::nest::packaging {

/**
 * @brief
 *  A large file written in place of a target: a temporary file beside it, patched and read back while written, that
 *  replaces the target at `commit` and is removed otherwise.
 */
class OutputFile final {
public:
	OutputFile(const OutputFile&) = delete;

	OutputFile(OutputFile&&) = delete;

	auto operator=(const OutputFile&) -> OutputFile& = delete;

	auto operator=(OutputFile&&) -> OutputFile& = delete;

	/**
	 * @brief
	 *  Create the temporary file beside the target, and the folders up to it.
	 * @param[in] iTarget The file to write.
	 */
	explicit OutputFile(const std::filesystem::path& iTarget);

	~OutputFile();

	/**
	 * @brief
	 *  Whether the file is open and every write so far succeeded.
	 * @return True while the file can be written.
	 */
	[[nodiscard]] auto isGood() const -> bool { return m_stream.good(); }

	/**
	 * @brief
	 *  Append bytes.
	 * @param[in] iData The bytes.
	 * @return False when they cannot be written.
	 */
	auto write(std::span<const uint8_t> iData) -> bool;

	/**
	 * @brief
	 *  Overwrite bytes written already.
	 * @param[in] iOffset Their offset.
	 * @param[in] iData The bytes.
	 * @return False when they cannot be written.
	 */
	auto writeAt(uint64_t iOffset, std::span<const uint8_t> iData) -> bool;

	/**
	 * @brief
	 *  Flush the bytes written so far to the temporary file, so it can be read back.
	 * @return False when they cannot be flushed.
	 */
	auto flush() -> bool;

	/**
	 * @brief
	 *  Get the size written so far.
	 * @return The size in bytes.
	 */
	[[nodiscard]] auto getSize() const -> uint64_t { return m_size; }

	/**
	 * @brief
	 *  Get the temporary file.
	 * @return Its path.
	 */
	[[nodiscard]] auto getTemporaryPath() const -> const std::filesystem::path& { return m_temporary; }

	/**
	 * @brief
	 *  Close the file and move it over the target.
	 * @return False when it cannot be closed or moved.
	 */
	auto commit() -> bool;

private:
	/// The file to write.
	std::filesystem::path m_target;
	/// The temporary file beside it.
	std::filesystem::path m_temporary;
	/// The stream on the temporary file.
	std::fstream m_stream;
	/// Bytes written so far.
	uint64_t m_size = 0;
	/// Whether the temporary file replaced the target.
	bool m_committed = false;
};

}// namespace owl::nest::packaging
