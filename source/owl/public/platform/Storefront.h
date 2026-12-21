/**
 * @file Storefront.h
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace owl::platform {

/**
 * @brief
 *  What a game store gives a game: achievements, statistics, cloud files, rich presence and the store overlay.
 *
 * The engine knows no store. This class is the seam a game executable fills: it derives from it over the SDK of its
 * store (Steamworks, Epic, GOG, ...), which stays game code, and installs it with `app::EngineContext::setStorefront`.
 * Every function does nothing by default, so a game without a store, or a store without a feature, needs no test of
 * its own: the Lua table `store` calls these functions and reads the answers below as "nothing happened".
 *
 * The functions are called on the main thread. An implementation that has callbacks of its own pumps them from a layer
 * of the game.
 */
class OWL_API Storefront {
public:
	/// Receives the state of the store overlay each time it opens or closes.
	using OverlayListener = std::function<void(bool)>;

	Storefront() = default;

	Storefront(const Storefront&) = delete;

	Storefront(Storefront&&) = delete;

	auto operator=(const Storefront&) -> Storefront& = delete;

	auto operator=(Storefront&&) -> Storefront& = delete;

	virtual ~Storefront();

	/**
	 * @brief
	 *  Name of the store.
	 * @return The name (`Steam`), empty for the default implementation.
	 */
	[[nodiscard]] virtual auto getName() const -> std::string;

	/**
	 * @brief
	 *  Whether a store answers: the client runs and the player is signed in.
	 * @return True when the other functions do something.
	 */
	[[nodiscard]] virtual auto isAvailable() const -> bool;

	/**
	 * @brief
	 *  Unlock an achievement.
	 * @param[in] iId Identifier of the achievement in the store.
	 * @return True when the store took it (already unlocked counts), false otherwise.
	 */
	virtual auto unlockAchievement(std::string_view iId) -> bool;

	/**
	 * @brief
	 *  Whether an achievement is unlocked.
	 * @param[in] iId Identifier of the achievement in the store.
	 * @return True when it is unlocked.
	 */
	[[nodiscard]] virtual auto isAchievementUnlocked(std::string_view iId) const -> bool;

	/**
	 * @brief
	 *  Set a statistic.
	 * @param[in] iName Name of the statistic in the store.
	 * @param[in] iValue The value.
	 * @return True when the store took it.
	 */
	virtual auto setStat(std::string_view iName, double iValue) -> bool;

	/**
	 * @brief
	 *  Read a statistic.
	 * @param[in] iName Name of the statistic in the store.
	 * @return The value, nothing when the store has none.
	 */
	[[nodiscard]] virtual auto getStat(std::string_view iName) const -> std::optional<double>;

	/**
	 * @brief
	 *  Write a file in the cloud of the player.
	 * @param[in] iName Name of the file.
	 * @param[in] iData Its content.
	 * @return True when the store took it.
	 */
	virtual auto writeCloudFile(std::string_view iName, std::span<const uint8_t> iData) -> bool;

	/**
	 * @brief
	 *  Read a file of the cloud of the player.
	 * @param[in] iName Name of the file.
	 * @return Its content, nothing when the cloud has no such file.
	 */
	[[nodiscard]] virtual auto readCloudFile(std::string_view iName) const -> std::optional<std::vector<uint8_t>>;

	/**
	 * @brief
	 *  Set a rich presence entry, what friends see the player doing.
	 * @param[in] iKey Key of the entry.
	 * @param[in] iValue Its value; empty clears it.
	 * @return True when the store took it.
	 */
	virtual auto setPresence(std::string_view iKey, std::string_view iValue) -> bool;

	/**
	 * @brief
	 *  Open a page of the store overlay.
	 * @param[in] iPage Name of the page (`friends`, `achievements`, ...), the ones the store knows.
	 * @return True when the overlay opens.
	 */
	virtual auto openOverlay(std::string_view iPage) -> bool;

	/**
	 * @brief
	 *  Whether the store overlay is in front of the game.
	 * @return True while it is.
	 */
	[[nodiscard]] virtual auto isOverlayActive() const -> bool;

	/**
	 * @brief
	 *  Register the function told when the overlay opens or closes.
	 * @param[in] iListener The function, empty to stop.
	 */
	void setOverlayListener(OverlayListener iListener);

protected:
	/**
	 * @brief
	 *  Tell the listener the overlay changed: an implementation calls it from its store callback.
	 * @param[in] iActive Whether the overlay is now in front of the game.
	 */
	void notifyOverlay(bool iActive) const;

private:
	/// Function told when the overlay opens or closes.
	OverlayListener m_overlayListener;
};

}// namespace owl::platform
