/**
 * @file Assert.h
 * @author Silmaen
 * @date 07/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <string_view>

namespace owl::core {

/**
 * @brief
 *  Log a failed assertion (`OWL_ASSERT`, `OWL_CORE_ASSERT`) through the client or the engine logger.
 *
 * Defined with the logger: an assertion costs its callers neither `Log.h` nor `<format>`.
 * @param[in] iCore True for an engine assertion.
 * @param[in] iMessage The message of the assertion.
 */
OWL_API void reportAssertion(bool iCore, std::string_view iMessage);

}// namespace owl::core

/// First argument of a macro call (the message of an assertion; the others are ignored).
#define OWL_ASSERT_MESSAGE(iMessage, ...) iMessage

#if defined(OWL_DEBUG_BUILD) && defined(OWL_ENGINE_BUILD)
#define OWL_ENABLE_ASSERTS
#endif

#ifdef OWL_ENABLE_ASSERTS
#if defined(_MSC_VER) || defined(__MINGW32__)
#include <intrin.h>
/// Stop in the attached debugger.
#define OWL_DEBUG_BREAK() __debugbreak()
#elif defined(__clang__)
/// Stop in the attached debugger.
#define OWL_DEBUG_BREAK() __builtin_debugtrap()
#else
#include <csignal>
/// Stop in the attached debugger.
#define OWL_DEBUG_BREAK() std::raise(SIGTRAP)
#endif
#define OWL_ASSERT(x, ...)                                                                                             \
	{                                                                                                                  \
		if (!(x)) {                                                                                                    \
			::owl::core::reportAssertion(false, OWL_ASSERT_MESSAGE(__VA_ARGS__));                                      \
			OWL_DEBUG_BREAK();                                                                                         \
		}                                                                                                              \
	}
#define OWL_CORE_ASSERT(x, ...)                                                                                        \
	{                                                                                                                  \
		if (!(x)) {                                                                                                    \
			::owl::core::reportAssertion(true, OWL_ASSERT_MESSAGE(__VA_ARGS__));                                       \
			OWL_DEBUG_BREAK();                                                                                         \
		}                                                                                                              \
	}
#else
/// Check a condition in client code; a debug engine build logs the message and breaks when it fails.
#define OWL_ASSERT(x, ...)
/// Check a condition in engine code; a debug engine build logs the message and breaks when it fails.
#define OWL_CORE_ASSERT(x, ...)
#endif
