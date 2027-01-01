/**
 * @file CommandText.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "CommandText.h"

#include <charconv>
#include <cstdint>
#include <format>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>

namespace owl::nest::commands {

auto fail(const CommandError iError, std::string iMessage) -> unexpected<CommandFailure> {
	return unexpected<CommandFailure>{CommandFailure{.error = iError, .message = std::move(iMessage)}};
}

auto unchanged() -> unexpected<CommandFailure> { return fail(CommandError::NotApplicable, "nothing changes"); }

auto trimmed(std::string_view iText) -> std::string_view {
	while (!iText.empty() && iText.front() == ' ') iText.remove_prefix(1);
	while (!iText.empty() && iText.back() == ' ') iText.remove_suffix(1);
	return iText;
}

auto parseId(const std::string_view iText) -> std::optional<core::UUID> {
	const auto text = trimmed(iText);
	uint64_t value = 0;
	if (const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
		error != std::errc{} || end != text.data() + text.size())
		return std::nullopt;
	return core::UUID{value};
}

auto idText(const core::UUID iId) -> std::string { return std::format("{}", static_cast<uint64_t>(iId)); }

auto parseFloat(const std::string& iText) -> float {
	float value = 0.f;
	std::ignore = std::from_chars(iText.data(), iText.data() + iText.size(), value);
	return value;
}

}// namespace owl::nest::commands
