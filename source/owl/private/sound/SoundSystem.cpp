/**
 * @file SoundSystem.cpp
 * @author Silmaen
 * @date 11/5/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "sound/SoundSystem.h"

#include "null/SoundData.h"
#if OWL_WITH_AUDIO
#include "openal/SoundData.h"
#endif

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>

namespace owl::sound {

SoundSystem::SoundSystem(const SoundAPI::Type iType) : m_type{iType}, mp_api{SoundAPI::create(iType)} {
	if (mp_api)
		mp_mixer = mkUniq<Mixer>(*mp_api);
	mp_library = mkUniq<SoundLibrary>(
			[this](const std::filesystem::path& iFile) -> shared<SoundData> { return createData(iFile); },
			[this](const SoundData::Specification& iSpec) -> shared<SoundData> { return createData(iSpec); });
}

SoundSystem::~SoundSystem() {
	mp_library.reset();
	mp_mixer.reset();
	mp_api.reset();
}

void SoundSystem::init() {
	OWL_PROFILE_FUNCTION()

	mp_library->clear();
	if (mp_api)
		mp_api->init();
	m_state = getApiState() == SoundAPI::State::Ready ? State::Running : State::Error;
}

void SoundSystem::shutdown() {
	mp_library->clear();
	mp_mixer.reset();
	mp_api.reset();
	m_state = State::Stopped;
}

auto SoundSystem::getApiState() const -> SoundAPI::State {
	return mp_api ? mp_api->getState() : SoundAPI::State::Error;
}

auto SoundSystem::requireInit() const -> bool { return mp_api && mp_api->requireInit(); }

auto SoundSystem::createData(const SoundData::Specification& iSpec) const -> shared<SoundData> {
	switch (m_type) {
		case SoundAPI::Type::Null:
			return mkShared<null::SoundData>(iSpec);
		case SoundAPI::Type::OpenAl:
#if OWL_WITH_AUDIO
			return mkShared<openal::SoundData>(iSpec);
#else
			break;// OpenAL not built (OWL_MODULE_AUDIO=OFF)
#endif
	}
	OWL_CORE_ERROR("SoundSystem: Unknown sound API type.")
	return nullptr;
}

auto SoundSystem::createData(const std::filesystem::path& iPath) const -> shared<SoundData> {
	return createData(SoundData::Specification{.file = iPath,
											   .trimStart = 0.f,
											   .trimEnd = 0.f,
											   .loopStart = 0.f,
											   .loopEnd = 0.f});
}

auto SoundSystem::getVariantData(const SoundVariant& iVariant) -> shared<SoundData> {
	auto& library = *mp_library;
	const auto key = getVariantKey(iVariant);
	if (library.exists(key))
		return library.get(key);
	if (key == iVariant.file)
		return library.load(key);
	auto data = createData(getVariantSpecification(iVariant));
	if (data)
		library.add(key, data);
	return data;
}

auto SoundSystem::playAsset(const std::string& iAsset, const PlayParams& iParams) -> SoundHandle {
	if (iAsset.empty())
		return invalidSoundHandle;
	if (!SoundCue::isCue(iAsset)) {
		const auto data = getVariantData(
				{.file = iAsset, .trimStart = 0.f, .trimEnd = 0.f, .loopStart = 0.f, .loopEnd = 0.f, .weight = 1.f});
		return data ? play(data, iParams) : invalidSoundHandle;
	}
	std::optional<SoundCue> cue;
	{
		const std::scoped_lock<std::mutex> lock{m_cueMutex};
		if (const auto found = m_cues.find(iAsset); found != m_cues.end())
			cue = found->second;
	}
	if (!cue) {
		cue = SoundCue::load(iAsset);
		if (!cue)
			return invalidSoundHandle;
		const std::scoped_lock<std::mutex> lock{m_cueMutex};
		m_cues.insert_or_assign(iAsset, *cue);
	}
	const auto pick = cue->pick(m_random());
	if (!pick)
		return invalidSoundHandle;
	const auto data = getVariantData(cue->variants[pick->variant]);
	if (!data)
		return invalidSoundHandle;
	auto params = iParams;
	params.volume *= pick->volume;
	params.pitch *= pick->pitch;
	params.loop = params.loop || cue->loop;
	if (!params.bus)
		params.bus = cue->bus;
	return play(data, params);
}

auto SoundSystem::playMusic(const std::string& iAsset, const float iFadeSeconds) -> SoundHandle {
	auto* mixer = getMixer();
	if (mixer == nullptr) {
		OWL_CORE_WARN("SoundSystem: No sound backend to play the music '{}'.", iAsset)
		return invalidSoundHandle;
	}
	const SoundHandle track = playAsset(iAsset, PlayParams{.volume = 1.f, .loop = true, .bus = Bus::Music});
	if (track == invalidSoundHandle) {
		OWL_CORE_WARN("SoundSystem: Music '{}' could not be played.", iAsset)
		return invalidSoundHandle;
	}
	mixer->setMusic(track, iFadeSeconds);
	return track;
}

void SoundSystem::forgetCue(const std::string& iAsset) {
	const std::scoped_lock<std::mutex> lock{m_cueMutex};
	m_cues.erase(iAsset);
}

void SoundSystem::frame(const core::Timestep& iTs) {
	if (!mp_api)
		return;
	mp_api->frame(iTs);
	{
		const auto now = std::chrono::steady_clock::now();
		const std::scoped_lock<std::mutex> lock{m_placementMutex};
		std::erase_if(m_placements,
					  [now](const auto& iEntry) -> bool { return now - iEntry.second.time > std::chrono::seconds{1}; });
	}
	mp_mixer->update(iTs.getSeconds());
}

auto SoundSystem::play(const shared<SoundData>& iData, const PlayParams& iParams) -> SoundHandle {
	return mp_mixer ? mp_mixer->play(iData, iParams) : invalidSoundHandle;
}

void SoundSystem::stop(const SoundHandle iHandle) {
	if (mp_mixer)
		mp_mixer->stop(iHandle);
}

void SoundSystem::pause(const SoundHandle iHandle) {
	if (mp_api)
		mp_api->pause(iHandle);
}

void SoundSystem::resume(const SoundHandle iHandle) {
	if (mp_api)
		mp_api->resume(iHandle);
}

void SoundSystem::setVolume(const SoundHandle iHandle, const float iVolume) {
	if (mp_mixer)
		mp_mixer->setVolume(iHandle, iVolume);
}

void SoundSystem::setFilter(const SoundHandle iHandle, const Filter& iFilter) {
	if (mp_mixer)
		mp_mixer->setFilter(iHandle, iFilter);
}

void SoundSystem::setPitch(const SoundHandle iHandle, const float iPitch) {
	if (mp_api)
		mp_api->setPitch(iHandle, iPitch);
}

void SoundSystem::setLoop(const SoundHandle iHandle, const bool iLoop) {
	if (mp_api)
		mp_api->setLoop(iHandle, iLoop);
}

void SoundSystem::setPosition(const SoundHandle iHandle, const math::vec3f& iPosition) {
	if (mp_api)
		mp_api->setPosition(iHandle, iPosition);
}

void SoundSystem::placeSound(const SoundHandle iHandle, const math::vec3f& iPosition) {
	if (!mp_api)
		return;
	const auto now = std::chrono::steady_clock::now();
	math::vec3f velocity{0.f, 0.f, 0.f};
	{
		const std::scoped_lock<std::mutex> lock{m_placementMutex};
		if (const auto found = m_placements.find(iHandle); found != m_placements.end()) {
			const auto elapsed = std::chrono::duration<float>(now - found->second.time).count();
			if (elapsed > 1e-4f && elapsed < 1.f)
				velocity = (iPosition - found->second.position) / elapsed;
		}
		m_placements.insert_or_assign(iHandle, Placement{.position = iPosition, .time = now});
	}
	mp_api->setPosition(iHandle, iPosition);
	mp_api->setVelocity(iHandle, velocity);
}

void SoundSystem::setVelocity(const SoundHandle iHandle, const math::vec3f& iVelocity) {
	if (mp_api)
		mp_api->setVelocity(iHandle, iVelocity);
}

void SoundSystem::setListenerPosition(const math::vec3f& iPosition) {
	if (mp_api)
		mp_api->setListenerPosition(iPosition);
}

void SoundSystem::setListenerOrientation(const math::vec3f& iForward, const math::vec3f& iUp) {
	if (mp_api)
		mp_api->setListenerOrientation(iForward, iUp);
}

void SoundSystem::setListenerVelocity(const math::vec3f& iVelocity) {
	if (mp_api)
		mp_api->setListenerVelocity(iVelocity);
}

void SoundSystem::setListenerGain(const float iGain) {
	if (mp_api)
		mp_api->setListenerGain(iGain);
}

void SoundSystem::stopAll() {
	if (mp_api)
		mp_api->stopAll();
	if (mp_mixer)
		mp_mixer->clear();
}

auto SoundSystem::isPlaying(const SoundHandle iHandle) const -> bool { return mp_api && mp_api->isPlaying(iHandle); }

}// namespace owl::sound
