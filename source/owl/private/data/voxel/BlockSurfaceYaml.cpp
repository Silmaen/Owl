/**
 * @file BlockSurfaceYaml.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "data/voxel/BlockSurfaceYaml.h"

namespace owl::data::voxel {

void emitBlockSurface(core::YamlEmitter& ioOut, const BlockSurface& iSurface) {
	if (iSurface == BlockSurface{})
		return;
	ioOut << core::yaml::Key << "surface" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "metallic" << core::yaml::Value << iSurface.metallic;
	ioOut << core::yaml::Key << "roughness" << core::yaml::Value << iSurface.roughness;
	ioOut << core::yaml::Key << "emissive" << core::yaml::Value << iSurface.emissive;
	ioOut << core::yaml::Key << "clearcoat" << core::yaml::Value << iSurface.clearcoat;
	ioOut << core::yaml::EndMap;
}

auto readBlockSurface(const core::YamlNode& iNode) -> BlockSurface {
	BlockSurface surface;
	if (!iNode || !iNode.isMap())
		return surface;
	surface.metallic = iNode["metallic"] ? iNode["metallic"].as<float>() : surface.metallic;
	surface.roughness = iNode["roughness"] ? iNode["roughness"].as<float>() : surface.roughness;
	surface.emissive = iNode["emissive"] ? iNode["emissive"].as<float>() : surface.emissive;
	surface.clearcoat = iNode["clearcoat"] ? iNode["clearcoat"].as<float>() : surface.clearcoat;
	return surface;
}

}// namespace owl::data::voxel
