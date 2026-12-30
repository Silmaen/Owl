/**
 * @file SoundAPI.cpp
 * @author Silmaen
 * @date 11/5/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "SoundAPI.h"
#include "SoundData.h"

#include "core/external/openal.h"
#include <debug/Profiler.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::sound::openal {

namespace internal {

struct OpenAlAPI {
	ALCdevice* device = nullptr;
	ALCcontext* context = nullptr;

	void reset() {
		device = nullptr;
		context = nullptr;
	}
};
}// namespace internal

namespace {
internal::OpenAlAPI g_Device;

// EFX entry points, loaded when the device has ALC_EXT_EFX; the effect and the slot carry the environment reverb.
struct EfxApi {
	LPALGENEFFECTS genEffects = nullptr;
	LPALDELETEEFFECTS deleteEffects = nullptr;
	LPALEFFECTI effecti = nullptr;
	LPALEFFECTF effectf = nullptr;
	LPALGENAUXILIARYEFFECTSLOTS genSlots = nullptr;
	LPALDELETEAUXILIARYEFFECTSLOTS deleteSlots = nullptr;
	LPALAUXILIARYEFFECTSLOTI sloti = nullptr;
	LPALAUXILIARYEFFECTSLOTF slotf = nullptr;
	LPALGENFILTERS genFilters = nullptr;
	LPALDELETEFILTERS deleteFilters = nullptr;
	LPALFILTERI filteri = nullptr;
	LPALFILTERF filterf = nullptr;
	ALuint effect = 0;
	ALuint slot = 0;
	bool available = false;
};
EfxApi g_Efx;

template<typename T>
auto loadProc(const char* iName) -> T {
	return reinterpret_cast<T>(alGetProcAddress(iName));
}

void initEfx() {
	g_Efx = EfxApi{};
	if (alcIsExtensionPresent(g_Device.device, "ALC_EXT_EFX") == ALC_FALSE) {
		OWL_CORE_WARN("OpenAL: No EFX extension, reverb zones and filters are off.")
		return;
	}
	g_Efx.genEffects = loadProc<LPALGENEFFECTS>("alGenEffects");
	g_Efx.deleteEffects = loadProc<LPALDELETEEFFECTS>("alDeleteEffects");
	g_Efx.effecti = loadProc<LPALEFFECTI>("alEffecti");
	g_Efx.effectf = loadProc<LPALEFFECTF>("alEffectf");
	g_Efx.genSlots = loadProc<LPALGENAUXILIARYEFFECTSLOTS>("alGenAuxiliaryEffectSlots");
	g_Efx.deleteSlots = loadProc<LPALDELETEAUXILIARYEFFECTSLOTS>("alDeleteAuxiliaryEffectSlots");
	g_Efx.sloti = loadProc<LPALAUXILIARYEFFECTSLOTI>("alAuxiliaryEffectSloti");
	g_Efx.slotf = loadProc<LPALAUXILIARYEFFECTSLOTF>("alAuxiliaryEffectSlotf");
	g_Efx.genFilters = loadProc<LPALGENFILTERS>("alGenFilters");
	g_Efx.deleteFilters = loadProc<LPALDELETEFILTERS>("alDeleteFilters");
	g_Efx.filteri = loadProc<LPALFILTERI>("alFilteri");
	g_Efx.filterf = loadProc<LPALFILTERF>("alFilterf");
	if (g_Efx.genEffects == nullptr || g_Efx.deleteEffects == nullptr || g_Efx.effecti == nullptr ||
		g_Efx.effectf == nullptr || g_Efx.genSlots == nullptr || g_Efx.deleteSlots == nullptr ||
		g_Efx.sloti == nullptr || g_Efx.slotf == nullptr || g_Efx.genFilters == nullptr ||
		g_Efx.deleteFilters == nullptr || g_Efx.filteri == nullptr || g_Efx.filterf == nullptr) {
		OWL_CORE_WARN("OpenAL: EFX entry points missing, reverb zones and filters are off.")
		return;
	}
	alGetError();
	g_Efx.genEffects(1, &g_Efx.effect);
	g_Efx.effecti(g_Efx.effect, AL_EFFECT_TYPE, AL_EFFECT_REVERB);
	g_Efx.genSlots(1, &g_Efx.slot);
	g_Efx.slotf(g_Efx.slot, AL_EFFECTSLOT_GAIN, 0.f);
	g_Efx.sloti(g_Efx.slot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(g_Efx.effect));
	if (const ALenum err = alGetError(); err != AL_NO_ERROR) {
		OWL_CORE_WARN("OpenAL: EFX reverb could not be created ({}), reverb zones are off.", alGetString(err))
		return;
	}
	g_Efx.available = true;
}

void releaseEfx() {
	if (g_Efx.available) {
		g_Efx.deleteSlots(1, &g_Efx.slot);
		g_Efx.deleteEffects(1, &g_Efx.effect);
	}
	g_Efx = EfxApi{};
}

}// namespace

void SoundAPI::init() {
	OWL_PROFILE_FUNCTION()

	if (g_Device.device != nullptr) {
		OWL_CORE_DEBUG("OpenAL: Device already initialized.")
	} else {
		g_Device.device = alcOpenDevice(nullptr);
		if (g_Device.device == nullptr) {
			OWL_CORE_ERROR("OpenAL: Device could not be opened.")
			setState(State::Error);
			return;
		}
	}

	// Context
	if (g_Device.context != nullptr) {
		OWL_CORE_DEBUG("OpenAL: Context already initialized.")
	} else {
		g_Device.context = alcCreateContext(g_Device.device, nullptr);
		if (g_Device.context == nullptr) {
			OWL_CORE_ERROR("OpenAL: Context could not be created.")
			setState(State::Error);
			return;
		}
		if (alcMakeContextCurrent(g_Device.context) == 0) {
			OWL_CORE_ERROR("OpenAL: Failed to make the context current.")
			setState(State::Error);
			return;
		}
	}

	// Listener (initial position at origin)
	{
		constexpr std::array<ALfloat, 6> listenerOri = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f};
		alListener3f(AL_POSITION, 0.0f, 0.0f, 0.0f);
		alListener3f(AL_VELOCITY, 0.0f, 0.0f, 0.0f);
		alListenerfv(AL_ORIENTATION, listenerOri.data());
	}

	// Distance model for 3D attenuation
	alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
	alSpeedOfSound(g_maxDopplerSpeed);
	initEfx();

	setState(State::Ready);
}

SoundAPI::~SoundAPI() {
	OWL_PROFILE_FUNCTION()

	stopAll();
	if (!m_freeSources.empty())
		alDeleteSources(static_cast<ALsizei>(m_freeSources.size()), m_freeSources.data());
	m_freeSources.clear();
	releaseEfx();

	if (g_Device.context != nullptr) {
		alcMakeContextCurrent(nullptr);
		alcDestroyContext(g_Device.context);
	}
	if (g_Device.device != nullptr) {
		alcCloseDevice(g_Device.device);
	}
	g_Device.reset();
	setState(State::Created);
}

void SoundAPI::playSound(const shared<sound::SoundData>& iData) { play(iData, PlayParams{}); }

auto SoundAPI::acquireSource() -> std::optional<uint32_t> {
	if (!m_freeSources.empty()) {
		const uint32_t source = m_freeSources.back();
		m_freeSources.pop_back();
		return source;
	}
	uint32_t source = 0;
	// Drop an error left by an earlier call, so it is not read as the one of alGenSources.
	alGetError();
	alGenSources(1, &source);
	ALenum err = alGetError();
	if (err == AL_OUT_OF_MEMORY && reclaimSource()) {
		if (!m_freeSources.empty()) {
			source = m_freeSources.back();
			m_freeSources.pop_back();
			return source;
		}
		alGenSources(1, &source);
		err = alGetError();
	}
	if (err != AL_NO_ERROR) {
		OWL_CORE_ERROR("OpenAL: alGenSources failed while playing: {} ({} sources playing).", alGetString(err),
					   m_voices.size())
		return std::nullopt;
	}
	return source;
}

void SoundAPI::releaseSource(const uint32_t iSource) {
	alSourceStop(iSource);
	alSourcei(iSource, AL_BUFFER, 0);
	if (g_Efx.available) {
		alSourcei(iSource, AL_DIRECT_FILTER, AL_FILTER_NULL);
		alSource3i(iSource, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(AL_EFFECTSLOT_NULL), 0,
				   static_cast<ALint>(AL_FILTER_NULL));
	}
	m_freeSources.push_back(iSource);
}

namespace {
// Length of an OpenAL buffer, in seconds; 0 when unknown.
auto bufferSeconds(const uint32_t iBuffer) -> double {
	ALint size = 0;
	ALint channels = 0;
	ALint bits = 0;
	ALint frequency = 0;
	alGetBufferi(iBuffer, AL_SIZE, &size);
	alGetBufferi(iBuffer, AL_CHANNELS, &channels);
	alGetBufferi(iBuffer, AL_BITS, &bits);
	alGetBufferi(iBuffer, AL_FREQUENCY, &frequency);
	const auto frameBytes = static_cast<double>(channels) * static_cast<double>(bits) / 8.0;
	if (frameBytes <= 0.0 || frequency <= 0)
		return 0.0;
	return static_cast<double>(size) / frameBytes / static_cast<double>(frequency);
}
}// namespace

auto SoundAPI::play(const shared<sound::SoundData>& iData, const PlayParams& iParams) -> SoundHandle {
	OWL_PROFILE_FUNCTION()

	if (iData == nullptr) {
		OWL_CORE_WARN("OpenAL: Cannot play, the sound data is null.")
		return invalidSoundHandle;
	}
	const auto* openAlData = dynamic_cast<const openal::SoundData*>(iData.get());
	const auto* streamSource = openAlData != nullptr ? openAlData->getStreamSource() : nullptr;
	const SoundHandle handle = m_nextHandle++;
	Voice voice{.source = 0,
				.stream = nullptr,
				.spatial = iParams.spatial,
				.buffer = streamSource != nullptr ? 0U : static_cast<uint32_t>(iData->getSystemId()),
				.duration = 0.0,
				.params = iParams,
				.paused = false,
				.send = false,
				.offset = 0.0,
				.since = std::chrono::steady_clock::now()};
	if (streamSource != nullptr) {
		voice.stream = mkUniq<SoundStream>(*streamSource);
		if (!voice.stream->isValid()) {
			OWL_CORE_WARN("OpenAL: Cannot stream '{}'.", iData->getFile().string())
			return invalidSoundHandle;
		}
		// A stream cannot resume at a place: it plays through a source or not at all.
		auto& stored = m_voices[handle] = std::move(voice);
		if (!promote(handle, stored)) {
			m_voices.erase(handle);
			return invalidSoundHandle;
		}
		rebalanceVoices();
		return handle;
	}
	voice.duration = bufferSeconds(voice.buffer);
	m_voices[handle] = std::move(voice);
	rebalanceVoices();
	return handle;
}

auto SoundAPI::virtualOffset(const Voice& iSound, const std::chrono::steady_clock::time_point iNow) -> double {
	if (iSound.paused)
		return iSound.offset;
	const double elapsed = std::chrono::duration<double>(iNow - iSound.since).count();
	return iSound.offset + elapsed * static_cast<double>(std::max(iSound.params.pitch, 0.f));
}

void SoundAPI::applyParams(const SoundHandle iHandle, const Voice& iSound) {
	const uint32_t source = iSound.source;
	const auto& params = iSound.params;
	alSourcef(source, AL_GAIN, params.volume);
	alSourcef(source, AL_PITCH, params.pitch);
	if (iSound.spatial) {
		alSourcei(source, AL_SOURCE_RELATIVE, AL_FALSE);
		alSource3f(source, AL_POSITION, params.position.x(), params.position.y(), params.position.z());
		alSource3f(source, AL_VELOCITY, params.velocity.x(), params.velocity.y(), params.velocity.z());
		alSourcef(source, AL_MAX_DISTANCE, params.maxDistance);
		alSourcef(source, AL_ROLLOFF_FACTOR, params.rolloff);
		alSourcef(source, AL_REFERENCE_DISTANCE, 1.0f);
	} else {
		alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE);
		alSource3f(source, AL_POSITION, 0.0f, 0.0f, 0.0f);
		alSource3f(source, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
		alSourcef(source, AL_ROLLOFF_FACTOR, 0.0f);
	}
	if (!params.filter.isNeutral())
		setFilter(iHandle, params.filter);
	if (iSound.send)
		setEnvironmentSend(iHandle, true);
}

auto SoundAPI::promote(const SoundHandle iHandle, Voice& ioVoice) -> bool {
	if (ioVoice.source != 0)
		return true;
	const auto now = std::chrono::steady_clock::now();
	double offset = ioVoice.stream ? 0.0 : virtualOffset(ioVoice, now);
	if (!ioVoice.stream && ioVoice.duration > 0.0 && offset >= ioVoice.duration) {
		if (!ioVoice.params.loop)
			return false;
		offset = std::fmod(offset, ioVoice.duration);
	}
	const auto acquired = acquireSource();
	if (!acquired)
		return false;
	ioVoice.source = *acquired;
	if (ioVoice.stream) {
		ioVoice.stream->setLoop(ioVoice.params.loop);
		alSourcei(ioVoice.source, AL_LOOPING, AL_FALSE);
		ioVoice.stream->start(ioVoice.source);
	} else {
		alSourcei(ioVoice.source, AL_BUFFER, static_cast<ALint>(ioVoice.buffer));
		alSourcei(ioVoice.source, AL_LOOPING, ioVoice.params.loop ? AL_TRUE : AL_FALSE);
	}
	applyParams(iHandle, ioVoice);
	if (!ioVoice.stream && offset > 0.0)
		alSourcef(ioVoice.source, AL_SEC_OFFSET, static_cast<ALfloat>(offset));
	if (ioVoice.paused)
		alSourcePause(ioVoice.source);
	else
		alSourcePlay(ioVoice.source);
	return true;
}

void SoundAPI::demote(Voice& ioVoice) {
	if (ioVoice.source == 0 || ioVoice.stream)
		return;
	ALfloat offset = 0.f;
	alGetSourcef(ioVoice.source, AL_SEC_OFFSET, &offset);
	ioVoice.offset = static_cast<double>(offset);
	ioVoice.since = std::chrono::steady_clock::now();
	releaseSource(ioVoice.source);
	ioVoice.source = 0;
}

void SoundAPI::rebalanceVoices() {
	if (m_voices.empty())
		return;
	std::vector<SoundHandle> handles;
	std::vector<VoiceState> states;
	handles.reserve(m_voices.size());
	states.reserve(m_voices.size());
	for (const auto& [handle, voice]: m_voices) {
		handles.push_back(handle);
		states.push_back({.priority = voice.params.priority,
						  .gain = voice.params.volume,
						  .spatial = voice.spatial,
						  .position = voice.params.position,
						  .maxDistance = voice.params.maxDistance,
						  .rolloff = voice.params.rolloff,
						  .streamed = voice.stream != nullptr,
						  .paused = voice.paused});
	}
	const auto real = chooseRealVoices(states, m_listener, m_maxVoices);
	// Sources freed first land in the pool; asking for one may drop a finished sound, hence the lookups.
	for (size_t index = 0; index < handles.size(); ++index)
		if (const auto it = m_voices.find(handles[index]); !real[index] && it != m_voices.end())
			demote(it->second);
	for (size_t index = 0; index < handles.size(); ++index)
		if (const auto it = m_voices.find(handles[index]); real[index] && it != m_voices.end())
			std::ignore = promote(handles[index], it->second);
}

void SoundAPI::setMaxVoices(const uint32_t iMaxVoices) {
	m_maxVoices = std::max(iMaxVoices, 1u);
	rebalanceVoices();
}

auto SoundAPI::getVirtualVoiceCount() const -> size_t {
	return static_cast<size_t>(std::ranges::count_if(m_voices | std::views::values,
													 [](const Voice& iSound) -> bool { return iSound.source == 0; }));
}

void SoundAPI::stop(const SoundHandle iHandle) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end()) {
		if (it->second.source != 0)
			releaseSource(it->second.source);
		m_voices.erase(it);
	}
	releaseFilter(iHandle);
}

void SoundAPI::pause(const SoundHandle iHandle) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end() || it->second.paused)
		return;
	if (it->second.source != 0)
		alSourcePause(it->second.source);
	else
		it->second.offset = virtualOffset(it->second, std::chrono::steady_clock::now());
	it->second.paused = true;
}

void SoundAPI::resume(const SoundHandle iHandle) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end() || !it->second.paused)
		return;
	it->second.paused = false;
	it->second.since = std::chrono::steady_clock::now();
	if (it->second.source != 0)
		alSourcePlay(it->second.source);
}

void SoundAPI::setVolume(const SoundHandle iHandle, const float iVolume) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end()) {
		it->second.params.volume = iVolume;
		if (it->second.source != 0)
			alSourcef(it->second.source, AL_GAIN, iVolume);
	}
}

void SoundAPI::setPitch(const SoundHandle iHandle, const float iPitch) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end()) {
		auto& voice = it->second;
		// A virtual sound keeps its place: its time runs at the new pitch from now on.
		if (voice.source == 0) {
			const auto now = std::chrono::steady_clock::now();
			voice.offset = virtualOffset(voice, now);
			voice.since = now;
		}
		voice.params.pitch = iPitch;
		if (voice.source != 0)
			alSourcef(voice.source, AL_PITCH, iPitch);
	}
}

void SoundAPI::setLoop(const SoundHandle iHandle, const bool iLoop) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return;
	it->second.params.loop = iLoop;
	if (it->second.stream)
		it->second.stream->setLoop(iLoop);
	else if (it->second.source != 0)
		alSourcei(it->second.source, AL_LOOPING, iLoop ? AL_TRUE : AL_FALSE);
}

void SoundAPI::setPosition(const SoundHandle iHandle, const math::vec3f& iPosition) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return;
	auto& voice = it->second;
	voice.params.position = iPosition;
	if (!voice.spatial) {
		// A sound played without a position becomes a sound of the world at its first placement.
		voice.spatial = true;
		voice.params.rolloff = 1.f;
		if (voice.source != 0) {
			alSourcei(voice.source, AL_SOURCE_RELATIVE, AL_FALSE);
			alSourcef(voice.source, AL_ROLLOFF_FACTOR, 1.0f);
			alSourcef(voice.source, AL_REFERENCE_DISTANCE, 1.0f);
		}
	}
	if (voice.source != 0)
		alSource3f(voice.source, AL_POSITION, iPosition.x(), iPosition.y(), iPosition.z());
}

void SoundAPI::setVelocity(const SoundHandle iHandle, const math::vec3f& iVelocity) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end()) {
		it->second.params.velocity = iVelocity;
		if (it->second.source != 0)
			alSource3f(it->second.source, AL_VELOCITY, iVelocity.x(), iVelocity.y(), iVelocity.z());
	}
}

void SoundAPI::setListenerPosition(const math::vec3f& iPosition) {
	m_listener = iPosition;
	alListener3f(AL_POSITION, iPosition.x(), iPosition.y(), iPosition.z());
}

void SoundAPI::setListenerOrientation(const math::vec3f& iForward, const math::vec3f& iUp) {
	const std::array<ALfloat, 6> ori = {iForward.x(), iForward.y(), iForward.z(), iUp.x(), iUp.y(), iUp.z()};
	alListenerfv(AL_ORIENTATION, ori.data());
}

void SoundAPI::setListenerGain(const float iGain) { alListenerf(AL_GAIN, iGain); }

void SoundAPI::stopAll() {
	for (const auto& voice: m_voices | std::views::values)
		if (voice.source != 0)
			releaseSource(voice.source);
	m_voices.clear();
	for (auto& filter: m_handleToFilter | std::views::values) g_Efx.deleteFilters(1, &filter);
	m_handleToFilter.clear();
}

void SoundAPI::releaseFilter(const SoundHandle iHandle) {
	if (const auto it = m_handleToFilter.find(iHandle); it != m_handleToFilter.end()) {
		g_Efx.deleteFilters(1, &it->second);
		m_handleToFilter.erase(it);
	}
}

void SoundAPI::setFilter(const SoundHandle iHandle, const Filter& iFilter) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return;
	it->second.params.filter = iFilter;
	if (!g_Efx.available || it->second.source == 0)
		return;
	if (iFilter.isNeutral()) {
		alSourcei(it->second.source, AL_DIRECT_FILTER, AL_FILTER_NULL);
		releaseFilter(iHandle);
		return;
	}
	auto [found, inserted] = m_handleToFilter.try_emplace(iHandle, 0U);
	if (inserted)
		g_Efx.genFilters(1, &found->second);
	const ALuint filter = found->second;
	const Filter clamped = iFilter.clamped();
	const bool lowOnly = clamped.gainLow >= 1.f;
	const bool highOnly = clamped.gainHigh >= 1.f;
	if (lowOnly) {
		g_Efx.filteri(filter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
		g_Efx.filterf(filter, AL_LOWPASS_GAIN, clamped.gain);
		g_Efx.filterf(filter, AL_LOWPASS_GAINHF, clamped.gainHigh);
	} else if (highOnly) {
		g_Efx.filteri(filter, AL_FILTER_TYPE, AL_FILTER_HIGHPASS);
		g_Efx.filterf(filter, AL_HIGHPASS_GAIN, clamped.gain);
		g_Efx.filterf(filter, AL_HIGHPASS_GAINLF, clamped.gainLow);
	} else {
		g_Efx.filteri(filter, AL_FILTER_TYPE, AL_FILTER_BANDPASS);
		g_Efx.filterf(filter, AL_BANDPASS_GAIN, clamped.gain);
		g_Efx.filterf(filter, AL_BANDPASS_GAINLF, clamped.gainLow);
		g_Efx.filterf(filter, AL_BANDPASS_GAINHF, clamped.gainHigh);
	}
	alSourcei(it->second.source, AL_DIRECT_FILTER, static_cast<ALint>(filter));
}

void SoundAPI::setEnvironmentSend(const SoundHandle iHandle, const bool iSend) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return;
	it->second.send = iSend;
	if (!g_Efx.available || it->second.source == 0)
		return;
	alSource3i(it->second.source, AL_AUXILIARY_SEND_FILTER,
			   iSend ? static_cast<ALint>(g_Efx.slot) : static_cast<ALint>(AL_EFFECTSLOT_NULL), 0,
			   static_cast<ALint>(AL_FILTER_NULL));
}

void SoundAPI::setReverb(const Reverb& iReverb, const float iWet) {
	if (!g_Efx.available)
		return;
	const Reverb reverb = iReverb.clamped();
	const ALuint effect = g_Efx.effect;
	g_Efx.effectf(effect, AL_REVERB_DENSITY, reverb.density);
	g_Efx.effectf(effect, AL_REVERB_DIFFUSION, reverb.diffusion);
	g_Efx.effectf(effect, AL_REVERB_GAIN, reverb.gain);
	g_Efx.effectf(effect, AL_REVERB_GAINHF, reverb.gainHigh);
	g_Efx.effectf(effect, AL_REVERB_DECAY_TIME, reverb.decayTime);
	g_Efx.effectf(effect, AL_REVERB_DECAY_HFRATIO, reverb.decayHighRatio);
	g_Efx.effectf(effect, AL_REVERB_REFLECTIONS_GAIN, reverb.reflectionsGain);
	g_Efx.effectf(effect, AL_REVERB_REFLECTIONS_DELAY, reverb.reflectionsDelay);
	g_Efx.effectf(effect, AL_REVERB_LATE_REVERB_GAIN, reverb.lateGain);
	g_Efx.effectf(effect, AL_REVERB_LATE_REVERB_DELAY, reverb.lateDelay);
	// The slot copies the effect when it is attached: attach it again after each change.
	g_Efx.sloti(g_Efx.slot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(effect));
	g_Efx.slotf(g_Efx.slot, AL_EFFECTSLOT_GAIN, std::clamp(iWet, 0.f, 1.f));
}

void SoundAPI::setListenerVelocity(const math::vec3f& iVelocity) {
	alListener3f(AL_VELOCITY, iVelocity.x(), iVelocity.y(), iVelocity.z());
}

void SoundAPI::setDopplerFactor(const float iFactor) { alDopplerFactor(std::max(0.f, iFactor)); }

auto SoundAPI::hasSource(const SoundHandle iHandle) const -> bool { return m_voices.contains(iHandle); }

auto SoundAPI::isPlaying(const SoundHandle iHandle) const -> bool {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return false;
	if (it->second.source == 0)
		return !it->second.paused && isAlive(it->second);
	ALint state = 0;
	alGetSourcei(it->second.source, AL_SOURCE_STATE, &state);
	return state == AL_PLAYING ||
		   (it->second.stream && state != AL_PAUSED && !it->second.stream->isFinished(it->second.source));
}

void SoundAPI::frame(const core::Timestep&) {
	OWL_PROFILE_FUNCTION()

	releaseStoppedSources();
	rebalanceVoices();
}

auto SoundAPI::isAlive(const Voice& iPlaying) -> bool {
	if (iPlaying.source == 0)
		return iPlaying.params.loop || iPlaying.duration <= 0.0 ||
			   virtualOffset(iPlaying, std::chrono::steady_clock::now()) < iPlaying.duration;
	if (iPlaying.stream)
		return !iPlaying.stream->isFinished(iPlaying.source);
	ALint state = 0;
	alGetSourcei(iPlaying.source, AL_SOURCE_STATE, &state);
	return state != AL_STOPPED;
}

void SoundAPI::releaseStoppedSources() {
	for (const auto& voice: m_voices | std::views::values)
		if (voice.stream && voice.source != 0)
			voice.stream->update(voice.source);
	std::erase_if(m_voices, [this](const auto& iEntry) -> bool {
		if (isAlive(iEntry.second))
			return false;
		if (iEntry.second.source != 0)
			releaseSource(iEntry.second.source);
		releaseFilter(iEntry.first);
		return true;
	});
}

auto SoundAPI::reclaimSource() -> bool {
	const size_t before = m_voices.size();
	releaseStoppedSources();
	if (m_voices.size() < before)
		return true;
	// Every source plays: the least audible sound of a buffer goes on virtually, its source freed.
	Voice* quietest = nullptr;
	float lowest = 0.f;
	for (auto& voice: m_voices | std::views::values) {
		if (voice.source == 0 || voice.stream)
			continue;
		const float heard = voiceAudibility({.priority = 0,
											 .gain = voice.params.volume,
											 .spatial = voice.spatial,
											 .position = voice.params.position,
											 .maxDistance = voice.params.maxDistance,
											 .rolloff = voice.params.rolloff,
											 .streamed = false,
											 .paused = voice.paused},
											m_listener) +
							static_cast<float>(voice.params.priority);
		if (quietest == nullptr || heard < lowest) {
			quietest = &voice;
			lowest = heard;
		}
	}
	if (quietest == nullptr)
		return false;
	OWL_CORE_DEBUG("OpenAL: No source left, the least audible sound goes on virtually.")
	demote(*quietest);
	// The device holds no more sources: the budget follows it, so the next balance does not ask again.
	m_maxVoices = std::max(1u, std::min(m_maxVoices, static_cast<uint32_t>(m_voices.size() - 1)));
	return true;
}

}// namespace owl::sound::openal
