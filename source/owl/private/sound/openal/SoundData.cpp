/**
 * @file SoundData.cpp
 * @author Silmaen
 * @date 11/5/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "SoundData.h"

#include "core/external/openal.h"
#include "data/assets/AssetSearchPaths.h"

#include <sndfile.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace owl::sound::openal {

enum struct SoundDataType : uint8_t {
	Unsupported,
	Float,
	Int16,
	Ima4,
	MsAdpcm,
};

namespace {

// libsndfile reads the sound from memory: a pack entry or a file read whole.
struct MemoryFile {
	const std::vector<uint8_t>* bytes = nullptr;///< The encoded sound.
	sf_count_t position = 0;///< Read cursor.
};

auto memoryLength(void* iUser) -> sf_count_t {
	return static_cast<sf_count_t>(static_cast<MemoryFile*>(iUser)->bytes->size());
}

auto memorySeek(const sf_count_t iOffset, const int iWhence, void* iUser) -> sf_count_t {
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

auto memoryRead(void* oBuffer, const sf_count_t iCount, void* iUser) -> sf_count_t {
	auto* file = static_cast<MemoryFile*>(iUser);
	const auto count = std::clamp<sf_count_t>(iCount, 0, static_cast<sf_count_t>(file->bytes->size()) - file->position);
	std::memcpy(oBuffer, file->bytes->data() + file->position, static_cast<size_t>(count));
	file->position += count;
	return count;
}

auto memoryWrite(const void* /*iBuffer*/, sf_count_t /*iCount*/, void* /*iUser*/) -> sf_count_t { return 0; }

auto memoryTell(void* iUser) -> sf_count_t { return static_cast<MemoryFile*>(iUser)->position; }

auto sfFormatConvert(const int iSfFormat) -> SoundDataType {
	switch (iSfFormat & SF_FORMAT_SUBMASK) {
		case SF_FORMAT_PCM_24:
		case SF_FORMAT_PCM_32:
		case SF_FORMAT_FLOAT:
		case SF_FORMAT_DOUBLE:
		case SF_FORMAT_VORBIS:
		case SF_FORMAT_OPUS:
		case SF_FORMAT_ALAC_20:
		case SF_FORMAT_ALAC_24:
		case SF_FORMAT_ALAC_32:
		case 0x0080 /*SF_FORMAT_MPEG_LAYER_I*/:
		case 0x0081 /*SF_FORMAT_MPEG_LAYER_II*/:
		case 0x0082 /*SF_FORMAT_MPEG_LAYER_III*/:
			if (alIsExtensionPresent("AL_EXT_FLOAT32") == AL_TRUE)
				return SoundDataType::Float;
			return SoundDataType::Unsupported;
		case SF_FORMAT_IMA_ADPCM:
			if ((iSfFormat & SF_FORMAT_TYPEMASK) == SF_FORMAT_WAV && alIsExtensionPresent("AL_EXT_IMA4") == AL_TRUE &&
				alIsExtensionPresent("AL_SOFT_block_alignment") == AL_TRUE)
				return SoundDataType::Ima4;
			return SoundDataType::Unsupported;
		case SF_FORMAT_MS_ADPCM:
			if ((iSfFormat & SF_FORMAT_TYPEMASK) == SF_FORMAT_WAV &&
				alIsExtensionPresent("AL_SOFT_MSADPCM") == AL_TRUE &&
				alIsExtensionPresent("AL_SOFT_block_alignment") == AL_TRUE)
				return SoundDataType::MsAdpcm;
			return SoundDataType::Unsupported;
		default:
			return SoundDataType::Int16;
	}
}

auto toFrame(const float iSeconds, const int iRate) -> sf_count_t {
	return static_cast<sf_count_t>(static_cast<double>(iSeconds) * static_cast<double>(iRate));
}

// First frame and number of frames the trim keeps.
auto getPlayedFrames(const sound::SoundData::Specification& iSpec, const sf_count_t iFrames, const int iRate)
		-> std::pair<sf_count_t, sf_count_t> {
	const auto first = std::clamp<sf_count_t>(toFrame(iSpec.trimStart, iRate), 0, iFrames);
	const auto last =
			iSpec.trimEnd > 0.f ? std::clamp<sf_count_t>(toFrame(iSpec.trimEnd, iRate), first, iFrames) : iFrames;
	return {first, last - first};
}

// Loop points in frames of the played part, when the loop is narrower than it.
auto getLoopFrames(const sound::SoundData::Specification& iSpec, const sf_count_t iFirst, const sf_count_t iCount,
				   const int iRate) -> std::optional<std::pair<sf_count_t, sf_count_t>> {
	if (iSpec.loopStart <= 0.f && iSpec.loopEnd <= 0.f)
		return std::nullopt;
	const auto start = std::clamp<sf_count_t>(toFrame(iSpec.loopStart, iRate) - iFirst, 0, iCount - 1);
	const auto end = iSpec.loopEnd > 0.f
							 ? std::clamp<sf_count_t>(toFrame(iSpec.loopEnd, iRate) - iFirst, start + 1, iCount)
							 : iCount;
	return std::pair{start, end};
}

// Seeks to the first frame the trim keeps; block-compressed samples cannot be cut at any frame, so they are decoded.
auto seekPlayedPart(SNDFILE* ioFile, const sound::SoundData::Specification& iSpec, const SF_INFO& iInfo,
					SoundDataType& ioFormat) -> std::optional<std::pair<sf_count_t, sf_count_t>> {
	const auto played = getPlayedFrames(iSpec, iInfo.frames, iInfo.samplerate);
	if (played.second < 1) {
		OWL_CORE_WARN("SoundData: Trim of '{}' leaves no sample.", iSpec.file.string())
		return std::nullopt;
	}
	if (played.second != iInfo.frames && (ioFormat == SoundDataType::Ima4 || ioFormat == SoundDataType::MsAdpcm))
		ioFormat = SoundDataType::Int16;
	if (played.first > 0 && sf_seek(ioFile, played.first, SEEK_SET) < 0) {
		OWL_CORE_WARN("SoundData: Cannot seek in '{}'.", iSpec.file.string())
		return std::nullopt;
	}
	return played;
}

void setLoopPoints(const ALuint iBuffer, const sound::SoundData::Specification& iSpec, const sf_count_t iFirst,
				   const sf_count_t iCount, const int iRate) {
	const auto loop = getLoopFrames(iSpec, iFirst, iCount, iRate);
	if (!loop.has_value() || alIsExtensionPresent("AL_SOFT_loop_points") != AL_TRUE)
		return;
	const std::array points{static_cast<ALint>(loop->first), static_cast<ALint>(loop->second)};
	alBufferiv(iBuffer, AL_LOOP_POINTS_SOFT, points.data());
	if (const ALenum err = alGetError(); err != AL_NO_ERROR)
		OWL_CORE_WARN("SoundData: Loop points of '{}' refused: {}.", iSpec.file.string(), alGetString(err))
}

auto alFormatName(const ALenum iFormat) -> std::string {
	switch (iFormat) {
		case AL_FORMAT_MONO8:
			return "mono8";
		case AL_FORMAT_MONO16:
			return "mono16";
		case AL_FORMAT_STEREO8:
			return "stereo8";
		case AL_FORMAT_STEREO16:
			return "stereo16";
		case AL_FORMAT_MONO_FLOAT32:
			return "monoFloat32";
		case AL_FORMAT_STEREO_FLOAT32:
			return "stereoFloat32";
		case AL_FORMAT_MONO_IMA4:
			return "monoIma4";
		case AL_FORMAT_STEREO_IMA4:
			return "stereoIma4";
		case AL_FORMAT_MONO_MSADPCM_SOFT:
			return "monoMSADPCM";
		case AL_FORMAT_STEREO_MSADPCM_SOFT:
			return "stereoMSADPCM";
		case AL_FORMAT_BFORMAT2D_16:
			return "bf2D16";
		case AL_FORMAT_BFORMAT2D_FLOAT32:
			return "bf2D32";
		case AL_FORMAT_BFORMAT3D_16:
			return "bf3D16";
		case AL_FORMAT_BFORMAT3D_FLOAT32:
			return "bf3D32";
		default:
			return "unknown";
	}
}

struct BlockAlign {
	ALint byteBlock = 0;
	ALint sampleBlock = 0;
};

auto readBlockAlign(SNDFILE* const iFile, const SF_INFO& iInfo, SoundDataType& ioFormat, BlockAlign& oAlign) -> bool {
	if (ioFormat != SoundDataType::Ima4 && ioFormat != SoundDataType::MsAdpcm)
		return true;
	if (iInfo.channels > 2) {
		OWL_CORE_WARN("SoundData: Unable to load the {} format, two channels at most.", magic_enum::enum_name(ioFormat))
		return false;
	}

	SF_CHUNK_INFO inf = {"fmt ", 4, 0, nullptr};
	const SF_CHUNK_ITERATOR* iter = sf_get_chunk_iterator(iFile, &inf);
	if (iter == nullptr || sf_get_chunk_size(iter, &inf) != SF_ERR_NO_ERROR || inf.datalen < 14) {
		ioFormat = SoundDataType::Int16;
		return true;
	}
	std::vector<ALubyte> buffer(inf.datalen);
	inf.data = buffer.data();
	if (sf_get_chunk_data(iter, &inf) != SF_ERR_NO_ERROR) {
		ioFormat = SoundDataType::Int16;
		return true;
	}
	oAlign.byteBlock = buffer[12] | buffer[13] << 8;
	if (ioFormat == SoundDataType::Ima4) {
		oAlign.sampleBlock = (oAlign.byteBlock / iInfo.channels - 4) / 4 * 8 + 1;
		if (oAlign.sampleBlock < 1 || ((oAlign.sampleBlock - 1) / 2 + 4) * iInfo.channels != oAlign.byteBlock)
			ioFormat = SoundDataType::Int16;
	} else {
		oAlign.sampleBlock = (oAlign.byteBlock / iInfo.channels - 7) * 2 + 2;
		if (oAlign.sampleBlock < 2 || ((oAlign.sampleBlock - 2) / 2 + 7) * iInfo.channels != oAlign.byteBlock)
			ioFormat = SoundDataType::Int16;
	}
	return true;
}

auto selectBFormat(SNDFILE* const iFile, const SoundDataType iSampleFormat, const ALenum iInt16, const ALenum iFloat)
		-> ALenum {
	if (sf_command(iFile, SFC_WAVEX_GET_AMBISONIC, nullptr, 0) != SF_AMBISONIC_B_FORMAT)
		return AL_NONE;
	if (iSampleFormat == SoundDataType::Int16)
		return iInt16;
	if (iSampleFormat == SoundDataType::Float)
		return iFloat;
	return AL_NONE;
}

auto selectAlFormat(SNDFILE* const iFile, const int iChannels, const SoundDataType iSampleFormat) -> ALenum {
	struct Formats {
		ALenum int16;
		ALenum floating;
		ALenum ima4;
		ALenum msAdpcm;
	};
	constexpr Formats mono{AL_FORMAT_MONO16, AL_FORMAT_MONO_FLOAT32, AL_FORMAT_MONO_IMA4, AL_FORMAT_MONO_MSADPCM_SOFT};
	constexpr Formats stereo{AL_FORMAT_STEREO16, AL_FORMAT_STEREO_FLOAT32, AL_FORMAT_STEREO_IMA4,
							 AL_FORMAT_STEREO_MSADPCM_SOFT};
	if (iChannels == 3)
		return selectBFormat(iFile, iSampleFormat, AL_FORMAT_BFORMAT2D_16, AL_FORMAT_BFORMAT2D_FLOAT32);
	if (iChannels == 4)
		return selectBFormat(iFile, iSampleFormat, AL_FORMAT_BFORMAT3D_16, AL_FORMAT_BFORMAT3D_FLOAT32);
	if (iChannels != 1 && iChannels != 2)
		return AL_NONE;
	const auto& formats = iChannels == 1 ? mono : stereo;
	switch (iSampleFormat) {
		case SoundDataType::Int16:
			return formats.int16;
		case SoundDataType::Float:
			return formats.floating;
		case SoundDataType::Ima4:
			return formats.ima4;
		case SoundDataType::MsAdpcm:
			return formats.msAdpcm;
		case SoundDataType::Unsupported:
			break;
	}
	return AL_NONE;
}

auto readSamples(SNDFILE* const iFile, const SoundDataType iSampleFormat, const sf_count_t iFrameCount,
				 const BlockAlign& iAlign, std::vector<char>& oBuffer) -> sf_count_t {
	sf_count_t numFrames = 0;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG19("-Wunsafe-buffer-usage")
	if (iSampleFormat == SoundDataType::Int16)
		numFrames = sf_readf_short(iFile, reinterpret_cast<int16_t*>(oBuffer.data()), iFrameCount);
	else if (iSampleFormat == SoundDataType::Float)
		numFrames = sf_readf_float(iFile, reinterpret_cast<float*>(oBuffer.data()), iFrameCount);
	else {
		const sf_count_t count = iFrameCount / iAlign.sampleBlock * iAlign.byteBlock;
		numFrames = sf_read_raw(iFile, oBuffer.data(), count);
		if (numFrames > 0)
			numFrames = numFrames / iAlign.byteBlock * iAlign.sampleBlock;
	}
	OWL_DIAG_POP

	return numFrames;
}
}// namespace

SoundData::SoundData(const Specification& iSpecifications) : sound::SoundData{iSpecifications} {
	const auto bytes = data::assets::readAssetBytes(m_specification.file);
	if (!bytes) {
		OWL_CORE_WARN("SoundData: File '{}' not found in the pack nor the asset folders.",
					  m_specification.file.string())
		return;
	}
	SF_VIRTUAL_IO io{.get_filelen = memoryLength,
					 .seek = memorySeek,
					 .read = memoryRead,
					 .write = memoryWrite,
					 .tell = memoryTell};
	MemoryFile memory{.bytes = &*bytes};
	SF_INFO sfInfo{};
	auto* const file = sf_open_virtual(&io, SFM_READ, &sfInfo, &memory);
	if (file == nullptr) {
		OWL_CORE_WARN("SoundData: Failed to open file '{}'.", m_specification.file.string())
		return;
	}
	if (sfInfo.frames < 1) {
		OWL_CORE_WARN("SoundData: File '{}' is empty.", m_specification.file.string())
		sf_close(file);
		return;
	}
	auto sampleFormat = sfFormatConvert(sfInfo.format);
	if (sampleFormat == SoundDataType::Unsupported) {
		OWL_CORE_WARN("SoundData: Unable to load, unsupported format.")
		sf_close(file);
		return;
	}
	const auto played = seekPlayedPart(file, m_specification, sfInfo, sampleFormat);
	if (!played) {
		sf_close(file);
		return;
	}
	const auto [firstFrame, frameCount] = *played;
	BlockAlign align;
	if (!readBlockAlign(file, sfInfo, sampleFormat, align)) {
		sf_close(file);
		return;
	}
	ALint& byteblockalign = align.byteBlock;
	ALint& splblockalign = align.sampleBlock;
	if (sampleFormat == SoundDataType::Int16) {
		splblockalign = 1;
		byteblockalign = sfInfo.channels * 2;
	} else if (sampleFormat == SoundDataType::Float) {
		splblockalign = 1;
		byteblockalign = sfInfo.channels * 4;
	}
	const ALenum format = selectAlFormat(file, sfInfo.channels, sampleFormat);
	if (format == AL_NONE) {
		OWL_CORE_WARN("SoundData: Unsupported OpenAL format.")
		sf_close(file);
		return;
	}
	if (frameCount / splblockalign > static_cast<sf_count_t>(INT_MAX / byteblockalign)) {
		OWL_CORE_WARN("SoundData: Too many samples.")
		sf_close(file);
		return;
	}

	/* Decode the whole audio file to a buffer. */
	std::vector<char> buffer(static_cast<size_t>(frameCount / splblockalign * byteblockalign));
	const sf_count_t numFrames = readSamples(file, sampleFormat, frameCount, align, buffer);

	if (numFrames < 1) {
		sf_close(file);

		OWL_CORE_WARN("SoundData: Failed to read samples.")
		return;
	}
	const auto numBytes = static_cast<ALsizei>(numFrames / splblockalign * byteblockalign);

	OWL_CORE_DEBUG("SoundData: Loading '{}' ({}, {} Hz).", m_specification.file.string(), alFormatName(format),
				   sfInfo.samplerate)

	m_buffer = 0;
	// Drop an error left by an earlier call, so it is not read as the one of this buffer.
	alGetError();
	alGenBuffers(1, &m_buffer);
	if (splblockalign > 1)

		alBufferi(m_buffer, AL_UNPACK_BLOCK_ALIGNMENT_SOFT, splblockalign);

	alBufferData(m_buffer, format, buffer.data(), numBytes, sfInfo.samplerate);

	sf_close(file);

	/* Check if an error occurred, and clean up if so. */
	if (const ALenum err = alGetError(); err != AL_NO_ERROR) {
		OWL_CORE_ERROR("SoundData: OpenAL error: {}.", alGetString(err))
		if (m_buffer != 0u && alIsBuffer(m_buffer) == AL_TRUE)
			alDeleteBuffers(1, &m_buffer);
		return;
	}
	setLoopPoints(m_buffer, m_specification, firstFrame, numFrames, sfInfo.samplerate);
}

SoundData::~SoundData() {
	if (m_buffer != 0u && alIsBuffer(m_buffer) == AL_TRUE)
		alDeleteBuffers(1, &m_buffer);
}


}// namespace owl::sound::openal
