/**
 * @file ID.h
 * @author Silmaen
 * @date 14/01/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/UUID.h"

/**
 * @brief
 *  namespace for the scene components.
 */
namespace owl::scene::component {
/**
 * @brief
 *  Class for the entity's ID.
 */
struct OWL_API ID {
	/// Written by the entity itself, carried by every entity, never copied.
	static constexpr ComponentTraits traits{.serializable = false, .optional = false, .copiable = false};

	/// The ID.
	core::UUID id;
};

}// namespace owl::scene::component
