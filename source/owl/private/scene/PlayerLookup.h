/**
 * @file PlayerLookup.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "scene/Entity.h"

namespace owl::scene {

class Scene;

/**
 * @brief
 *  Find the player of the scene for the triggers and the behaviour trees: the primary player, else the first entity
 *  walking in first person or in voxels.
 * @param[in,out] ioScene The scene to search.
 * @return The player, a null entity when there is none.
 */
[[nodiscard]] auto findPlayerEntity(Scene& ioScene) -> Entity;

}// namespace owl::scene
