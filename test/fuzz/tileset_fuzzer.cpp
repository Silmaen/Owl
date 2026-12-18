/**
 * @file tileset_fuzzer.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include <core/Log.h>
#include <renderer/Renderer.h>
#include <renderer/gpu/RenderAPI.h>
#include <scene/Tileset.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, size_t iSize) -> int;

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, const size_t iSize) -> int {
	static const bool s_logReady = []() -> bool {
		owl::core::Log::init(owl::core::Log::Level::Off);
		return true;
	}();
	static_cast<void>(s_logReady);
	// The Null backend: the tileset names its atlas texture, nothing is drawn.
	static owl::renderer::Renderer s_renderer{owl::renderer::gpu::RenderAPI::Type::Null};
	// A tileset (`.owltileset`) from a pack is untrusted: any input is either read or refused, never a crash.
	owl::scene::Tileset tileset;
	if (tileset.deserializeFromString(s_renderer, std::string_view{reinterpret_cast<const char*>(iData), iSize}))
		static_cast<void>(tileset.serializeToString());
	return 0;
}
