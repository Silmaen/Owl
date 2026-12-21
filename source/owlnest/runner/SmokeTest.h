/**
 * @file SmokeTest.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <core/expected.h>

#include <cstdint>
#include <string>

namespace owl::nest::runner {

/**
 * @brief
 *  Smoke-test mode: play every packed scene for a few frames, then quit with a non-zero exit code on any error log.
 */
struct SmokeTest {
	/// Frames played per scene (0 disables the smoke test).
	uint32_t frames{0};
	/// Fixed simulation time step, in milliseconds; 0 feeds the measured frame time (real time).
	double timeStepMs{0.0};
};

/**
 * @brief
 *  Parse the smoke-test options of the runner command line: `--smoke-test [N]` and `--timestep-ms T`.
 * @param[in] iArgc Number of arguments.
 * @param[in] iArgv The arguments.
 * @return The options (inactive without `--smoke-test`), or an error message.
 */
[[nodiscard]] auto parseSmokeTestOptions(int iArgc, char** iArgv) -> expected<SmokeTest, std::string>;

}// namespace owl::nest::runner
