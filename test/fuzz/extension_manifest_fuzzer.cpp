/**
 * @file extension_manifest_fuzzer.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include <core/Log.h>
#include <data/assets/pack/ExtensionManifest.h>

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
	const std::string_view text{reinterpret_cast<const char*>(iData), iSize};
	const std::string str{text};
	// An extension manifest from a pack or a download is untrusted: any input is either read or refused, never a crash.
	static_cast<void>(owl::data::assets::pack::ExtensionManifest::parse(text, "fuzz"));
	static_cast<void>(owl::data::assets::pack::ExtensionVersion::parse(text));
	return 0;
}
