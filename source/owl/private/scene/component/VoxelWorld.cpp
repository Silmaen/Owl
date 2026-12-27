/**
 * @file VoxelWorld.cpp
 * @author Silmaen
 * @date 04/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "scene/component/VoxelWorld.h"

#include <algorithm>
#include <cstdint>
#include <tuple>
#include <vector>

namespace owl::scene::component {

namespace {
auto renderKindName(const data::voxel::BlockRenderKind iKind) -> const char* {
	switch (iKind) {
		case data::voxel::BlockRenderKind::Air:
			return "Air";
		case data::voxel::BlockRenderKind::Transparent:
			return "Transparent";
		case data::voxel::BlockRenderKind::Water:
			return "Water";
		case data::voxel::BlockRenderKind::Cutout:
			return "Cutout";
		case data::voxel::BlockRenderKind::Opaque:
			return "Opaque";
	}
	return "Opaque";
}

auto renderKindFrom(const std::string& iName) -> data::voxel::BlockRenderKind {
	if (iName == "Air")
		return data::voxel::BlockRenderKind::Air;
	if (iName == "Transparent")
		return data::voxel::BlockRenderKind::Transparent;
	if (iName == "Water")
		return data::voxel::BlockRenderKind::Water;
	if (iName == "Cutout")
		return data::voxel::BlockRenderKind::Cutout;
	return data::voxel::BlockRenderKind::Opaque;
}

void emitSurface(core::YamlEmitter& ioOut, const data::voxel::BlockSurface& iSurface) {
	if (iSurface == data::voxel::BlockSurface{})
		return;
	ioOut << core::yaml::Key << "surface" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "metallic" << core::yaml::Value << iSurface.metallic;
	ioOut << core::yaml::Key << "roughness" << core::yaml::Value << iSurface.roughness;
	ioOut << core::yaml::Key << "emissive" << core::yaml::Value << iSurface.emissive;
	ioOut << core::yaml::Key << "clearcoat" << core::yaml::Value << iSurface.clearcoat;
	ioOut << core::yaml::EndMap;
}

auto readSurface(const core::YamlNode& iNode) -> data::voxel::BlockSurface {
	data::voxel::BlockSurface surface;
	if (!iNode || !iNode.isMap())
		return surface;
	surface.metallic = iNode["metallic"] ? iNode["metallic"].as<float>() : surface.metallic;
	surface.roughness = iNode["roughness"] ? iNode["roughness"].as<float>() : surface.roughness;
	surface.emissive = iNode["emissive"] ? iNode["emissive"].as<float>() : surface.emissive;
	surface.clearcoat = iNode["clearcoat"] ? iNode["clearcoat"].as<float>() : surface.clearcoat;
	return surface;
}

void parseTerrain(const core::YamlNode& iNode, data::voxel::TerrainParams& oTerrain) {
	if (iNode["Seed"])
		oTerrain.seed = iNode["Seed"].as<uint32_t>();
	if (iNode["Frequency"])
		oTerrain.frequency = iNode["Frequency"].as<float>();
	if (iNode["Octaves"])
		oTerrain.octaves = iNode["Octaves"].as<uint32_t>();
	if (iNode["Lacunarity"])
		oTerrain.lacunarity = iNode["Lacunarity"].as<float>();
	if (iNode["Persistence"])
		oTerrain.persistence = iNode["Persistence"].as<float>();
	if (iNode["BaseHeight"])
		oTerrain.baseHeight = iNode["BaseHeight"].as<int32_t>();
	if (iNode["Amplitude"])
		oTerrain.amplitude = iNode["Amplitude"].as<int32_t>();
	if (iNode["SeaLevel"])
		oTerrain.seaLevel = iNode["SeaLevel"].as<int32_t>();
	if (iNode["DirtDepth"])
		oTerrain.dirtDepth = iNode["DirtDepth"].as<int32_t>();
	if (iNode["CaveFrequency"])
		oTerrain.caveFrequency = iNode["CaveFrequency"].as<float>();
	if (iNode["CaveThreshold"])
		oTerrain.caveThreshold = iNode["CaveThreshold"].as<float>();
	if (iNode["Biomes"])
		oTerrain.biomes = iNode["Biomes"].as<bool>();
	if (iNode["BiomeFrequency"])
		oTerrain.biomeFrequency = iNode["BiomeFrequency"].as<float>();
	if (const auto ids = iNode["BlockIds"]; ids && ids.isSequence() && ids.size() >= 5) {
		oTerrain.stone = ids[0].as<uint16_t>();
		oTerrain.grass = ids[1].as<uint16_t>();
		oTerrain.dirt = ids[2].as<uint16_t>();
		oTerrain.sand = ids[3].as<uint16_t>();
		oTerrain.water = ids[4].as<uint16_t>();
		if (ids.size() >= 6)
			oTerrain.snow = ids[5].as<uint16_t>();
	}
}

// The chunk coordinates in a fixed order, so the same world always writes the same text.
auto sortedChunks(const data::voxel::VoxelWorld& iWorld) -> std::vector<math::vec3i> {
	auto coords = iWorld.chunkCoordinates();
	std::ranges::sort(coords, [](const math::vec3i& iA, const math::vec3i& iB) -> bool {
		return std::tuple{iA.y(), iA.z(), iA.x()} < std::tuple{iB.y(), iB.z(), iB.x()};
	});
	return coords;
}
}// namespace

void VoxelWorld::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;// VoxelWorld
	emitter << core::yaml::Key << "SunDirection" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			<< sunDirection.x() << sunDirection.y() << sunDirection.z() << core::yaml::EndSeq;
	emitter << core::yaml::Key << "Ambient" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			<< ambient.x() << ambient.y() << ambient.z() << core::yaml::EndSeq;
	if (!tilesetPath.empty())
		emitter << core::yaml::Key << "Tileset" << core::yaml::Value
				<< data::assets::toAssetReference(tilesetPath.generic_string());
	emitter << core::yaml::Key << "ProceduralTerrain" << core::yaml::Value << proceduralTerrain;
	emitter << core::yaml::Key << "StreamRadius" << core::yaml::Value << streamRadius;
	emitter << core::yaml::Key << "StreamHeight" << core::yaml::Value << streamHeight;
	emitter << core::yaml::Key << "EditorStreamRadius" << core::yaml::Value << editorStreamRadius;
	emitter << core::yaml::Key << "EditorStreamHeight" << core::yaml::Value << editorStreamHeight;
	emitter << core::yaml::Key << "AmbientOcclusion" << core::yaml::Value << ambientOcclusion;
	emitter << core::yaml::Key << "Terrain" << core::yaml::Value << core::yaml::BeginMap;
	emitter << core::yaml::Key << "Seed" << core::yaml::Value << terrain.seed;
	emitter << core::yaml::Key << "Frequency" << core::yaml::Value << terrain.frequency;
	emitter << core::yaml::Key << "Octaves" << core::yaml::Value << terrain.octaves;
	emitter << core::yaml::Key << "Lacunarity" << core::yaml::Value << terrain.lacunarity;
	emitter << core::yaml::Key << "Persistence" << core::yaml::Value << terrain.persistence;
	emitter << core::yaml::Key << "BaseHeight" << core::yaml::Value << terrain.baseHeight;
	emitter << core::yaml::Key << "Amplitude" << core::yaml::Value << terrain.amplitude;
	emitter << core::yaml::Key << "SeaLevel" << core::yaml::Value << terrain.seaLevel;
	emitter << core::yaml::Key << "DirtDepth" << core::yaml::Value << terrain.dirtDepth;
	emitter << core::yaml::Key << "CaveFrequency" << core::yaml::Value << terrain.caveFrequency;
	emitter << core::yaml::Key << "CaveThreshold" << core::yaml::Value << terrain.caveThreshold;
	emitter << core::yaml::Key << "Biomes" << core::yaml::Value << terrain.biomes;
	emitter << core::yaml::Key << "BiomeFrequency" << core::yaml::Value << terrain.biomeFrequency;
	emitter << core::yaml::Key << "BlockIds" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
			<< terrain.stone << terrain.grass << terrain.dirt << terrain.sand << terrain.water << terrain.snow
			<< core::yaml::EndSeq;
	emitter << core::yaml::EndMap;
	emitter << core::yaml::Key << "Blocks" << core::yaml::Value << core::yaml::BeginSeq;
	for (size_t id = 1; id < registry.count(); ++id) {
		const auto& block = registry.get(static_cast<data::voxel::BlockId>(id));
		emitter << core::yaml::BeginMap;
		emitter << core::yaml::Key << "id" << core::yaml::Value << id;
		emitter << core::yaml::Key << "name" << core::yaml::Value << block.name;
		emitter << core::yaml::Key << "render" << core::yaml::Value << renderKindName(block.renderKind);
		emitter << core::yaml::Key << "solid" << core::yaml::Value << block.solid;
		if (!block.breakable)
			emitter << core::yaml::Key << "breakable" << core::yaml::Value << false;
		emitter << core::yaml::Key << "faces" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto face: block.faceTextures) emitter << face;
		emitter << core::yaml::EndSeq;
		emitSurface(emitter, block.surface);
		emitter << core::yaml::EndMap;
	}
	emitter << core::yaml::EndSeq;
	// A procedural world streams its chunks from the seed: only the edited ones are kept, emptied ones included.
	if (!proceduralTerrain || !editedChunks.empty()) {
		emitter << core::yaml::Key << "Chunks" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& coord: sortedChunks(world)) {
			const auto chunk = world.getChunk(coord);
			const bool edited = proceduralTerrain && editedChunks.contains(chunkKey(coord));
			if (!chunk || (proceduralTerrain ? !edited : chunk->isEmpty()))
				continue;
			emitter << core::yaml::BeginMap;
			emitter << core::yaml::Key << "Coord" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
					<< coord.x() << coord.y() << coord.z() << core::yaml::EndSeq;
			emitter << core::yaml::Key << "Data" << core::yaml::Value << chunk->encode();
			emitter << core::yaml::EndMap;
		}
		emitter << core::yaml::EndSeq;
	}
	emitter << core::yaml::EndMap;// VoxelWorld
}

namespace {

void readBlocks(const core::YamlNode& iBlocks, data::voxel::BlockRegistry& ioRegistry) {
	if (!iBlocks || !iBlocks.isSequence())
		return;
	for (const auto blockNode: iBlocks) {
		data::voxel::BlockType block;
		if (blockNode["name"])
			block.name = blockNode["name"].as<std::string>();
		block.renderKind = blockNode["render"] ? renderKindFrom(blockNode["render"].as<std::string>())
											   : data::voxel::BlockRenderKind::Opaque;
		block.solid = blockNode["solid"] ? blockNode["solid"].as<bool>() : true;
		block.breakable = blockNode["breakable"] ? blockNode["breakable"].as<bool>() : true;
		if (const auto faces = blockNode["faces"]; faces && faces.isSequence()) {
			for (size_t f = 0; f < data::voxel::g_FaceCount && f < faces.size(); ++f)
				block.faceTextures[f] = faces[f].as<uint16_t>();
		}
		block.surface = readSurface(blockNode["surface"]);
		(void) ioRegistry.registerBlock(block);
	}
}

void readChunks(const core::YamlNode& iChunks, VoxelWorld& ioWorld) {
	if (!iChunks || !iChunks.isSequence())
		return;
	for (const auto chunkNode: iChunks) {
		const auto coordNode = chunkNode["Coord"];
		if (!coordNode || !coordNode.isSequence() || coordNode.size() < 3)
			continue;
		const math::vec3i coord{coordNode[0].as<int32_t>(), coordNode[1].as<int32_t>(), coordNode[2].as<int32_t>()};
		const auto chunk = ioWorld.world.getOrCreateChunk(coord);
		if (chunkNode["Data"])
			(void) chunk->decode(chunkNode["Data"].as<std::string>());
		chunk->markClean();
		if (ioWorld.proceduralTerrain)
			ioWorld.editedChunks.insert(VoxelWorld::chunkKey(coord));
	}
}

}// namespace

void VoxelWorld::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (const auto sun = node["SunDirection"]; sun && sun.isSequence() && sun.size() >= 3)
		sunDirection = math::vec3{sun[0].as<float>(), sun[1].as<float>(), sun[2].as<float>()};
	if (const auto amb = node["Ambient"]; amb && amb.isSequence() && amb.size() >= 3)
		ambient = math::vec3{amb[0].as<float>(), amb[1].as<float>(), amb[2].as<float>()};
	tilesetPath.clear();
	tileset.reset();
	if (const auto ts = node["Tileset"]; ts)
		tilesetPath = data::assets::toAssetPath(ts.as<std::string>());
	registry = data::voxel::BlockRegistry{};
	readBlocks(node["Blocks"], registry);
	proceduralTerrain = node["ProceduralTerrain"] ? node["ProceduralTerrain"].as<bool>() : false;
	if (const auto sr = node["StreamRadius"]; sr)
		streamRadius = sr.as<int32_t>();
	if (const auto sh = node["StreamHeight"]; sh)
		streamHeight = sh.as<int32_t>();
	if (const auto esr = node["EditorStreamRadius"]; esr)
		editorStreamRadius = esr.as<int32_t>();
	if (const auto esh = node["EditorStreamHeight"]; esh)
		editorStreamHeight = esh.as<int32_t>();
	if (const auto ao = node["AmbientOcclusion"]; ao)
		ambientOcclusion = ao.as<bool>();
	terrain = data::voxel::TerrainParams{};
	if (const auto t = node["Terrain"]; t && t.isMap())
		parseTerrain(t, terrain);
	world.clear();
	editedChunks.clear();
	pendingChunks.clear();
	readChunks(node["Chunks"], *this);
}

auto VoxelWorld::chunkKey(const math::vec3i& iCoord) -> uint64_t {
	const auto encode = [](const int32_t iValue) -> uint64_t {
		return static_cast<uint64_t>(static_cast<int64_t>(iValue) + (1 << 20)) & 0x1FFFFF;
	};
	return encode(iCoord.x()) | (encode(iCoord.y()) << 21) | (encode(iCoord.z()) << 42);
}

auto VoxelWorld::chunkCoordinate(const uint64_t iKey) -> math::vec3i {
	const auto decode = [](const uint64_t iBits) -> int32_t {
		return static_cast<int32_t>(static_cast<int64_t>(iBits & 0x1FFFFF) - (1 << 20));
	};
	return math::vec3i{decode(iKey), decode(iKey >> 21), decode(iKey >> 42)};
}

auto VoxelWorld::editBlock(const math::vec3i& iBlock, const data::voxel::BlockId iId,
						   const data::voxel::PackedMeta iMeta) -> bool {
	if (proceduralTerrain) {
		const math::vec3i coord = data::voxel::worldToChunk(iBlock);
		if (!world.hasChunk(coord))
			return false;
		editedChunks.insert(chunkKey(coord));
	}
	world.setBlock(iBlock, iId, iMeta);
	world.markNeighborChunksDirty(iBlock);
	return true;
}

void VoxelWorld::regenerate() {
	world.clear();
	pendingChunks.clear();
	editedChunks.clear();
}

}// namespace owl::scene::component
