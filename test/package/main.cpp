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
	if (owl::getVersionString().empty())
		return 1;
#if defined(OWL_TEST_PLUGIN)
	// The plugin built beside this program on the plugin headers alone: the engine opens it and reads its version.
	const auto info = owl::app::plugin::PluginManager::readInfo(OWL_TEST_PLUGIN);
	if (!info || info->name != "test_native" || !owl::app::plugin::checkApiVersion(info->apiMajor, info->apiMinor)) {
		std::fputs("The native plugin does not open, or is not compatible.\n", stdout);
		return 1;
	}
	std::fputs(std::format("Native plugin {} {} opened (plugin interface {}.{}).\n", info->name, info->version,
						   info->apiMajor, info->apiMinor)
					   .c_str(),
			   stdout);
#endif
	return 0;
}
