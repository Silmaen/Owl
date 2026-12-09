/**
 * @file DummyApp.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <app/Application.h>

#include <string>

namespace owl::test {

/**
 * @brief
 *  A dummy application on the Null renderer, for the tests of code that reaches the renderer through
 *  `Application::get()`. The caller ends it with `app::Application::invalidate()` then a reset of the pointer.
 * @param[in] iName The application name.
 * @return The application.
 */
inline auto makeDummyApp(const std::string& iName) -> shared<app::Application> {
	return mkShared<app::Application>(app::AppParams{.args = nullptr,
													 .frameLogFrequency = 0,
													 .name = iName,
													 .assetsPattern = "",
													 .icon = "",
													 .width = 0,
													 .height = 0,
													 .argCount = 0,
													 .renderer = renderer::gpu::RenderAPI::Type::Null,
													 .hasGui = false,
													 .useDebugging = false,
													 .isDummy = true});
}

}// namespace owl::test
