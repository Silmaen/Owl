/**
 * @file YamlSerializers.h
 * @author Silmaen
 * @date 10/27/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/YamlEmitter.h"
#include "core/YamlNode.h"
#include "math/vectors.h"

#include <cstddef>


namespace owl::core {

/**
 * @brief
 *  Stream a vector into a YAML emitter as an inline flow sequence.
 * @tparam T Stored scalar type.
 * @tparam N Dimension.
 * @param[in,out] ioOut Target emitter.
 * @param[in] iVect Vector to emit.
 * @return The emitter (for chaining).
 */
template<typename T, std::size_t N>
auto operator<<(YamlEmitter& ioOut, const math::Vector<T, N>& iVect) -> YamlEmitter& {
	ioOut << yaml::Flow << yaml::BeginSeq;
	for (std::size_t index = 0; index < N; ++index) ioOut << iVect[index];
	return ioOut << yaml::EndSeq;
}

/**
 * @brief
 *  Vectors: a sequence of exactly `N` numbers.
 * @tparam T Stored scalar type.
 * @tparam N Dimension.
 */
template<typename T, std::size_t N>
struct YamlRead<math::Vector<T, N>> {
	/**
	 * @brief
	 *  Decode a node.
	 * @param[in] iNode The node, expected to be an `N`-element sequence.
	 * @param[out] oValue The vector.
	 * @return True on success.
	 */
	static auto decode(const YamlNode& iNode, math::Vector<T, N>& oValue) -> bool {
		if (!iNode.isSequence() || iNode.size() != N)
			return false;
		for (std::size_t index = 0; index < N; ++index) oValue[index] = iNode[index].template as<T>();
		return true;
	}
};

}// namespace owl::core
