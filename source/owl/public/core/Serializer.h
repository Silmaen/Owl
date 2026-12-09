/**
 * @file Serializer.h
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

namespace owl::app {
class EngineContext;
}// namespace owl::app

namespace owl::core {

struct SerializerImpl;

/**
 * @brief
 *  Frontend class for serializing anything.
 */
class OWL_API Serializer {
public:
	/**
	 * @brief
	 *  Default constructor.
	 */
	Serializer();

	/**
	 * @brief
	 *  Get access to the backend implementation.
	 * @return The backend implementation.
	 */
	[[nodiscard]] auto getImpl() const -> const shared<SerializerImpl>&;

	/**
	 * @brief
	 *  Give the engine context of the scene being read: a component resolves its assets with it (textures through the
	 *  renderer of the context).
	 * @param[in] iContext The engine context, null outside a scene.
	 */
	void setEngineContext(app::EngineContext* iContext) const;

	/**
	 * @brief
	 *  The engine context of the scene being read.
	 * @return The engine context, null outside a scene.
	 */
	[[nodiscard]] auto getEngineContext() const -> app::EngineContext*;

private:
	/// Pimpl backend (rapidyaml emitter and nodes, hidden from the public API).
	shared<SerializerImpl> mp_impl;
};

}// namespace owl::core
