/**
 * @file Bytes.h
 * @author Silmaen
 * @date 12/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace owl::nest::packaging {

/// Raw bytes of a file being written.
using Bytes = std::vector<uint8_t>;

/**
 * @brief
 *  Append a little-endian 16-bit value.
 * @param[in,out] ioOut The bytes appended to.
 * @param[in] iValue The value; its low 16 bits are written.
 */
inline void putU16(Bytes& ioOut, const uint32_t iValue) {
	ioOut.push_back(static_cast<uint8_t>(iValue));
	ioOut.push_back(static_cast<uint8_t>(iValue >> 8u));
}

/**
 * @brief
 *  Append a little-endian 32-bit value.
 * @param[in,out] ioOut The bytes appended to.
 * @param[in] iValue The value.
 */
inline void putU32(Bytes& ioOut, const uint32_t iValue) {
	for (uint32_t i = 0; i < 4; ++i) ioOut.push_back(static_cast<uint8_t>(iValue >> (8 * i)));
}

/**
 * @brief
 *  Append a little-endian 64-bit value.
 * @param[in,out] ioOut The bytes appended to.
 * @param[in] iValue The value.
 */
inline void putU64(Bytes& ioOut, const uint64_t iValue) {
	for (uint32_t i = 0; i < 8; ++i) ioOut.push_back(static_cast<uint8_t>(iValue >> (8 * i)));
}

/**
 * @brief
 *  Overwrite a little-endian 32-bit value already in the bytes.
 * @param[in,out] ioData The bytes, holding at least `iOffset + 4`.
 * @param[in] iOffset Position of the value.
 * @param[in] iValue The value.
 */
inline void setU32(Bytes& ioData, const size_t iOffset, const uint32_t iValue) {
	for (uint32_t i = 0; i < 4; ++i) ioData[iOffset + i] = static_cast<uint8_t>(iValue >> (8 * i));
}

/**
 * @brief
 *  Read a little-endian integer.
 * @param[in] iData The first byte of the integer.
 * @param[in] iBytes Its width in bytes, up to 8.
 * @return The value.
 */
[[nodiscard]] inline auto readLe(const uint8_t* iData, const size_t iBytes) -> uint64_t {
	uint64_t value = 0;
	for (size_t i = 0; i < iBytes; ++i) value |= static_cast<uint64_t>(iData[i]) << (8U * i);
	return value;
}

/**
 * @brief
 *  Read a little-endian 16-bit value.
 * @param[in] iData The bytes, holding at least `iOffset + 2`.
 * @param[in] iOffset Position of the value.
 * @return The value.
 */
[[nodiscard]] inline auto readU16(const std::span<const uint8_t> iData, const size_t iOffset) -> uint32_t {
	return static_cast<uint32_t>(readLe(iData.data() + iOffset, 2));
}

/**
 * @brief
 *  Read a little-endian 32-bit value.
 * @param[in] iData The bytes, holding at least `iOffset + 4`.
 * @param[in] iOffset Position of the value.
 * @return The value.
 */
[[nodiscard]] inline auto readU32(const std::span<const uint8_t> iData, const size_t iOffset) -> uint32_t {
	return static_cast<uint32_t>(readLe(iData.data() + iOffset, 4));
}

/**
 * @brief
 *  The whole content of a file.
 * @param[in] iFile The file to read.
 * @return Its bytes, or nothing (with a warning) when it cannot be read.
 */
[[nodiscard]] auto readBytes(const std::filesystem::path& iFile) -> std::optional<Bytes>;

/**
 * @brief
 *  Write a whole file atomically, its parent folders created: the target holds the new bytes or its old content.
 * @param[in] iFile The file to create or replace.
 * @param[in] iContent The bytes to write.
 * @return True once the bytes are on the device; false (with a warning) on any failure.
 */
[[nodiscard]] auto writeBytes(const std::filesystem::path& iFile, std::span<const uint8_t> iContent) -> bool;

}// namespace owl::nest::packaging
