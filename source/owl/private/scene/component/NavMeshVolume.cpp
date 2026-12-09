/**
 * @file NavMeshVolume.cpp
 * @author Silmaen
 * @date 08/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/NavMeshVolume.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace owl::scene::component {

namespace {

void emitSettings(core::YamlEmitter& ioOut, const nav::NavMeshSettings& iSettings) {
	ioOut << core::yaml::Key << "settings" << core::yaml::Value << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "cellSize" << core::yaml::Value << iSettings.cellSize;
	ioOut << core::yaml::Key << "cellHeight" << core::yaml::Value << iSettings.cellHeight;
	ioOut << core::yaml::Key << "agentHeight" << core::yaml::Value << iSettings.agentHeight;
	ioOut << core::yaml::Key << "agentRadius" << core::yaml::Value << iSettings.agentRadius;
	ioOut << core::yaml::Key << "maxClimb" << core::yaml::Value << iSettings.maxClimb;
	ioOut << core::yaml::Key << "maxSlope" << core::yaml::Value << iSettings.maxSlope;
	ioOut << core::yaml::Key << "minRegionArea" << core::yaml::Value << iSettings.minRegionArea;
	ioOut << core::yaml::Key << "maxEdgeError" << core::yaml::Value << iSettings.maxEdgeError;
	ioOut << core::yaml::EndMap;
}

auto readSettings(const core::YamlNode& iNode) -> nav::NavMeshSettings {
	nav::NavMeshSettings settings;
	if (!iNode.isMap())
		return settings;
	settings.cellSize = iNode["cellSize"].as<float>(settings.cellSize);
	settings.cellHeight = iNode["cellHeight"].as<float>(settings.cellHeight);
	settings.agentHeight = iNode["agentHeight"].as<float>(settings.agentHeight);
	settings.agentRadius = iNode["agentRadius"].as<float>(settings.agentRadius);
	settings.maxClimb = iNode["maxClimb"].as<float>(settings.maxClimb);
	settings.maxSlope = iNode["maxSlope"].as<float>(settings.maxSlope);
	settings.minRegionArea = iNode["minRegionArea"].as<float>(settings.minRegionArea);
	settings.maxEdgeError = iNode["maxEdgeError"].as<float>(settings.maxEdgeError);
	return settings;
}

}// namespace

void NavMeshVolume::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// NavMeshVolume
	out << core::yaml::Key << "size" << core::yaml::Value << size;
	emitSettings(out, settings);
	out << core::yaml::Key << "sources" << core::yaml::Value << std::string(magic_enum::enum_name(sources));
	// Flat lists keep a baked mesh of thousands of triangles on a few lines.
	out << core::yaml::Key << "vertices" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
	for (const auto& vertex: vertices) out << vertex.x() << vertex.y() << vertex.z();
	out << core::yaml::EndSeq;
	out << core::yaml::Key << "indices" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
	for (const auto index: indices) out << index;
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;// NavMeshVolume
}

void NavMeshVolume::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["size"])
		size = node["size"].as<math::vec3>();
	settings = readSettings(node["settings"]);
	if (node["sources"]) {
		if (const auto parsed = magic_enum::enum_cast<Sources>(node["sources"].as<std::string>()); parsed.has_value())
			sources = parsed.value();
	}
	vertices.clear();
	if (const auto list = node["vertices"]; list.isSequence()) {
		std::vector<float> values;
		for (const auto value: list) values.push_back(value.as<float>());
		for (size_t index = 0; index + 2 < values.size(); index += 3)
			vertices.emplace_back(values[index], values[index + 1], values[index + 2]);
	}
	indices.clear();
	if (const auto list = node["indices"]; list.isSequence()) {
		for (const auto value: list) indices.push_back(value.as<uint32_t>());
	}
	m_meshBuilt = false;
}

auto NavMeshVolume::getMesh() const -> const nav::NavMesh& {
	if (!m_meshBuilt || m_meshVertices != vertices || m_meshIndices != indices) {
		m_mesh.setTriangles(vertices, indices);
		m_meshVertices = vertices;
		m_meshIndices = indices;
		m_meshBuilt = true;
		if (!m_links.empty())
			m_mesh.setLinks(m_links);
	}
	return m_mesh;
}

void NavMeshVolume::setLinks(const std::vector<nav::NavMeshLink>& iLinks) const {
	std::ignore = getMesh();
	if (iLinks == m_links)
		return;
	m_links = iLinks;
	m_mesh.setLinks(m_links);
}

void NavAgent::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// NavAgent
	out << core::yaml::Key << "volume" << core::yaml::Value << static_cast<uint64_t>(volume);
	out << core::yaml::Key << "speed" << core::yaml::Value << speed;
	out << core::yaml::Key << "acceleration" << core::yaml::Value << acceleration;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "stoppingDistance" << core::yaml::Value << stoppingDistance;
	out << core::yaml::Key << "avoidance" << core::yaml::Value << avoidance;
	out << core::yaml::Key << "turn" << core::yaml::Value << turn;
	out << core::yaml::Key << "speedParameter" << core::yaml::Value << speedParameter;
	out << core::yaml::EndMap;// NavAgent
}

void NavAgent::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["volume"])
		volume = core::UUID{node["volume"].as<uint64_t>()};
	speed = node["speed"].as<float>(speed);
	acceleration = node["acceleration"].as<float>(acceleration);
	radius = node["radius"].as<float>(radius);
	stoppingDistance = node["stoppingDistance"].as<float>(stoppingDistance);
	avoidance = node["avoidance"].as<bool>(avoidance);
	turn = node["turn"].as<bool>(turn);
	speedParameter = node["speedParameter"].as<std::string>(speedParameter);
	stop();
	m_velocity = {};
	m_triangle = -1;
}

void NavObstacle::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// NavObstacle
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	out << core::yaml::EndMap;// NavObstacle
}

void NavObstacle::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	radius = node["radius"].as<float>(radius);
	height = node["height"].as<float>(height);
	m_started = false;
	m_velocity = {};
}

void NavLink::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// NavLink
	out << core::yaml::Key << "end" << core::yaml::Value << end;
	out << core::yaml::Key << "bidirectional" << core::yaml::Value << bidirectional;
	out << core::yaml::Key << "costScale" << core::yaml::Value << costScale;
	out << core::yaml::EndMap;// NavLink
}

void NavLink::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["end"])
		end = node["end"].as<math::vec3>();
	bidirectional = node["bidirectional"].as<bool>(bidirectional);
	costScale = node["costScale"].as<float>(costScale);
}

}// namespace owl::scene::component
