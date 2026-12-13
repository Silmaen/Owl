/**
 * @file SoundStream.h
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace owl::sound::openal {

namespace detail {
struct MemoryFile;
}// namespace detail

/**
 * @brief
 *  What a streamed sound needs to decode its samples: the encoded file and the part played.
 */
struct StreamSource {
	/// The encoded file, shared by every stream of the sound.
	shared<const std::vector<uint8_t>> bytes;
	/// The file, for the messages.
	std::filesystem::path file;
	/// OpenAL format of the decoded samples.
	int32_t format = 0;
	/// Sample rate in Hz.
	int32_t sampleRate = 0;
	/// Channel count.
	int32_t channels = 0;
	/// Whether the samples are decoded as 32-bit floats, else as 16-bit integers.
	bool floating = false;
	/// First frame of the file played.
	int64_t firstFrame = 0;
	/// Frames played, from `firstFrame`.
	int64_t frameCount = 0;
	/// First frame of the loop, relative to `firstFrame`.
	int64_t loopStart = 0;
	/// End frame of the loop, relative to `firstFrame`.
	int64_t loopEnd = 0;
};

/**
 * @brief
 *  One playing instance of a long sound, decoded a quarter of a second at a time into a few queued OpenAL buffers
 *  instead of decoded whole.
 */
class OWL_API SoundStream final {
public:
	SoundStream(const SoundStream&) = delete;

	SoundStream(SoundStream&&) = delete;

	auto operator=(const SoundStream&) -> SoundStream& = delete;

	auto operator=(SoundStream&&) -> SoundStream& = delete;

	/// Buffers queued on the source.
	static constexpr size_t bufferCount = 4;

	/**
	 * @brief
	 *  Open a stream of a sound.
	 * @param[in] iSource The sound to decode.
	 */
	explicit SoundStream(StreamSource iSource);

	~SoundStream();

	/**
	 * @brief
	 *  Whether the decoder and the buffers are ready.
	 * @return True when the stream can play.
	 */
	[[nodiscard]] auto isValid() const -> bool { return mp_file != nullptr && m_buffers[0] != 0; }

	/**
	 * @brief
	 *  Fill the buffers and queue them on a source, from the start of the sound.
	 * @param[in] iSource The OpenAL source, with no buffer.
	 */
	void start(uint32_t iSource);

	/**
	 * @brief
	 *  Refill and queue again the buffers the source played; restarts a source that ran dry before its end.
	 * @param[in] iSource The OpenAL source the stream plays on.
	 */
	void update(uint32_t iSource);

	/**
	 * @brief
	 *  Set whether the sound loops (between its loop points).
	 * @param[in] iLoop True to loop.
	 */
	void setLoop(bool iLoop);

	/**
	 * @brief
	 *  Whether the sound loops.
	 * @return True when it loops.
	 */
	[[nodiscard]] auto isLooping() const -> bool { return m_loop; }

	/**
	 * @brief
	 *  Whether every sample was decoded and the source played them all.
	 * @param[in] iSource The OpenAL source the stream plays on.
	 * @return True once the sound ended.
	 */
	[[nodiscard]] auto isFinished(uint32_t iSource) const -> bool;

private:
	/**
	 * @brief
	 *  Decode the next samples into a buffer.
	 * @param[in] iBuffer The OpenAL buffer.
	 * @return False when no sample is left.
	 */
	auto fill(uint32_t iBuffer) -> bool;

	/**
	 * @brief
	 *  Move the decoder to a frame of the played part.
	 * @param[in] iFrame The frame, relative to the first played one.
	 * @return False when the decoder cannot seek.
	 */
	auto seek(int64_t iFrame) -> bool;

	/// The sound decoded.
	StreamSource m_source;
	/// The encoded bytes as the decoder reads them, with its own cursor.
	uniq<detail::MemoryFile> mp_memory;
	/// The libsndfile decoder (`SNDFILE`).
	void* mp_file = nullptr;
	/// Next frame to decode, relative to the first played one.
	int64_t m_frame = 0;
	/// The queued buffers.
	std::array<uint32_t, bufferCount> m_buffers{};
	/// Decoded samples of one buffer.
	std::vector<char> m_samples;
	/// Whether the sound loops.
	bool m_loop = false;
	/// Whether the decoder reached the end of a sound that does not loop.
	bool m_drained = false;
};

}// namespace owl::sound::openal
