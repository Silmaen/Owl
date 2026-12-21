/**
 * @file NoDisplay_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <cstdlib>
#include <format>
#include <string>

#ifdef OWL_PLATFORM_LINUX
#include <sys/wait.h>
#endif

// A runner that cannot open a window ends with an error and a non-zero code of its own, not a signal (segmentation fault, 139).
TEST(RunnerNoDisplay, EndsWithAnErrorCodeWhenNoWindowCanBeMade) {
#if !defined(OWL_RUNNER_EXECUTABLE) || !defined(OWL_PLATFORM_LINUX)
	GTEST_SKIP() << "OwlRunner is not built or the platform has no display variables to remove.";
#else
	const auto command = std::format(R"(env -u DISPLAY -u WAYLAND_DISPLAY "{}" --smoke-test 1 > /dev/null 2>&1)",
									 OWL_RUNNER_EXECUTABLE);
	// NOLINTNEXTLINE(bugprone-command-processor) The runner process itself is the subject.
	const int status = std::system(command.c_str());
	ASSERT_TRUE(WIFEXITED(status));
	const int code = WEXITSTATUS(status);
	EXPECT_NE(code, 0);
	// The shell reports a child killed by a signal as 128 + the signal (139 for a segmentation fault).
	EXPECT_LT(code, 128) << "the runner was killed by a signal";
#endif
}
