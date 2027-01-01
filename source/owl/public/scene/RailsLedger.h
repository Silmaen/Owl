/**
 * @file RailsLedger.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/UUID.h"
#include "scene/RailsOrbit.h"

#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>

namespace owl::scene {

/**
 * @brief
 *  An amount carried by a craft on rails, growing or falling at a constant rate (`physics::PhysicCommand`
 *  `setRailsResource`): fuel, charge, air.
 */
struct OWL_API RailsResource {
	/// Amount at `epoch`, from 0 to `capacity`.
	double amount = 0.0;
	/// Highest amount; infinity never fills.
	double capacity = std::numeric_limits<double>::infinity();
	/// Change per second of the rails clock, below 0 for a consumption.
	double rate = 0.0;
	/// Time of the rails clock the amount holds at, in seconds.
	double epoch = 0.0;

	/**
	 * @brief
	 *  The amount at a time of the rails clock, in closed form.
	 * @param[in] iTime The time, in seconds; the amount at `epoch` before it.
	 * @return The amount, kept between 0 and the capacity.
	 */
	[[nodiscard]] auto getAmountAt(double iTime) const -> double;

	/**
	 * @brief
	 *  Time of the rails clock the resource gets empty or full at.
	 * @return The time, in seconds; none when the rate leads to neither or the amount is there already.
	 */
	[[nodiscard]] auto getLimitTime() const -> std::optional<double>;
};

/**
 * @brief
 *  Something that happens to a craft on rails at a date of the rails clock (`physics::PhysicCommand::takeRailsEvent`).
 */
struct OWL_API RailsEvent {
	/// What happens.
	enum struct Type : uint8_t {
		ResourceEmpty,///< A resource reaches 0.
		ResourceFull,///< A resource reaches its capacity.
		Alarm,///< The date chosen by the game.
		EnterShadow,///< The watched body hides the centre of the sun.
		LeaveShadow,///< The centre of the sun shows again.
		EnterInfluence,///< Into the sphere of influence of a source.
		LeaveInfluence,///< Out of the sphere of influence of a source.
	};
	/// Id of the rails orbit.
	uint64_t id = 0;
	/// What happens.
	Type type = Type::Alarm;
	/// Date of the event on the rails clock, in seconds, whenever it is read.
	double time = 0.0;
	/// Name of the resource; empty for the other events.
	std::string resource{};// NOLINT(readability-redundant-member-init): designated inits omit it
	/// Body casting the shadow, or source of the sphere of influence; 0 for the other events.
	core::UUID body{0};
};

/**
 * @brief
 *  What a rails orbit carries besides its elements: resources, an alarm and the events watched, saved with the record.
 *
 * It is changed through `physics::PhysicCommand`, which keeps the dates of its events in step.
 */
struct OWL_API RailsLedger {
	/// The resources, by name.
	std::map<std::string, RailsResource, std::less<>> resources;
	/// Date of the alarm on the rails clock, forgotten once given.
	std::optional<double> alarm;
	/// Body whose shadow is watched; 0 for none.
	core::UUID shadowBody{0};
	/// Entity of the directional light casting the shadow; 0 for the sun of the body (`component::getPlanetSun`).
	core::UUID shadowSun{0};
	/// The spheres of influence are watched.
	bool influence = false;
	/// Date the shadow and the spheres of influence are known up to, their events given.
	double watchedTo = 0.0;
	/// The orbit followed from `watchedTo` on: the record as it was there, its burn included.
	RailsOrbit arc;
	/// In the shadow at `watchedTo`; none until the first search.
	std::optional<bool> shadowed;
	/// Source whose sphere of influence holds the craft at `watchedTo`, 0 outside all; none until the first search.
	std::optional<core::UUID> sphere;

	/**
	 * @brief
	 *  Whether the place of the craft is watched.
	 * @return True with a shadow or the spheres of influence.
	 */
	[[nodiscard]] auto isWatching() const -> bool { return influence || shadowBody != core::UUID{0}; }

	/**
	 * @brief
	 *  Whether nothing is kept.
	 * @return True without a resource, an alarm or a watch.
	 */
	[[nodiscard]] auto isEmpty() const -> bool { return resources.empty() && !alarm && !isWatching(); }
};

}// namespace owl::scene
