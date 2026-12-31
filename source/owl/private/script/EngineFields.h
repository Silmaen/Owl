/**
 * @file EngineFields.h
 * @author Silmaen
 * @date 27/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "script/ScriptEngine.h"

#include <optional>
#include <string_view>

namespace owl::scene {
class Entity;
}// namespace owl::scene

namespace owl::script {

/**
 * @brief
 *  Field of an engine component a script reads and writes by its scene key (`entity.get_field` / `set_field`): the
 *  `Planet`, `GravitySource`, `Environment`, `Light` and `Spin` fields, and the post process of a `Camera`.
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iField The YAML key of the field.
 * @return The field, typed as a script property; none when the entity lacks the component or the field is unknown.
 */
[[nodiscard]] auto getEngineField(const scene::Entity& iEntity, std::string_view iComponent, std::string_view iField)
		-> std::optional<ScriptProperty>;

/**
 * @brief
 *  Write a field given by `getEngineField`; a changed `Planet` builds its surface on the workers of its scene.
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iField The field with its new value.
 * @return False when the entity lacks the component, the field is unknown or the value is not one of the field.
 */
auto setEngineField(const scene::Entity& iEntity, std::string_view iComponent, const ScriptProperty& iField) -> bool;

/**
 * @brief
 *  Read a `double` field of an engine component at full precision.
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iField The YAML key of the field.
 * @return The value; none when the entity lacks the component or the field, or the field is not a double.
 */
[[nodiscard]] auto getEngineNumber(const scene::Entity& iEntity, std::string_view iComponent, std::string_view iField)
		-> std::optional<double>;

/**
 * @brief
 *  Write a `double` field of an engine component at full precision, with the side effects of `setEngineField`.
 * @param[in] iEntity The entity.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iField The YAML key of the field.
 * @param[in] iValue The new value.
 * @return False when the entity lacks the component or the field, or the field is not a double.
 */
auto setEngineNumber(const scene::Entity& iEntity, std::string_view iComponent, std::string_view iField, double iValue)
		-> bool;

}// namespace owl::script
