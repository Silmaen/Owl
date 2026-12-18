/**
 * @file save_fuzzer.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include <core/Log.h>
#include <scene/SaveManager.h>
#include <scene/Scene.h>

#include <cstddef>
#include <cstdint>
#include <fstream>

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, size_t iSize) -> int;

extern "C" auto LLVMFuzzerTestOneInput(const uint8_t* iData, const size_t iSize) -> int {
	static const bool s_logReady = []() -> bool {
		owl::core::Log::init(owl::core::Log::Level::Off);
		owl::scene::SaveManager::setGameName("OwlSaveFuzzer");
		return true;
	}();
	static_cast<void>(s_logReady);
	// A save file is the player's, edited or corrupted at will: any input is either read or refused, never a crash.
	constexpr uint32_t slot = 0;
	{
		std::ofstream file{owl::scene::SaveManager::getSaveDirectory() / "save_0.owl_save", std::ios::binary};
		file.write(reinterpret_cast<const char*>(iData), static_cast<std::streamsize>(iSize));
	}
	const auto scene = owl::mkShared<owl::scene::Scene>();
	static_cast<void>(owl::scene::SaveManager::load(slot, scene));
	return 0;
}
