/**
 * @file SmokeTest.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "SmokeTest.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <string_view>
#include <system_error>

namespace owl::nest::runner {

namespace {

template<typename T>
auto parseNumber(const std::string_view iText, T& oValue) -> bool {
	const char* const begin = std::to_address(iText.begin());
	const char* const end = std::to_address(iText.end());
	const auto [ptr, ec] = std::from_chars(begin, end, oValue);
	return ec == std::errc{} && ptr == end;
}

}// namespace

auto parseSmokeTestOptions(const int iArgc, char** iArgv) -> expected<SmokeTest, std::string> {
	SmokeTest options;
	bool hasTimeStep = false;
	const std::span args(iArgv, static_cast<size_t>(std::max(iArgc, 0)));
	for (size_t i = 1; i < args.size(); ++i) {
		const std::string_view arg{args[i]};
		if (arg == "--smoke-test") {
			options.frames = 60;
			if (i + 1 < args.size()) {
				if (const std::string_view next{args[i + 1]};
					!next.empty() && std::isdigit(static_cast<unsigned char>(next.front())) != 0) {
					if (!parseNumber(next, options.frames))
						return unexpected<std::string>{std::format("invalid value '{}' for --smoke-test", next)};
					++i;
				}
			}
		} else if (arg == "--timestep-ms") {
			if (i + 1 >= args.size())
				return unexpected<std::string>{"missing value for --timestep-ms"};
			const std::string_view value{args[++i]};
			if (!parseNumber(value, options.timeStepMs) || options.timeStepMs <= 0.0)
				return unexpected<std::string>{std::format("invalid value '{}' for --timestep-ms", value)};
			hasTimeStep = true;
		}
	}
	if (hasTimeStep && options.frames == 0)
		return unexpected<std::string>{"--timestep-ms needs --smoke-test"};
	return options;
}

}// namespace owl::nest::runner
