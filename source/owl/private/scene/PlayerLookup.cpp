/**
 * @file PlayerLookup.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/PlayerLookup.h"

#include "scene/Scene.h"
#include "scene/component/components.h"

namespace owl::scene {

auto findPlayerEntity(Scene& ioScene) -> Entity {
	if (const Entity player = ioScene.getPrimaryPlayer(); player)
		return player;
	if (const auto walkers = ioScene.view<component::FirstPersonController>(); walkers.begin() != walkers.end())
		return Entity{*walkers.begin(), &ioScene};
	if (const auto voxels = ioScene.view<component::VoxelPlayer>(); voxels.begin() != voxels.end())
		return Entity{*voxels.begin(), &ioScene};
	return {};
}

}// namespace owl::scene
