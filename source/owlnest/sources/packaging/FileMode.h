/**
 * @file FileMode.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <filesystem>

namespace owl::nest::packaging {

/**
 * @brief
 *  Whether a file of a Linux archive carries the executable bit.
 *
 *  A Windows host keeps no permission bits, so a file also counts when it is an ELF binary or opens with a `#!`
 *  line: the archive of a Linux game exported from any host runs.
 * @param[in] iFile The file.
 * @return True when the owner can execute the file, or its content is an ELF binary or a script.
 */
[[nodiscard]] auto isExecutableFile(const std::filesystem::path& iFile) -> bool;

}// namespace owl::nest::packaging
