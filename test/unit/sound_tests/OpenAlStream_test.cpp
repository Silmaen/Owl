/**
 * @file OpenAlStream_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#if OWL_WITH_AUDIO

#include <sound/openal/SoundAPI.h>
#include <sound/openal/SoundData.h>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <thread>
#include <vector>

using namespace owl;
using namespace owl::sound;

namespace {

void putLe(std::ofstream& ioOut, const uint32_t iValue, const int iBytes) {
	for (int i = 0; i < iBytes; ++i) ioOut.put(static_cast<char>((iValue >> (8 * i)) & 0xffU));
}

// A sine WAV: mono 16-bit, or stereo 32-bit float.
void writeWav(const std::filesystem::path& iFile, const uint32_t iRate, const uint32_t iFrames,
			  const bool iFloat = false) {
	std::ofstream out(iFile, std::ios::binary);
	const uint32_t channels = iFloat ? 2 : 1;
	const uint32_t sampleBytes = iFloat ? 4 : 2;
	const uint32_t frameBytes = channels * sampleBytes;
	const uint32_t dataSize = iFrames * frameBytes;
	out << "RIFF";
	putLe(out, 36 + dataSize, 4);
	out << "WAVEfmt ";
	putLe(out, 16, 4);
	putLe(out, iFloat ? 3 : 1, 2);
	putLe(out, channels, 2);
	putLe(out, iRate, 4);
	putLe(out, iRate * frameBytes, 4);
	putLe(out, frameBytes, 2);
	putLe(out, sampleBytes * 8, 2);
	out << "data";
	putLe(out, dataSize, 4);
	std::vector<char> samples;
	samples.reserve(dataSize);
	for (uint32_t i = 0; i < iFrames; ++i) {
		const double value =
				0.25 * std::sin(2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) / static_cast<double>(iRate));
		for (uint32_t channel = 0; channel < channels; ++channel) {
			const uint32_t bits = iFloat ? std::bit_cast<uint32_t>(static_cast<float>(value))
										 : static_cast<uint32_t>(static_cast<int16_t>(32767.0 * value)) & 0xffffU;
			for (uint32_t byte = 0; byte < sampleBytes; ++byte)
				samples.push_back(static_cast<char>((bits >> (8 * byte)) & 0xffU));
		}
	}
	out.write(samples.data(), static_cast<std::streamsize>(samples.size()));
}

class OpenAlStreamFixture : public ::testing::Test {
protected:
	void SetUp() override {
		// The null driver of OpenAL Soft mixes in real time without a sound card.
#ifdef OWL_PLATFORM_WINDOWS
		_putenv_s("ALSOFT_DRIVERS", "null");
#else
		setenv("ALSOFT_DRIVERS", "null", 1);
#endif
		m_root = std::filesystem::temp_directory_path() / "owl_openal_stream";
		std::filesystem::create_directories(m_root);
		m_api = mkUniq<openal::SoundAPI>();
		m_api->init();
		if (m_api->getState() != SoundAPI::State::Ready)
			GTEST_SKIP() << "No OpenAL device.";
	}

	void TearDown() override {
		m_api.reset();
#ifdef OWL_PLATFORM_WINDOWS
		_putenv_s("ALSOFT_DRIVERS", "");
#else
		unsetenv("ALSOFT_DRIVERS");
#endif
		std::filesystem::remove_all(m_root);
	}

	// Calls the frame of the API until the sound stops or the time runs out.
	auto waitEnd(const SoundHandle iHandle, const std::chrono::milliseconds iTimeout) -> bool {
		const auto end = std::chrono::steady_clock::now() + iTimeout;
		while (std::chrono::steady_clock::now() < end) {
			m_api->frame(core::Timestep{});
			if (!m_api->isPlaying(iHandle))
				return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return false;
	}

	std::filesystem::path m_root;
	uniq<openal::SoundAPI> m_api;
};

}// namespace

TEST_F(OpenAlStreamFixture, AShortSoundIsDecodedInABuffer) {
	writeWav(m_root / "short.wav", 8000, 800);
	const auto data = mkShared<openal::SoundData>(SoundData::Specification{.file = m_root / "short.wav"});
	EXPECT_NE(data->getSystemId(), 0u);
	EXPECT_EQ(data->getStreamSource(), nullptr);
	const auto handle = m_api->play(data, PlayParams{});
	ASSERT_NE(handle, invalidSoundHandle);
	EXPECT_TRUE(waitEnd(handle, std::chrono::seconds(3)));
	m_api->frame(core::Timestep{});
	EXPECT_FALSE(m_api->hasSource(handle));
}

TEST_F(OpenAlStreamFixture, ALongSoundIsStreamedToItsEnd) {
	// 4.5 MB of float stereo samples: streamed, 1.5 s long.
	writeWav(m_root / "long.wav", 384000, 560'000, true);
	const auto data = mkShared<openal::SoundData>(SoundData::Specification{.file = m_root / "long.wav"});
	EXPECT_EQ(data->getSystemId(), 0u);
	ASSERT_NE(data->getStreamSource(), nullptr);
	const auto handle = m_api->play(data, PlayParams{});
	ASSERT_NE(handle, invalidSoundHandle);
	EXPECT_TRUE(m_api->isPlaying(handle));
	EXPECT_TRUE(waitEnd(handle, std::chrono::seconds(10)));
	m_api->frame(core::Timestep{});
	EXPECT_FALSE(m_api->hasSource(handle));
}

TEST_F(OpenAlStreamFixture, ALoopingStreamPlaysUntilStoppedAndItsSourceIsReused) {
	writeWav(m_root / "long.wav", 384000, 560'000, true);
	const auto data = mkShared<openal::SoundData>(SoundData::Specification{.file = m_root / "long.wav"});
	PlayParams params;
	params.loop = true;
	const auto looping = m_api->play(data, params);
	ASSERT_NE(looping, invalidSoundHandle);
	EXPECT_FALSE(waitEnd(looping, std::chrono::milliseconds(1800)));
	m_api->setLoop(looping, false);
	EXPECT_TRUE(waitEnd(looping, std::chrono::seconds(10)));
	// Many short plays in a row reuse the pooled sources.
	writeWav(m_root / "short.wav", 8000, 80);
	const auto blip = mkShared<openal::SoundData>(SoundData::Specification{.file = m_root / "short.wav"});
	for (int i = 0; i < 300; ++i) {
		const auto handle = m_api->play(blip, PlayParams{});
		ASSERT_NE(handle, invalidSoundHandle);
		m_api->stop(handle);
		EXPECT_FALSE(m_api->hasSource(handle));
	}
}

TEST_F(OpenAlStreamFixture, SoundsBeyondTheVoiceBudgetPlayVirtuallyAndComeBack) {
	writeWav(m_root / "tone.wav", 8000, 8000);
	const auto tone = mkShared<openal::SoundData>(SoundData::Specification{.file = m_root / "tone.wav"});
	m_api->setMaxVoices(2);
	EXPECT_EQ(m_api->getMaxVoices(), 2u);
	std::vector<SoundHandle> handles;
	for (const float volume: {0.2f, 0.4f, 0.6f, 0.8f}) {
		PlayParams params;
		params.loop = true;
		params.volume = volume;
		handles.push_back(m_api->play(tone, params));
		ASSERT_NE(handles.back(), invalidSoundHandle);
	}
	EXPECT_EQ(m_api->getVirtualVoiceCount(), 2u);
	for (const auto handle: handles) {
		EXPECT_TRUE(m_api->hasSource(handle));
		EXPECT_TRUE(m_api->isPlaying(handle));
	}
	// A priority keeps a quiet sound real over louder ones.
	PlayParams urgent;
	urgent.loop = true;
	urgent.volume = 0.05f;
	urgent.priority = 1;
	const auto alarm = m_api->play(tone, urgent);
	ASSERT_NE(alarm, invalidSoundHandle);
	EXPECT_EQ(m_api->getVirtualVoiceCount(), 3u);
	m_api->setMaxVoices(8);
	EXPECT_EQ(m_api->getVirtualVoiceCount(), 0u);
	m_api->stopAll();
	// A one-shot played virtually still ends after its length.
	m_api->setMaxVoices(1);
	PlayParams held;
	held.loop = true;
	const auto music = m_api->play(tone, held);
	writeWav(m_root / "blip.wav", 8000, 400);
	const auto blip = mkShared<openal::SoundData>(SoundData::Specification{.file = m_root / "blip.wav"});
	PlayParams quiet;
	quiet.volume = 0.1f;
	const auto shot = m_api->play(blip, quiet);
	ASSERT_NE(shot, invalidSoundHandle);
	EXPECT_EQ(m_api->getVirtualVoiceCount(), 1u);
	EXPECT_TRUE(waitEnd(shot, std::chrono::seconds(3)));
	m_api->frame(core::Timestep{});
	EXPECT_FALSE(m_api->hasSource(shot));
	EXPECT_TRUE(m_api->isPlaying(music));
}

#endif
