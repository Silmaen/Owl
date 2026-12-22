/**
 * @file UnknownComponents.h
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"
#include "core/Serializer.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  The components of an entity whose key no registered component has (a component of an extension pack that is not
 *  mounted), kept as their YAML text: written back under their own key as they were read, copied with the entity.
 *
 * The component has no YAML key of its own: the entity map holds each kept component at its key.
 */
struct OWL_API UnknownComponents {
	/// A component kept as it was read.
	struct Entry {
		/// Key of the component in the entity map (`demo.bounty.Bounty`).
		std::string key;
		/// Its value, as YAML text.
		std::string yaml;
		/**
		 * @brief
		 *  Comparison operator.
		 * @param[in] iOther The other entry.
		 * @return True when both entries are the same.
		 */
		auto operator==(const Entry& iOther) const -> bool = default;
	};
	/// The kept components, in the order of the entity map.
	std::vector<Entry> entries;

	/**
	 * @brief
	 *  Get the YAML key for this component: no entity map holds it, its entries go at their own keys.
	 * @return The key.
	 */
	static auto key() -> const char* { return "UnknownComponents"; }

	/**
	 * @brief
	 *  Write each entry at its key into the current entity map.
	 * @param[in] iOut The YAML context.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Write the entries at their keys, but those the predicate skips.
	 * @param[in] iOut The YAML context.
	 * @param[in] iSkip Whether to leave out the entry of a key (a component the entity now has).
	 */
	void serializeExcept(const core::Serializer& iOut, const std::function<bool(std::string_view)>& iSkip) const;

	/**
	 * @brief
	 *  Read entries from a map of keys to values (the keys of an entity map no registered component knows).
	 * @param[in] iNode The YAML node.
	 */
	void deserialize(const core::Serializer& iNode);

	/**
	 * @brief
	 *  Find the entry of a key.
	 * @param[in] iKey The key.
	 * @return The entry, nullptr when the key is not kept.
	 */
	[[nodiscard]] auto find(std::string_view iKey) const -> const Entry*;
};

}// namespace owl::scene::component
