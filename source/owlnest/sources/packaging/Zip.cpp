/**
 * @file Zip.cpp
 * @author Silmaen
 * @date 11/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Zip.h"

#include <core/Log.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <vector>

namespace owl::nest::packaging {

auto isCompressedFormat(const std::filesystem::path& iName) -> bool {
	static constexpr std::array<std::string_view, 14> compressed{".owlpack", ".owlmod", ".png", ".jpg",  ".jpeg",
																 ".webp",    ".ogg",    ".mp3", ".opus", ".flac",
																 ".zip",     ".gz",     ".zst", ".xz"};
	auto extension = iName.extension().string();
	std::ranges::transform(extension, extension.begin(),
						   [](const char iChar) -> char { return static_cast<char>(std::tolower(iChar)); });
	return std::ranges::find(compressed, extension) != compressed.end();
}

auto writeZip(const std::filesystem::path& iSourceDir, const std::filesystem::path& iOutputFile) -> bool {
	std::error_code ec;
	if (!std::filesystem::is_directory(iSourceDir, ec)) {
		OWL_CORE_WARN("Packaging: '{}' is not a folder to archive.", iSourceDir.string())
		return false;
	}
	std::vector<std::filesystem::path> files;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iSourceDir, ec))
		if (entry.is_regular_file(ec))
			files.push_back(entry.path());
	if (ec) {
		OWL_CORE_WARN("Packaging: Cannot list '{}': {}.", iSourceDir.string(), ec.message())
		return false;
	}
	std::ranges::sort(files);
	const auto base = iSourceDir.parent_path();
	ZipBuilder zip;
	for (const auto& file: files) {
		const auto content = readBytes(file);
		if (!content || content->size() >= g_zipLimit) {
			OWL_CORE_WARN("Packaging: Cannot add '{}' to the zip.", file.string())
			return false;
		}
		zip.add(std::filesystem::relative(file, base, ec).generic_string(), *content, !isCompressedFormat(file));
		if (!zip.fits()) {
			OWL_CORE_WARN("Packaging: '{}' is too big for a zip without zip64.", iSourceDir.string())
			return false;
		}
	}
	return writeBytes(iOutputFile, zip.finish());
}

}// namespace owl::nest::packaging
