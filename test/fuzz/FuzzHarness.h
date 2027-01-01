/**
 * @file FuzzHarness.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <core/Log.h>

namespace owl::fuzz {

/**
 * @brief
 *  Silence the engine log, once per fuzzing process, before the first input runs.
 */
inline void silenceLogOnce() {
	static const bool s_silenced = []() -> bool {
		core::Log::init(core::Log::Level::Off);
		return true;
	}();
	static_cast<void>(s_silenced);
}

}// namespace owl::fuzz
