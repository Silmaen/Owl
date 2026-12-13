/**
 * @file MemoryFile.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <sndfile.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace owl::sound::openal::detail {

/**
 * @brief
 *  An encoded sound libsndfile reads from memory: a pack entry or a file read whole.
 */
struct MemoryFile {
	const std::vector<uint8_t>* bytes = nullptr;///< The encoded sound.
	sf_count_t position = 0;///< Read cursor.
};

/**
 * @brief
 *  Size of the sound.
 * @param[in] iUser The `MemoryFile`.
 * @return The size in bytes.
 */
inline auto memoryLength(void* iUser) -> sf_count_t {
	return static_cast<sf_count_t>(static_cast<MemoryFile*>(iUser)->bytes->size());
}

/**
 * @brief
 *  Move the read cursor.
 * @param[in] iOffset The offset.
 * @param[in] iWhence `SEEK_SET`, `SEEK_CUR` or `SEEK_END`.
 * @param[in] iUser The `MemoryFile`.
 * @return The new cursor.
 */
inline auto memorySeek(const sf_count_t iOffset, const int iWhence, void* iUser) -> sf_count_t {
	auto* file = static_cast<MemoryFile*>(iUser);
	const auto size = static_cast<sf_count_t>(file->bytes->size());
	sf_count_t target = iOffset;
	if (iWhence == SEEK_CUR)
		target += file->position;
	else if (iWhence == SEEK_END)
		target += size;
	file->position = std::clamp<sf_count_t>(target, 0, size);
	return file->position;
}

/**
 * @brief
 *  Read bytes at the cursor.
 * @param[out] oBuffer The bytes read.
 * @param[in] iCount The bytes wanted.
 * @param[in] iUser The `MemoryFile`.
 * @return The bytes read.
 */
inline auto memoryRead(void* oBuffer, const sf_count_t iCount, void* iUser) -> sf_count_t {
	auto* file = static_cast<MemoryFile*>(iUser);
	const auto count = std::clamp<sf_count_t>(iCount, 0, static_cast<sf_count_t>(file->bytes->size()) - file->position);
	std::memcpy(oBuffer, file->bytes->data() + file->position, static_cast<size_t>(count));
	file->position += count;
	return count;
}

/**
 * @brief
 *  Refuse to write.
 * @return 0.
 */
inline auto memoryWrite(const void* /*iBuffer*/, sf_count_t /*iCount*/, void* /*iUser*/) -> sf_count_t { return 0; }

/**
 * @brief
 *  Get the read cursor.
 * @param[in] iUser The `MemoryFile`.
 * @return The cursor.
 */
inline auto memoryTell(void* iUser) -> sf_count_t { return static_cast<MemoryFile*>(iUser)->position; }

/**
 * @brief
 *  The libsndfile callbacks reading a `MemoryFile`.
 * @return The callbacks.
 */
inline auto memoryIo() -> SF_VIRTUAL_IO {
	return {.get_filelen = memoryLength,
			.seek = memorySeek,
			.read = memoryRead,
			.write = memoryWrite,
			.tell = memoryTell};
}

}// namespace owl::sound::openal::detail
