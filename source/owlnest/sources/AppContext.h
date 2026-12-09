/**
 * @file AppContext.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <app/Application.h>
#include <app/EngineContext.h>
#include <input/Input.h>
#include <renderer/Renderer.h>
#include <sound/SoundSystem.h>

namespace owl::nest {

/**
 * @brief
 *  The input of the running application's engine context: the devices of its window and the injected input. Without
 *  an application (a unit test of an editor class), a Null input of its own.
 * @return The input.
 */
inline auto appInput() -> input::Input& {
	if (app::Application::instanced())
		return app::Application::get().getEngineContext().getInput();
	static input::Input s_detached;
	return s_detached;
}

/**
 * @brief
 *  The sound of the running application's engine context. Without an application (a unit test of an editor class), a
 *  Null sound of its own.
 * @return The sound.
 */
inline auto appSound() -> sound::SoundSystem& {
	if (app::Application::instanced())
		return app::Application::get().getEngineContext().getSound();
	static sound::SoundSystem s_detached;
	return s_detached;
}

/**
 * @brief
 *  The renderer of the running application's engine context. Without an application (a unit test of an editor
 *  class), a Null renderer of its own, never initialised.
 * @return The renderer.
 */
inline auto appRenderer() -> renderer::Renderer& {
	if (app::Application::instanced())
		return app::Application::get().getRenderer();
	static renderer::Renderer s_detached;
	return s_detached;
}

}// namespace owl::nest
