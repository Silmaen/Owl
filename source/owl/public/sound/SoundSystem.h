/**
 * @file SoundSystem.h
 * @author Silmaen
 * @date 11/5/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "Mixer.h"
#include "SoundAPI.h"
#include "SoundCue.h"
#include "SoundData.h"
#include "SoundHandle.h"
#include "core/Core.h"
#include "core/Timestep.h"
#include "math/vectors.h"

#include <data/assets/AssetLibrary.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <tuple>
#include <unordered_map>

namespace owl::sound {

/**
 * @brief
 *  The sound of an engine context: its back-end, the mixer over it and the library of the loaded sounds.
 *
 * Owned by `app::EngineContext` (`getSound()`); the application replaces the Null one by the back-end it opens.
 */
class OWL_API SoundSystem final {
public:
	/// Library of the loaded sounds.
	using SoundLibrary = data::assets::AssetLibrary<SoundData>;

	SoundSystem(const SoundSystem&) = delete;

	SoundSystem(SoundSystem&&) = delete;

	auto operator=(const SoundSystem&) -> SoundSystem& = delete;

	auto operator=(SoundSystem&&) -> SoundSystem& = delete;

	/**
	 * @brief
	 *  Create the sound on a back-end, not initialised yet (`init`).
	 * @param[in] iType The back-end.
	 */
	explicit SoundSystem(SoundAPI::Type iType = SoundAPI::Type::Null);

	~SoundSystem();

	/// The state of the sound system.
	enum struct State : uint8_t {
		Created,///< Back-end created, not initialised.
		Running,///< Back-end initialised.
		Stopped,///< Shut down.
		Error,///< The back-end failed.
	};

	/**
	 * @brief
	 *  Initialise the back-end and start a new sound library.
	 */
	void init();

	/**
	 * @brief
	 *  Release the sounds and the back-end.
	 */
	void shutdown();

	/**
	 * @brief
	 *  State of the system.
	 * @return The state.
	 */
	[[nodiscard]] auto getState() const -> State { return m_state; }

	/**
	 * @brief
	 *  State of the back-end.
	 * @return The back-end state, `Error` without one.
	 */
	[[nodiscard]] auto getApiState() const -> SoundAPI::State;

	/**
	 * @brief
	 *  Type of the back-end.
	 * @return The back-end type.
	 */
	[[nodiscard]] auto getApi() const -> SoundAPI::Type { return m_type; }

	/**
	 * @brief
	 *  Whether the back-end needs `init`.
	 * @return True when it does.
	 */
	[[nodiscard]] auto requireInit() const -> bool;

	/**
	 * @brief
	 *  The mixer (buses, music, ducking).
	 * @return The mixer, null without a back-end.
	 */
	[[nodiscard]] auto getMixer() const -> Mixer* { return mp_mixer.get(); }

	/**
	 * @brief
	 *  The back-end.
	 * @return The back-end, null when it could not be created.
	 */
	[[nodiscard]] auto getBackend() const -> SoundAPI* { return mp_api.get(); }

	/**
	 * @brief
	 *  The library of the loaded sounds.
	 * @return The library.
	 */
	[[nodiscard]] auto getSoundLibrary() -> SoundLibrary& { return *mp_library; }

	/**
	 * @brief
	 *  Create sound data for the back-end.
	 * @param[in] iSpec The specification of the sound.
	 * @return The data, null when the back-end cannot hold it.
	 */
	[[nodiscard]] auto createData(const SoundData::Specification& iSpec) const -> shared<SoundData>;

	/**
	 * @brief
	 *  Create sound data for the back-end from a whole file.
	 * @param[in] iPath The sound file.
	 * @return The data, null when the back-end cannot hold it.
	 */
	[[nodiscard]] auto createData(const std::filesystem::path& iPath) const -> shared<SoundData>;

	/**
	 * @brief
	 *  Play a sound with the default parameters.
	 * @param[in] iData The sound.
	 */
	void playSound(const shared<SoundData>& iData) { std::ignore = play(iData, PlayParams{}); }

	/**
	 * @brief
	 *  Play a sound through the mixer.
	 * @param[in] iData The sound.
	 * @param[in] iParams How to play it.
	 * @return Its handle, `invalidSoundHandle` when nothing plays.
	 */
	auto play(const shared<SoundData>& iData, const PlayParams& iParams) -> SoundHandle;

	/**
	 * @brief
	 *  Play a sound asset: an audio file, or a `.owlsound` cue whose take, volume and pitch are picked at random.
	 *
	 * The sound data is loaded into the sound library on first use. A cue multiplies the volume and the pitch of the
	 * parameters and loops when either asks for it; when the parameters name no bus, the cue's bus is used.
	 * @param[in] iAsset The asset, relative to the asset folders.
	 * @param[in] iParams The play parameters.
	 * @return The sound handle, or invalidSoundHandle on failure.
	 */
	auto playAsset(const std::string& iAsset, const PlayParams& iParams) -> SoundHandle;

	/**
	 * @brief
	 *  Drop a cue from the cache, so that its next play reads the file again.
	 * @param[in] iAsset The cue, relative to the asset folders.
	 */
	void forgetCue(const std::string& iAsset);

	/**
	 * @brief
	 *  Play a music track on the Music bus, looping, crossfading from the track playing.
	 * @param[in] iAsset The asset, relative to the asset folders.
	 * @param[in] iFadeSeconds Length of the crossfade.
	 * @return The handle of the new track, or invalidSoundHandle on failure (the old track keeps playing).
	 */
	auto playMusic(const std::string& iAsset, float iFadeSeconds) -> SoundHandle;

	/**
	 * @brief
	 *  Stop a sound.
	 * @param[in] iHandle The sound.
	 */
	void stop(SoundHandle iHandle);

	/**
	 * @brief
	 *  Pause a sound.
	 * @param[in] iHandle The sound.
	 */
	void pause(SoundHandle iHandle);

	/**
	 * @brief
	 *  Resume a paused sound.
	 * @param[in] iHandle The sound.
	 */
	void resume(SoundHandle iHandle);

	/**
	 * @brief
	 *  Set the volume of a sound.
	 * @param[in] iHandle The sound.
	 * @param[in] iVolume The volume.
	 */
	void setVolume(SoundHandle iHandle, float iVolume);

	/**
	 * @brief
	 *  Set the filter of a sound.
	 * @param[in] iHandle The sound.
	 * @param[in] iFilter The filter.
	 */
	void setFilter(SoundHandle iHandle, const Filter& iFilter);

	/**
	 * @brief
	 *  Set the pitch of a sound.
	 * @param[in] iHandle The sound.
	 * @param[in] iPitch The pitch.
	 */
	void setPitch(SoundHandle iHandle, float iPitch);

	/**
	 * @brief
	 *  Loop a sound or not.
	 * @param[in] iHandle The sound.
	 * @param[in] iLoop True to loop.
	 */
	void setLoop(SoundHandle iHandle, bool iLoop);

	/**
	 * @brief
	 *  Set the position of a spatial sound.
	 * @param[in] iHandle The sound.
	 * @param[in] iPosition The position.
	 */
	void setPosition(SoundHandle iHandle, const math::vec3f& iPosition);

	/**
	 * @brief
	 *  Place a sound in the world and give it the Doppler velocity of its motion since the previous call.
	 *
	 * A sound played without a position becomes spatial. The velocity comes from the distance covered and the time
	 * elapsed between two calls; a sound not moved for a second starts again from rest.
	 * @param[in] iHandle The sound.
	 * @param[in] iPosition The position.
	 */
	void placeSound(SoundHandle iHandle, const math::vec3f& iPosition);

	/**
	 * @brief
	 *  Set the velocity of a spatial sound (Doppler).
	 * @param[in] iHandle The sound.
	 * @param[in] iVelocity The velocity.
	 */
	void setVelocity(SoundHandle iHandle, const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Set the position of the listener.
	 * @param[in] iPosition The position.
	 */
	void setListenerPosition(const math::vec3f& iPosition);

	/**
	 * @brief
	 *  Set the orientation of the listener.
	 * @param[in] iForward The forward direction.
	 * @param[in] iUp The up direction.
	 */
	void setListenerOrientation(const math::vec3f& iForward, const math::vec3f& iUp);

	/**
	 * @brief
	 *  Set the velocity of the listener (Doppler).
	 * @param[in] iVelocity The velocity.
	 */
	void setListenerVelocity(const math::vec3f& iVelocity);

	/**
	 * @brief
	 *  Set the gain of the listener (0 mutes everything).
	 * @param[in] iGain The gain.
	 */
	void setListenerGain(float iGain);

	/**
	 * @brief
	 *  Stop every sound but the ones the mixer put aside (`Mixer::holdAll`).
	 */
	void stopAll();

	/**
	 * @brief
	 *  Whether a sound plays.
	 * @param[in] iHandle The sound.
	 * @return True while it plays.
	 */
	[[nodiscard]] auto isPlaying(SoundHandle iHandle) const -> bool;

	/**
	 * @brief
	 *  Advance the back-end and the mixer by one frame.
	 * @param[in] iTs The time step.
	 */
	void frame(const core::Timestep& iTs);

private:
	/// Type of the back-end.
	SoundAPI::Type m_type;
	/// The back-end.
	uniq<SoundAPI> mp_api;
	/// The mixer over the back-end.
	uniq<Mixer> mp_mixer;
	/// The loaded sounds.
	uniq<SoundLibrary> mp_library;
	/// The state of the system.
	State m_state = State::Created;
	/// Guards the cues.
	std::mutex m_cueMutex;
	/// The `.owlsound` cues read, by asset.
	std::map<std::string, SoundCue, std::less<>> m_cues;
	/// Draws the takes of the cues.
	std::mt19937_64 m_random{std::random_device{}()};

	/// Last position given to a sound by `placeSound`, with the instant of the call.
	struct Placement {
		/// Position.
		math::vec3f position;
		/// Instant of the call.
		std::chrono::steady_clock::time_point time;
	};

	/// Guards the placements.
	std::mutex m_placementMutex;
	/// The last placement of each sound moved by `placeSound`.
	std::unordered_map<SoundHandle, Placement> m_placements;

	/**
	 * @brief
	 *  The data of one take, loaded into the library on first use.
	 * @param[in] iVariant The take.
	 * @return The data, null when it cannot be read.
	 */
	auto getVariantData(const SoundVariant& iVariant) -> shared<SoundData>;
};

}// namespace owl::sound
