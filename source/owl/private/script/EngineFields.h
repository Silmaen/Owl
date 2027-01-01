/**
 * @file EngineFields.h
 * @author Silmaen
 * @date 27/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "script/ScriptEngine.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace owl::scene {
class Entity;
}// namespace owl::scene

namespace owl::script {

/**
 * @brief
 *  Engine component whose fields a script reaches by their scene key.
 */
enum struct EngineComponent : uint8_t {
	Planet,///< The `Planet` component.
	GravitySource,///< The `GravitySource` component.
	Environment,///< The `Environment` component.
	Light,///< The `Light` component.
	Spin,///< The `Spin` component.
	Camera,///< The post process of a `Camera` component.
};

/**
 * @brief
 *  A field of an engine component, resolved once from its keys so that each read or write skips the lookup.
 *  It holds no entity and no pointer into a component: it stays valid for the life of the program, as it points into
 *  static tables.
 */
struct EngineFieldRef {
	/// Component the field belongs to.
	EngineComponent component{EngineComponent::Planet};
	/// Script type of the field.
	ScriptPropertyType type{ScriptPropertyType::Float};
	/// Scene key of the field.
	std::string_view name;
	/// Accessors of the field, opaque to the callers.
	const void* field{nullptr};
};

/**
 * @brief
 *  Resolve a field of an engine component by the keys of the component and of the field.
 * @param[in] iComponent The YAML key of the component.
 * @param[in] iField The scene key of the field.
 * @return The reference to the field; none for a component or a field the engine does not reach this way.
 */
[[nodiscard]] auto resolveEngineField(std::string_view iComponent, std::string_view iField)
		-> std::optional<EngineFieldRef>;

/**
 * @brief
 *  Empty value of a script type, with the alternative the readers of a field expect.
 * @param[in] iType The script type.
 * @return The value, zero or empty.
 */
[[nodiscard]] auto defaultValueOf(ScriptPropertyType iType) -> ScriptValue;

/**
 * @brief
 *  Read a field resolved by `resolveEngineField` as a script value.
 * @param[in] iEntity The entity.
 * @param[in] iField The resolved field.
 * @return The value; none when the entity lacks the component. A `Spin` angle is the exact angle of the last tick.
 */
[[nodiscard]] auto readEngineValue(const scene::Entity& iEntity, const EngineFieldRef& iField)
		-> std::optional<ScriptValue>;

/**
 * @brief
 *  Read a field resolved by `resolveEngineField` at full precision, when it is a double.
 * @param[in] iEntity The entity.
 * @param[in] iField The resolved field.
 * @return The value; none when the entity lacks the component or the field is not a double.
 */
[[nodiscard]] auto readEngineNumber(const scene::Entity& iEntity, const EngineFieldRef& iField)
		-> std::optional<double>;

/**
 * @brief
 *  Write a field resolved by `resolveEngineField`, with the settling of its component (a changed `Planet` builds its
 *  surface on the workers of its scene).
 * @param[in] iEntity The entity.
 * @param[in] iField The resolved field.
 * @param[in] iValue The value, of the type of the field as `defaultValueOf` gives it.
 * @return False when the entity lacks the component or the value is not one of the field.
 */
auto writeEngineValue(const scene::Entity& iEntity, const EngineFieldRef& iField, const ScriptValue& iValue) -> bool;

/**
 * @brief
 *  Write a double field resolved by `resolveEngineField`, with the settling of `writeEngineValue`.
 * @param[in] iEntity The entity.
 * @param[in] iField The resolved field.
 * @param[in] iValue The new value.
 * @return False when the entity lacks the component or the field is not a double.
 */
auto writeEngineNumber(const scene::Entity& iEntity, const EngineFieldRef& iField, double iValue) -> bool;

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
