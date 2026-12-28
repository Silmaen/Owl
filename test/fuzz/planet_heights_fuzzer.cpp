/**
 * @file planet_heights_fuzzer.cpp
 * @author Silmaen
 * @date 27/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include <core/Log.h>
#include <scene/component/Planet.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, size_t iSize) -> int;

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, const size_t iSize) -> int {
	static const bool s_logReady = []() -> bool {
		owl::core::Log::init(owl::core::Log::Level::Off);
		return true;
	}();
	static_cast<void>(s_logReady);
	// A baked height map from a pack is untrusted: any input is either read or refused, never a crash.
	const std::span bytes{iData, iSize};
	static const std::string s_key = owl::scene::component::getPlanetHeightsKey("fuzz", 8, 0);
	static_cast<void>(owl::scene::component::decodePlanetHeights(bytes, s_key));
	// The key the bytes hold, when they are long enough to hold one.
	if (iSize >= 40)
		static_cast<void>(owl::scene::component::decodePlanetHeights(
				bytes, std::string(reinterpret_cast<const char*>(iData + 8), 32)));
	return 0;
}
