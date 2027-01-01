/**
 * @file RailsEvents.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include <cstdint>

namespace owl::scene {
class Scene;
}// namespace owl::scene

namespace owl::physics {

/**
 * @brief
 *  Watch the events of a rails orbit on the record that has just replaced it.
 * @param[in,out] ioScene The scene.
 * @param[in] iId The id of the record.
 */
void onRailsOrbitReplaced(scene::Scene& ioScene, uint64_t iId);

/**
 * @brief
 *  Watch the events of a rails orbit on its record after a burn has started or stopped.
 * @param[in,out] ioScene The scene.
 * @param[in] iId The id of the record.
 */
void onRailsThrustChanged(scene::Scene& ioScene, uint64_t iId);

/**
 * @brief
 *  Forget the resources and the events of a rails orbit.
 * @param[in,out] ioScene The scene.
 * @param[in] iId The id of the record.
 */
void forgetRailsLedger(scene::Scene& ioScene, uint64_t iId);

}// namespace owl::physics
