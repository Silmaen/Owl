/**
 * @file YamlTree.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/external/ryml.h"

namespace owl::core {

/**
 * @brief
 *  The rapidyaml callbacks of the engine: every error throws a `YamlError`.
 * @return The callbacks.
 */
[[nodiscard]] auto getYamlCallbacks() -> const ryml::Callbacks&;

}// namespace owl::core
