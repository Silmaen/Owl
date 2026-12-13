/**
 * @file SoundStream.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "MemoryFile.h"
#include "SoundStream.h"
#include "core/external/openal.h"

#include <sndfile.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace owl::sound::openal {

namespace {

// Frames decoded into one buffer: a quarter of a second.
auto chunkFrames(const StreamSource& iSource) -> int64_t { return std::max(1, iSource.sampleRate / 4); }

auto frameBytes(const StreamSource& iSource) -> size_t {
	return static_cast<size_t>(iSource.channels) * (iSource.floating ? sizeof(float) : sizeof(int16_t));
}

}// namespace

SoundStream::SoundStream(StreamSource iSource) : m_source{std::move(iSource)} {
	auto io = detail::memoryIo();
	// The cursor of the decoder lives in the stream: every stream of the sound reads the shared bytes on its own.
	auto memory = mkUniq<detail::MemoryFile>(detail::MemoryFile{.bytes = m_source.bytes.get(), .position = 0});
	SF_INFO info{};
	mp_file = sf_open_virtual(&io, SFM_READ, &info, memory.get());
	if (mp_file == nullptr) {
		OWL_CORE_WARN("SoundStream: Cannot decode '{}'.", m_source.file.string())
		return;
	}
	mp_memory = std::move(memory);
	m_samples.resize(static_cast<size_t>(chunkFrames(m_source)) * frameBytes(m_source));
	alGetError();
	alGenBuffers(static_cast<ALsizei>(m_buffers.size()), m_buffers.data());
	if (const ALenum err = alGetError(); err != AL_NO_ERROR) {
		OWL_CORE_WARN("SoundStream: Cannot create the buffers of '{}': {}.", m_source.file.string(), alGetString(err))
		m_buffers.fill(0);
	}
}

SoundStream::~SoundStream() {
	if (m_buffers[0] != 0)
		alDeleteBuffers(static_cast<ALsizei>(m_buffers.size()), m_buffers.data());
	if (mp_file != nullptr)
		sf_close(static_cast<SNDFILE*>(mp_file));
}

auto SoundStream::seek(const int64_t iFrame) -> bool {
	m_frame = iFrame;
	if (sf_seek(static_cast<SNDFILE*>(mp_file), m_source.firstFrame + iFrame, SEEK_SET) >= 0)
		return true;
	OWL_CORE_WARN("SoundStream: Cannot seek in '{}'.", m_source.file.string())
	return false;
}

auto SoundStream::fill(const uint32_t iBuffer) -> bool {
	auto* file = static_cast<SNDFILE*>(mp_file);
	const int64_t wanted = chunkFrames(m_source);
	const size_t bytesPerFrame = frameBytes(m_source);
	int64_t decoded = 0;
	while (decoded < wanted && !m_drained) {
		const int64_t end = m_loop ? m_source.loopEnd : m_source.frameCount;
		if (m_frame >= end) {
			if (!m_loop || !seek(m_source.loopStart)) {
				m_drained = true;
				break;
			}
			continue;
		}
		const int64_t count = std::min(wanted - decoded, end - m_frame);
		char* target = m_samples.data() + static_cast<size_t>(decoded) * bytesPerFrame;
		const sf_count_t got = m_source.floating ? sf_readf_float(file, reinterpret_cast<float*>(target), count)
												 : sf_readf_short(file, reinterpret_cast<int16_t*>(target), count);
		if (got <= 0) {
			m_frame = end;
			if (!m_loop)
				m_drained = true;
			continue;
		}
		decoded += got;
		m_frame += got;
	}
	if (decoded == 0)
		return false;
	alBufferData(iBuffer, m_source.format, m_samples.data(),
				 static_cast<ALsizei>(static_cast<size_t>(decoded) * bytesPerFrame), m_source.sampleRate);
	return true;
}

void SoundStream::start(const uint32_t iSource) {
	m_drained = false;
	if (!isValid() || !seek(0))
		return;
	for (const auto buffer: m_buffers) {
		if (!fill(buffer))
			break;
		alSourceQueueBuffers(iSource, 1, &buffer);
	}
}

void SoundStream::update(const uint32_t iSource) {
	if (!isValid())
		return;
	ALint processed = 0;
	alGetSourcei(iSource, AL_BUFFERS_PROCESSED, &processed);
	for (ALint i = 0; i < processed; ++i) {
		ALuint buffer = 0;
		alSourceUnqueueBuffers(iSource, 1, &buffer);
		if (fill(buffer))
			alSourceQueueBuffers(iSource, 1, &buffer);
	}
	ALint state = 0;
	ALint queued = 0;
	alGetSourcei(iSource, AL_SOURCE_STATE, &state);
	alGetSourcei(iSource, AL_BUFFERS_QUEUED, &queued);
	if (state == AL_STOPPED && queued > 0)
		alSourcePlay(iSource);
}

void SoundStream::setLoop(const bool iLoop) {
	m_loop = iLoop;
	if (iLoop)
		m_drained = false;
}

auto SoundStream::isFinished(const uint32_t iSource) const -> bool {
	if (!isValid())
		return true;
	if (!m_drained)
		return false;
	ALint state = 0;
	alGetSourcei(iSource, AL_SOURCE_STATE, &state);
	return state == AL_STOPPED;
}

}// namespace owl::sound::openal
