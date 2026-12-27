/**
 * @file Block.cpp
 * @author Silmaen
 * @date 03/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/YamlEmitter.h"
#include "data/voxel/Block.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <sstream>

namespace owl::data::voxel {

namespace {
auto makeAir() -> BlockType {
	BlockType air;
	air.name = "air";
	air.renderKind = BlockRenderKind::Air;
	air.solid = false;
	return air;
}

auto renderKindToString(const BlockRenderKind iKind) -> const char* {
	switch (iKind) {
		case BlockRenderKind::Air:
			return "Air";
		case BlockRenderKind::Opaque:
			return "Opaque";
		case BlockRenderKind::Transparent:
			return "Transparent";
		case BlockRenderKind::Water:
			return "Water";
		case BlockRenderKind::Cutout:
			return "Cutout";
	}
	return "Opaque";
}

auto renderKindFromString(const std::string& iName) -> BlockRenderKind {
	if (iName == "Air")
		return BlockRenderKind::Air;
	if (iName == "Transparent")
		return BlockRenderKind::Transparent;
	if (iName == "Water")
		return BlockRenderKind::Water;
	if (iName == "Cutout")
		return BlockRenderKind::Cutout;
	return BlockRenderKind::Opaque;
}

auto packUnit(const float iValue) -> uint32_t {
	return static_cast<uint32_t>(std::lround(std::clamp(iValue, 0.f, 1.f) * 255.f));
}

void emitSurface(core::YamlEmitter& ioOut, const BlockSurface& iSurface) {
	if (iSurface == BlockSurface{})
		return;
	ioOut << core::yaml::Key << "surface" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "metallic" << core::yaml::Value << iSurface.metallic;
	ioOut << core::yaml::Key << "roughness" << core::yaml::Value << iSurface.roughness;
	ioOut << core::yaml::Key << "emissive" << core::yaml::Value << iSurface.emissive;
	ioOut << core::yaml::Key << "clearcoat" << core::yaml::Value << iSurface.clearcoat;
	ioOut << core::yaml::EndMap;
}

auto readSurface(const core::YamlNode& iNode) -> BlockSurface {
	BlockSurface surface;
	if (!iNode || !iNode.isMap())
		return surface;
	surface.metallic = iNode["metallic"] ? iNode["metallic"].as<float>() : surface.metallic;
	surface.roughness = iNode["roughness"] ? iNode["roughness"].as<float>() : surface.roughness;
	surface.emissive = iNode["emissive"] ? iNode["emissive"].as<float>() : surface.emissive;
	surface.clearcoat = iNode["clearcoat"] ? iNode["clearcoat"].as<float>() : surface.clearcoat;
	return surface;
}

// Per-orientation permutation: index by world face (XNeg,XPos,YNeg,YPos,ZNeg,ZPos), value is the local face shown there.
constexpr std::array<std::array<BlockFace, g_FaceCount>, g_OrientationCount> k_FacePermutation{{
		{BlockFace::XNeg, BlockFace::XPos, BlockFace::YNeg, BlockFace::YPos, BlockFace::ZNeg, BlockFace::ZPos},
		{BlockFace::ZNeg, BlockFace::ZPos, BlockFace::YNeg, BlockFace::YPos, BlockFace::XPos, BlockFace::XNeg},
		{BlockFace::XPos, BlockFace::XNeg, BlockFace::YNeg, BlockFace::YPos, BlockFace::ZPos, BlockFace::ZNeg},
		{BlockFace::ZPos, BlockFace::ZNeg, BlockFace::YNeg, BlockFace::YPos, BlockFace::XNeg, BlockFace::XPos},
		{BlockFace::YNeg, BlockFace::YPos, BlockFace::XPos, BlockFace::XNeg, BlockFace::ZNeg, BlockFace::ZPos},
		{BlockFace::XNeg, BlockFace::XPos, BlockFace::ZPos, BlockFace::ZNeg, BlockFace::YNeg, BlockFace::YPos},
}};
}// namespace

auto orientedFace(const BlockFace iWorldFace, const BlockOrientation iOrientation) noexcept -> BlockFace {
	const auto orient = static_cast<size_t>(iOrientation);
	if (orient >= g_OrientationCount)
		return iWorldFace;
	return k_FacePermutation[orient][static_cast<size_t>(iWorldFace)];
}

auto BlockSurface::operator==(const BlockSurface& iOther) const noexcept -> bool {
	constexpr std::equal_to<float> equal;
	return equal(metallic, iOther.metallic) && equal(roughness, iOther.roughness) && equal(emissive, iOther.emissive) &&
		   equal(clearcoat, iOther.clearcoat);
}

auto packSurface(const BlockSurface& iSurface) noexcept -> uint32_t {
	return packUnit(iSurface.metallic) | packUnit(iSurface.roughness) << 8u |
		   packUnit(std::log2(1.f + std::max(iSurface.emissive, 0.f)) / std::log2(1.f + g_MaxBlockLuminance)) << 16u |
		   packUnit(iSurface.clearcoat) << 24u;
}

BlockRegistry::BlockRegistry() {
	m_types.push_back(makeAir());
	m_packedSurfaces.push_back(packSurface(m_types.front().surface));
}

auto BlockRegistry::registerBlock(const BlockType& iType) -> BlockId {
	const auto id = static_cast<BlockId>(m_types.size());
	m_types.push_back(iType);
	m_packedSurfaces.push_back(packSurface(iType.surface));
	return id;
}

auto BlockRegistry::setBlock(const BlockId iId, const BlockType& iType) -> bool {
	if (iId == g_AirBlock || iId >= m_types.size()) {
		OWL_CORE_WARN("BlockRegistry: Cannot replace block {}, it is air or not registered.", iId)
		return false;
	}
	m_types[iId] = iType;
	m_packedSurfaces[iId] = packSurface(iType.surface);
	return true;
}

auto BlockRegistry::get(const BlockId iId) const -> const BlockType& {
	if (iId >= m_types.size())
		return m_types[g_AirBlock];
	return m_types[iId];
}

auto BlockRegistry::findByName(const std::string_view iName) const -> std::optional<BlockId> {
	for (size_t i = 0; i < m_types.size(); ++i) {
		if (m_types[i].name == iName)
			return static_cast<BlockId>(i);
	}
	return std::nullopt;
}

auto BlockRegistry::isOpaque(const BlockId iId) const -> bool {
	return iId < m_types.size() && m_types[iId].isOpaque();
}

auto BlockRegistry::isSolidPass(const BlockId iId) const -> bool {
	return iId < m_types.size() && m_types[iId].isSolidPass();
}

auto BlockRegistry::isCutout(const BlockId iId) const -> bool {
	return iId < m_types.size() && m_types[iId].renderKind == BlockRenderKind::Cutout;
}

auto BlockRegistry::isSolid(const BlockId iId) const -> bool {
	return iId != g_AirBlock && iId < m_types.size() && m_types[iId].solid;
}

auto BlockRegistry::isBreakable(const BlockId iId) const -> bool {
	return iId != g_AirBlock && iId < m_types.size() && m_types[iId].breakable;
}

auto BlockRegistry::serializeToString(const std::string_view iName) const -> std::string {
	core::YamlEmitter emitter;
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "BlockRegistry" << core::yaml::Value << std::string{iName};
	emitter << core::yaml::Key << "Version" << core::yaml::Value << 1;
	emitter << core::yaml::Key << "Blocks" << core::yaml::Value << core::yaml::BeginSeq;
	for (size_t id = 1; id < m_types.size(); ++id) {
		const auto& type = m_types[id];
		emitter << core::yaml::BeginMap;
		emitter << core::yaml::Key << "id" << core::yaml::Value << id;
		emitter << core::yaml::Key << "name" << core::yaml::Value << type.name;
		emitter << core::yaml::Key << "render" << core::yaml::Value << renderKindToString(type.renderKind);
		emitter << core::yaml::Key << "solid" << core::yaml::Value << type.solid;
		if (!type.breakable)
			emitter << core::yaml::Key << "breakable" << core::yaml::Value << false;
		emitter << core::yaml::Key << "faces" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto face: type.faceTextures) emitter << face;
		emitter << core::yaml::EndSeq;
		emitSurface(emitter, type.surface);
		emitter << core::yaml::EndMap;
	}
	emitter << core::yaml::EndSeq;
	emitter << core::yaml::EndMap;
	return std::string{emitter.str()};
}

auto BlockRegistry::deserializeFromString(const std::string_view iYaml) -> bool {
	uniq<core::YamlDocument> rootDocument;
	try {
		rootDocument = mkUniq<core::YamlDocument>(std::string{iYaml});
	} catch (const core::YamlError& e) {
		OWL_CORE_ERROR("BlockRegistry: Failed to parse YAML: {}.", e.what())
		return false;
	}
	const auto root = rootDocument->getRoot();
	if (!root || !root.isMap() || !root["BlockRegistry"])
		return false;
	std::vector<BlockType> parsed;
	parsed.push_back(makeAir());
	if (const auto blocks = root["Blocks"]; blocks && blocks.isSequence()) {
		for (const auto node: blocks) {
			const auto id = node["id"] ? node["id"].as<size_t>() : parsed.size();
			if (id >= parsed.size())
				parsed.resize(id + 1, makeAir());
			BlockType type;
			if (node["name"])
				type.name = node["name"].as<std::string>();
			type.renderKind =
					node["render"] ? renderKindFromString(node["render"].as<std::string>()) : BlockRenderKind::Opaque;
			type.solid = node["solid"] ? node["solid"].as<bool>() : true;
			type.breakable = node["breakable"] ? node["breakable"].as<bool>() : true;
			if (const auto faces = node["faces"]; faces && faces.isSequence()) {
				for (size_t f = 0; f < g_FaceCount && f < faces.size(); ++f)
					type.faceTextures[f] = faces[f].as<uint16_t>();
			}
			type.surface = readSurface(node["surface"]);
			parsed[id] = std::move(type);
		}
	}
	m_types = std::move(parsed);
	m_packedSurfaces.clear();
	for (const auto& type: m_types) m_packedSurfaces.push_back(packSurface(type.surface));
	return true;
}

}// namespace owl::data::voxel
