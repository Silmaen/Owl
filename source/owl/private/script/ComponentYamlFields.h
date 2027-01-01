/**
 * @file ComponentYamlFields.h
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/external/lua.h"
#include "scene/Entity.h"

#include <string_view>

namespace owl::script {

/**
 * @brief
 *  Push the value of a field of any registered component, read from what the component writes in a scene file.
 *
 * The path is the YAML key of the field, dotted through maps and lists (`shells.1.opacity`, lists from 1): a map
 * becomes a table, a list an array, a scalar a boolean, a number or a string.
 * @param[in] iState The Lua state.
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iPath The path of the field.
 * @return True when a value was pushed, false (nothing pushed) without such a component or field.
 */
auto pushComponentYamlField(lua_State* iState, const scene::Entity& iEntity, std::string_view iComponent,
							std::string_view iPath) -> bool;

/**
 * @brief
 *  Whether a path names a field of a registered component in its scene file form, read now.
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iPath The path of the field (`pushComponentYamlField`).
 * @return True when the component is on the entity and the file form holds the path.
 */
[[nodiscard]] auto componentYamlPathExists(const scene::Entity& iEntity, std::string_view iComponent,
										   std::string_view iPath) -> bool;

/**
 * @brief
 *  Write a field of any registered component through its scene file form, then read the component back from it, as
 *  an edit in Owl Nest during Play does.
 * @param[in] iState The Lua state.
 * @param[in] iValueIndex Stack index of the value: a boolean, number, string or table (array or map).
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iPath The path of the field (`pushComponentYamlField`); its last key may be one the file leaves out.
 * @return False without such a component or field, or when the component does not keep the value.
 */
auto setComponentYamlField(lua_State* iState, int iValueIndex, const scene::Entity& iEntity,
						   std::string_view iComponent, std::string_view iPath) -> bool;

}// namespace owl::script
