/**
 * @file BoundFields.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "EngineFields.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace owl::script {

/**
 * @brief
 *  How a bound field reaches its value.
 */
enum struct BoundFieldKind : uint8_t {
	Engine,///< A field of an engine component, resolved to its accessors.
	Scripted,///< A field of a component declared by a mod.
	Yaml,///< A path of the scene file form of a component.
};

/**
 * @brief
 *  A field bound by `entity.bind_field`: the entity as a handle and the accessor resolved once. It holds no pointer
 *  into a component, so a component the ECS moves or removes is looked up again at each read or write.
 */
struct BoundField {
	/// How the value is reached.
	BoundFieldKind kind{BoundFieldKind::Yaml};
	/// Entity handle of the scene the field was bound in.
	uint64_t entity{0};
	/// YAML key of the component.
	std::string component;
	/// Scene key of the field (`Engine`, `Scripted`) or the YAML path (`Yaml`).
	std::string path;
	/// Resolved field of an engine component (`Engine`).
	EngineFieldRef engine{};
	/// Position of the field in its component, checked against its name before use (`Scripted`).
	size_t index{0};
};

/**
 * @brief
 *  The fields bound in the scene of one Lua state.
 *
 * A handle is the generation of the binding times `g_slotCount`, plus the slot of the field from one. Rebinding the
 * scene starts a new generation, so a handle of the previous scene resolves to nothing.
 */
class BoundFields final {
public:
	/// Fields one generation can hold, the slot of a handle fits in the bits under it.
	static constexpr uint64_t g_slotCount = uint64_t{1} << 20U;

	/**
	 * @brief
	 *  Forget every field and start a new generation.
	 */
	void reset() {
		++m_generation;
		m_fields.clear();
	}

	/**
	 * @brief
	 *  Store a field of the current generation.
	 * @param[in] iField The field.
	 * @return Its handle, none when the generation is full.
	 */
	[[nodiscard]] auto add(BoundField iField) -> std::optional<int64_t> {
		if (m_fields.size() + 1 >= g_slotCount)
			return std::nullopt;
		m_fields.push_back(std::move(iField));
		return static_cast<int64_t>(m_generation * g_slotCount + m_fields.size());
	}

	/**
	 * @brief
	 *  The field of a handle of the current generation.
	 * @param[in] iHandle The handle, as a number.
	 * @return The field, nullptr for a handle of another generation or one that names no slot.
	 */
	[[nodiscard]] auto find(const double iHandle) const -> const BoundField* {
		if (!(iHandle >= 1.0) || std::floor(iHandle) != iHandle || iHandle >= 9.0e15)
			return nullptr;
		const auto handle = static_cast<uint64_t>(iHandle);
		if (handle / g_slotCount != m_generation)
			return nullptr;
		const auto slot = handle % g_slotCount;
		return slot >= 1 && slot <= m_fields.size() ? &m_fields[static_cast<size_t>(slot - 1)] : nullptr;
	}

private:
	/// Generation of the handles handed out now.
	uint64_t m_generation{0};
	/// Fields of the generation, slot = index + 1.
	std::vector<BoundField> m_fields;
};

}// namespace owl::script
