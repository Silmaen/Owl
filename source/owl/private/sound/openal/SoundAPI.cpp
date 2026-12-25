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
#include <cstdint>
#include <optional>
#include <ranges>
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

auto SoundAPI::play(const shared<sound::SoundData>& iData, const PlayParams& iParams) -> SoundHandle {
	OWL_PROFILE_FUNCTION()

	if (iData == nullptr) {
		OWL_CORE_WARN("OpenAL: Cannot play, the sound data is null.")
		return invalidSoundHandle;
	}
	const auto* openAlData = dynamic_cast<const openal::SoundData*>(iData.get());
	const auto* streamSource = openAlData != nullptr ? openAlData->getStreamSource() : nullptr;
	uniq<SoundStream> stream;
	if (streamSource != nullptr) {
		stream = mkUniq<SoundStream>(*streamSource);
		if (!stream->isValid()) {
			OWL_CORE_WARN("OpenAL: Cannot stream '{}'.", iData->getFile().string())
			return invalidSoundHandle;
		}
	}
	const auto acquired = acquireSource();
	if (!acquired)
		return invalidSoundHandle;
	const uint32_t source = *acquired;
	alSourcef(source, AL_GAIN, iParams.volume);
	alSourcef(source, AL_PITCH, iParams.pitch);
	if (stream) {
		stream->setLoop(iParams.loop);
		alSourcei(source, AL_LOOPING, AL_FALSE);
		stream->start(source);
	} else {
		alSourcei(source, AL_BUFFER, static_cast<ALint>(iData->getSystemId()));
		alSourcei(source, AL_LOOPING, iParams.loop ? AL_TRUE : AL_FALSE);
	}
	if (iParams.spatial) {
		alSourcei(source, AL_SOURCE_RELATIVE, AL_FALSE);
		alSource3f(source, AL_POSITION, iParams.position.x(), iParams.position.y(), iParams.position.z());
		alSource3f(source, AL_VELOCITY, iParams.velocity.x(), iParams.velocity.y(), iParams.velocity.z());
		alSourcef(source, AL_MAX_DISTANCE, iParams.maxDistance);
		alSourcef(source, AL_ROLLOFF_FACTOR, iParams.rolloff);
		alSourcef(source, AL_REFERENCE_DISTANCE, 1.0f);
	} else {
		alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE);
		alSource3f(source, AL_POSITION, 0.0f, 0.0f, 0.0f);
		alSource3f(source, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
		alSourcef(source, AL_ROLLOFF_FACTOR, 0.0f);
	}
	const SoundHandle handle = m_nextHandle++;
	m_voices[handle] = Voice{.source = source, .stream = std::move(stream), .spatial = iParams.spatial};
	if (!iParams.filter.isNeutral())
		setFilter(handle, iParams.filter);
	alSourcePlay(source);
	return handle;
}

void SoundAPI::stop(const SoundHandle iHandle) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end()) {
		releaseSource(it->second.source);
		m_voices.erase(it);
	}
	releaseFilter(iHandle);
}

void SoundAPI::pause(const SoundHandle iHandle) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end())
		alSourcePause(it->second.source);
}

void SoundAPI::resume(const SoundHandle iHandle) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end())
		alSourcePlay(it->second.source);
}

void SoundAPI::setVolume(const SoundHandle iHandle, const float iVolume) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end())
		alSourcef(it->second.source, AL_GAIN, iVolume);
}

void SoundAPI::setPitch(const SoundHandle iHandle, const float iPitch) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end())
		alSourcef(it->second.source, AL_PITCH, iPitch);
}

void SoundAPI::setLoop(const SoundHandle iHandle, const bool iLoop) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return;
	if (it->second.stream)
		it->second.stream->setLoop(iLoop);
	else
		alSourcei(it->second.source, AL_LOOPING, iLoop ? AL_TRUE : AL_FALSE);
}

void SoundAPI::setPosition(const SoundHandle iHandle, const math::vec3f& iPosition) {
	const auto it = m_voices.find(iHandle);
	if (it == m_voices.end())
		return;
	if (!it->second.spatial) {
		// A sound played without a position becomes a sound of the world at its first placement.
		alSourcei(it->second.source, AL_SOURCE_RELATIVE, AL_FALSE);
		alSourcef(it->second.source, AL_ROLLOFF_FACTOR, 1.0f);
		alSourcef(it->second.source, AL_REFERENCE_DISTANCE, 1.0f);
		it->second.spatial = true;
	}
	alSource3f(it->second.source, AL_POSITION, iPosition.x(), iPosition.y(), iPosition.z());
}

void SoundAPI::setVelocity(const SoundHandle iHandle, const math::vec3f& iVelocity) {
	if (const auto it = m_voices.find(iHandle); it != m_voices.end())
		alSource3f(it->second.source, AL_VELOCITY, iVelocity.x(), iVelocity.y(), iVelocity.z());
}

void SoundAPI::setListenerPosition(const math::vec3f& iPosition) {
	alListener3f(AL_POSITION, iPosition.x(), iPosition.y(), iPosition.z());
}

void SoundAPI::setListenerOrientation(const math::vec3f& iForward, const math::vec3f& iUp) {
	const std::array<ALfloat, 6> ori = {iForward.x(), iForward.y(), iForward.z(), iUp.x(), iUp.y(), iUp.z()};
	alListenerfv(AL_ORIENTATION, ori.data());
}

void SoundAPI::setListenerGain(const float iGain) { alListenerf(AL_GAIN, iGain); }

void SoundAPI::stopAll() {
	for (const auto& voice: m_voices | std::views::values) releaseSource(voice.source);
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
	if (it == m_voices.end() || !g_Efx.available)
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
	if (it == m_voices.end() || !g_Efx.available)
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
	ALint state = 0;
	alGetSourcei(it->second.source, AL_SOURCE_STATE, &state);
	return state == AL_PLAYING ||
		   (it->second.stream && state != AL_PAUSED && !it->second.stream->isFinished(it->second.source));
}

void SoundAPI::frame(const core::Timestep&) {
	OWL_PROFILE_FUNCTION()

	releaseStoppedSources();
}

auto SoundAPI::isAlive(const Voice& iPlaying) -> bool {
	if (iPlaying.stream)
		return !iPlaying.stream->isFinished(iPlaying.source);
	ALint state = 0;
	alGetSourcei(iPlaying.source, AL_SOURCE_STATE, &state);
	return state != AL_STOPPED;
}

void SoundAPI::releaseStoppedSources() {
	for (const auto& voice: m_voices | std::views::values)
		if (voice.stream)
			voice.stream->update(voice.source);
	std::erase_if(m_voices, [this](const auto& iEntry) -> bool {
		if (isAlive(iEntry.second))
			return false;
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
	// Every source plays: cut the oldest one-shot sound, the least missed.
	std::optional<SoundHandle> oldest;
	for (const auto& [handle, voice]: m_voices) {
		ALint looping = AL_FALSE;
		alGetSourcei(voice.source, AL_LOOPING, &looping);
		const bool loops = voice.stream ? voice.stream->isLooping() : looping != AL_FALSE;
		if (!loops && (!oldest.has_value() || handle < *oldest))
			oldest = handle;
	}
	if (!oldest.has_value())
		return false;
	OWL_CORE_WARN("OpenAL: No source left, the oldest sound is cut.")
	stop(*oldest);
	return true;
}

}// namespace owl::sound::openal
