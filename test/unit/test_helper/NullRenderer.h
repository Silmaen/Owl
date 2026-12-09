/**
 * @file NullRenderer.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <renderer/Renderer.h>

namespace owl::test {

/**
 * @brief
 *  A renderer on the Null graphics API shared by the tests that only need one to create or load GPU objects (a
 *  tileset, a texture), never initialised and never destroyed so no test depends on the order of the static teardown.
 * @return The renderer.
 */
inline auto nullRenderer() -> renderer::Renderer& {
	static auto* const renderer =
			new renderer::Renderer(renderer::gpu::RenderAPI::Type::Null);// NOLINT(*-owning-memory)
	return *renderer;
}

}// namespace owl::test
