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
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

namespace owl::nest::packaging {

namespace {

// Level 6: much faster than 9 on a game folder, for an archive barely bigger.
constexpr int g_zipLevel = 6;

}// namespace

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
	ZipBuilder zip{g_zipLevel};
	for (const auto& file: files) {
		std::ifstream in(file, std::ios::binary);
		const Bytes content{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		if (in.bad() || content.size() >= g_zipLimit) {
			OWL_CORE_WARN("Packaging: Cannot add '{}' to the zip.", file.string())
			return false;
		}
		zip.add(std::filesystem::relative(file, base, ec).generic_string(), content, true);
		if (!zip.fits()) {
			OWL_CORE_WARN("Packaging: '{}' is too big for a zip without zip64.", iSourceDir.string())
			return false;
		}
	}
	const auto archive = zip.finish();
	std::ofstream out(iOutputFile, std::ios::binary | std::ios::trunc);
	out.write(reinterpret_cast<const char*>(archive.data()), static_cast<std::streamsize>(archive.size()));
	if (!out) {
		OWL_CORE_WARN("Packaging: Cannot write the archive '{}'.", iOutputFile.string())
		return false;
	}
	return true;
}

}// namespace owl::nest::packaging
