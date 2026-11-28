/**
 * @file FileMode.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "FileMode.h"

#include <array>
#include <cstddef>
#include <fstream>
#include <string_view>
#include <system_error>

namespace owl::nest::packaging {

auto isExecutableFile(const std::filesystem::path& iFile) -> bool {
	std::error_code ec;
	const auto status = std::filesystem::status(iFile, ec);
	if (!ec && (status.permissions() & std::filesystem::perms::owner_exec) != std::filesystem::perms::none)
		return true;
	std::ifstream in(iFile, std::ios::binary);
	std::array<char, 4> head{};
	in.read(head.data(), head.size());
	const std::string_view view{head.data(), static_cast<size_t>(in.gcount())};
	return view.starts_with("\x7f"
							"ELF") ||
		   view.starts_with("#!");
}

}// namespace owl::nest::packaging
