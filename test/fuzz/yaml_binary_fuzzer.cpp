/**
 * @file yaml_binary_fuzzer.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include <core/Log.h>
#include <core/YamlNode.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, size_t iSize) -> int;

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, const size_t iSize) -> int {
	static const bool s_logReady = []() -> bool {
		owl::core::Log::init(owl::core::Log::Level::Off);
		return true;
	}();
	static_cast<void>(s_logReady);
	std::string bytes{owl::core::g_BinaryYamlMagic};
	bytes.append(reinterpret_cast<const char*>(iData), iSize);
	// A binary document of a pack is untrusted: any bytes are either read or refused with a YamlError.
	try {
		const owl::core::YamlDocument document{bytes, "fuzz"};
		static_cast<void>(document.getRoot().emit());
	} catch (const owl::core::YamlError&) {}
	return 0;
}
