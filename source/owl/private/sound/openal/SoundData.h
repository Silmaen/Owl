/**
 * @file SoundData.h
 * @author Silmaen
 * @date 11/5/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "SoundStream.h"
#include "sound/SoundData.h"

#include <cstddef>
#include <cstdint>

namespace owl::sound::openal {

/// Decoded size above which a sound is streamed, about 24 s of 16-bit stereo at 44.1 kHz.
constexpr size_t g_streamThreshold = size_t{4} << 20u;

/**
 * @brief
 *  Class representing what's required for playing sound.
 */
class OWL_API SoundData final : public sound::SoundData {
public:
	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iSpecifications The specifications.
	 */
	explicit SoundData(const Specification& iSpecifications);

	~SoundData() override;

	SoundData(const SoundData&) = delete;

	SoundData(SoundData&&) = delete;

	auto operator=(const SoundData&) -> SoundData& = delete;

	auto operator=(SoundData&&) -> SoundData& = delete;

	/**
	 * @brief
	 *  Get the system id.
	 * @return The system id.
	 */
	[[nodiscard]] auto getSystemId() const -> uint64_t override { return m_buffer; }

	/**
	 * @brief
	 *  What a stream of this sound decodes, for a sound too long to be decoded whole.
	 * @return The stream source, null for a sound decoded in its buffer.
	 */
	[[nodiscard]] auto getStreamSource() const -> const StreamSource* { return mp_stream.get(); }

private:
	/// OpenAL buffer object name holding the decoded PCM samples, 0 for a streamed sound.
	uint32_t m_buffer = 0;
	/// What the streams of a long sound decode, null for a sound decoded whole.
	uniq<StreamSource> mp_stream;
};

}// namespace owl::sound::openal
