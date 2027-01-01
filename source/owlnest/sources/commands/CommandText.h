/**
 * @file CommandText.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "CommandRegistry.h"

#include <core/UUID.h>

#include <optional>
#include <string>
#include <string_view>

namespace owl::nest::commands {

/**
 * @brief
 *  Build a command failure.
 * @param[in] iError Failure reason.
 * @param[in] iMessage Explanation.
 * @return The failure, ready to be returned.
 */
[[nodiscard]] auto fail(CommandError iError, std::string iMessage) -> unexpected<CommandFailure>;

/**
 * @brief
 *  Build the failure of a command that changes nothing.
 * @return The failure, with the `NotApplicable` reason.
 */
[[nodiscard]] auto unchanged() -> unexpected<CommandFailure>;

/**
 * @brief
 *  Remove the leading and trailing spaces of a text.
 * @param[in] iText The text to trim.
 * @return The view of the text without its leading and trailing spaces.
 */
[[nodiscard]] auto trimmed(std::string_view iText) -> std::string_view;

/**
 * @brief
 *  Read an identifier written in decimal, surrounding spaces allowed.
 * @param[in] iText The text to read.
 * @return The identifier, or nothing when the text is not a whole unsigned integer.
 */
[[nodiscard]] auto parseId(std::string_view iText) -> std::optional<core::UUID>;

/**
 * @brief
 *  Write an identifier as decimal text, the form `parseId` reads back.
 * @param[in] iId The identifier.
 * @return The decimal text.
 */
[[nodiscard]] auto idText(core::UUID iId) -> std::string;

/**
 * @brief
 *  Read the leading decimal number of a text.
 * @param[in] iText The text to read.
 * @return The number, or 0 when the text does not start with one.
 */
[[nodiscard]] auto parseFloat(const std::string& iText) -> float;

}// namespace owl::nest::commands
