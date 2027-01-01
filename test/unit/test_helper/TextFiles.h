/**
 * @file TextFiles.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace owl::test {

/**
 * @brief
 *  Read a whole file as text, byte for byte.
 * @param[in] iPath The file to read.
 * @return The content, or an empty string when the file cannot be opened.
 */
inline auto readText(const std::filesystem::path& iPath) -> std::string {
	const std::ifstream in(iPath, std::ios::binary);
	std::ostringstream content;
	content << in.rdbuf();
	return content.str();
}

/**
 * @brief
 *  Read a whole file as raw bytes.
 * @param[in] iPath The file to read.
 * @return The bytes, or an empty vector when the file cannot be opened.
 */
inline auto readBytes(const std::filesystem::path& iPath) -> std::vector<uint8_t> {
	std::ifstream in(iPath, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/**
 * @brief
 *  Write text to a file in binary mode, replacing its content and creating the parent folders.
 * @param[in] iPath The file to write.
 * @param[in] iText The content to write.
 */
inline void writeText(const std::filesystem::path& iPath, std::string_view iText) {
	if (iPath.has_parent_path())
		std::filesystem::create_directories(iPath.parent_path());
	std::ofstream out(iPath, std::ios::binary | std::ios::trunc);
	out << iText;
}

/**
 * @brief
 *  Write raw bytes to a file, replacing its content and creating the parent folders.
 * @param[in] iPath The file to write.
 * @param[in] iBytes The bytes to write.
 */
inline void writeBytes(const std::filesystem::path& iPath, std::span<const uint8_t> iBytes) {
	if (iPath.has_parent_path())
		std::filesystem::create_directories(iPath.parent_path());
	std::ofstream out(iPath, std::ios::binary | std::ios::trunc);
	out.write(reinterpret_cast<const char*>(iBytes.data()), static_cast<std::streamsize>(iBytes.size()));
}

}// namespace owl::test
