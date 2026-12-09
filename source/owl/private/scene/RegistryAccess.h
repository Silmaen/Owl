/**
 * @file RegistryAccess.h
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "scene/Scene.h"

#include <entt/entt.hpp>

namespace owl::scene {

/**
 * @brief
 *  The ECS store of a scene, for the engine internals only.
 *
 * The systems, the physics and script bridges, the serializers and the renderer layers need what a view does not
 * give (groups, storages, signals, emplace on a handle): they reach the store through this private header. The
 * public API (`Scene::view`, `Scene::isValid`, `Entity`) is what the editor and the games use.
 */
struct RegistryAccess {
	/**
	 * @brief
	 *  The store of a scene.
	 * @param[in,out] ioScene The scene.
	 * @return Its registry.
	 */
	[[nodiscard]] static auto get(Scene& ioScene) -> entt::registry& { return ioScene.m_registry; }

	/**
	 * @brief
	 *  The store of a scene, read-only.
	 * @param[in] iScene The scene.
	 * @return Its registry.
	 */
	[[nodiscard]] static auto get(const Scene& iScene) -> const entt::registry& { return iScene.m_registry; }
};

}// namespace owl::scene
