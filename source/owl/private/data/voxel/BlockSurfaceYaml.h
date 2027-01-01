/**
 * @file BlockSurfaceYaml.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/YamlEmitter.h"
#include "core/YamlNode.h"
#include "data/voxel/Block.h"

namespace owl::data::voxel {

/**
 * @brief
 *  Emit the `surface` key of a block type, nothing when the surface is the default one.
 * @param[in,out] ioOut Emitter positioned inside the map of the block type.
 * @param[in] iSurface Surface to write.
 */
void emitBlockSurface(core::YamlEmitter& ioOut, const BlockSurface& iSurface);

/**
 * @brief
 *  Read a `surface` map; the fields absent keep their default value.
 * @param[in] iNode YAML map of the surface.
 * @return The surface read, the default one when the node is not a map.
 */
auto readBlockSurface(const core::YamlNode& iNode) -> BlockSurface;

}// namespace owl::data::voxel
