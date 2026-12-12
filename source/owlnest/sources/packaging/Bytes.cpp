/**
 * @file Bytes.cpp
 * @author Silmaen
 * @date 12/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "Bytes.h"

#include <core/Log.h>
#include <platform/AtomicFile.h>

#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>

namespace owl::nest::packaging {

auto readBytes(const std::filesystem::path& iFile) -> std::optional<Bytes> {
	std::ifstream in(iFile, std::ios::binary);
	if (!in) {
		OWL_CORE_WARN("Packaging: Cannot open '{}'.", iFile.string())
		return std::nullopt;
	}
	Bytes content{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	if (in.bad()) {
		OWL_CORE_WARN("Packaging: Cannot read '{}'.", iFile.string())
		return std::nullopt;
	}
	return content;
}

auto writeBytes(const std::filesystem::path& iFile, const std::span<const uint8_t> iContent) -> bool {
	std::error_code ec;
	if (iFile.has_parent_path())
		std::filesystem::create_directories(iFile.parent_path(), ec);
	const std::string_view text{reinterpret_cast<const char*>(iContent.data()), iContent.size()};
	if (const auto written = platform::writeFileAtomic(iFile, text); !written) {
		OWL_CORE_WARN("Packaging: Cannot write '{}': {}.", iFile.string(), platform::describe(written.error()))
		return false;
	}
	return true;
}

}// namespace owl::nest::packaging
