/**
 * @file main.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include <owl.h>

#include <cstdio>
#include <format>

// std::print is avoided: the MinGW libc++ lacks its terminal functions.
// The signature must match the one app/Application.h declares.
auto main(int /*iArgc*/, char* /*iArgv*/[]) -> int {
	std::fputs(std::format("OwlEngine {} found and linked.\n", owl::getVersionString()).c_str(), stdout);
	return owl::getVersionString().empty() ? 1 : 0;
}
