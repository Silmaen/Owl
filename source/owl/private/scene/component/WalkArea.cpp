/**
 * @file WalkArea.cpp
 * @author Silmaen
 * @date 31/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/WalkArea.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace owl::scene::component {

namespace {

void emitRing(core::YamlEmitter& ioOut, const std::vector<math::vec2>& iRing) {
	ioOut << core::yaml::Flow << core::yaml::BeginSeq;
	for (const auto& point: iRing) ioOut << point;
	ioOut << core::yaml::EndSeq;
}

auto readRing(const core::YamlNode& iNode) -> std::vector<math::vec2> {
	std::vector<math::vec2> ring;
	if (!iNode.isSequence())
		return ring;
	for (const auto point: iNode) ring.push_back(point.as<math::vec2>());
	return ring;
}

}// namespace

void WalkArea::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// WalkArea
	out << core::yaml::Key << "polygons" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& polygon: polygons) {
		out << core::yaml::BeginMap;
		out << core::yaml::Key << "outline" << core::yaml::Value;
		emitRing(out, polygon.outline);
		out << core::yaml::Key << "holes" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& hole: polygon.holes) emitRing(out, hole);
		out << core::yaml::EndSeq;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::Key << "depthScale" << core::yaml::Value << depthScale;
	out << core::yaml::Key << "nearY" << core::yaml::Value << nearY;
	out << core::yaml::Key << "nearScale" << core::yaml::Value << nearScale;
	out << core::yaml::Key << "farY" << core::yaml::Value << farY;
	out << core::yaml::Key << "farScale" << core::yaml::Value << farScale;
	out << core::yaml::Key << "depthSort" << core::yaml::Value << depthSort;
	out << core::yaml::Key << "depthPerUnit" << core::yaml::Value << depthPerUnit;
	out << core::yaml::EndMap;// WalkArea
}

void WalkArea::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	polygons.clear();
	if (const auto list = node["polygons"]; list.isSequence()) {
		for (const auto item: list) {
			nav::WalkPolygon polygon;
			polygon.outline = readRing(item["outline"]);
			if (const auto holes = item["holes"]; holes.isSequence()) {
				for (const auto hole: holes) polygon.holes.push_back(readRing(hole));
			}
			polygons.push_back(std::move(polygon));
		}
	}
	depthScale = node["depthScale"].as<bool>(depthScale);
	nearY = node["nearY"].as<float>(nearY);
	nearScale = node["nearScale"].as<float>(nearScale);
	farY = node["farY"].as<float>(farY);
	farScale = node["farScale"].as<float>(farScale);
	depthSort = node["depthSort"].as<bool>(depthSort);
	depthPerUnit = node["depthPerUnit"].as<float>(depthPerUnit);
	m_meshBuilt = false;
}

auto WalkArea::getMesh() const -> const nav::WalkMesh& {
	if (!m_meshBuilt || m_meshSource != polygons) {
		m_mesh.build(polygons);
		m_meshSource = polygons;
		m_meshBuilt = true;
	}
	return m_mesh;
}

auto WalkArea::getScaleAt(const float iY) const -> float {
	if (!depthScale)
		return 1.f;
	const float span = farY - nearY;
	if (std::abs(span) <= 1e-6f)
		return std::max(0.01f, nearScale);
	const float share = (iY - nearY) / span;
	return std::max(0.01f, nearScale + (farScale - nearScale) * share);
}

auto WalkArea::getDepthAt(const float iY) const -> float { return depthSort ? (nearY - iY) * depthPerUnit : 0.f; }

auto WalkArea::getRing(const size_t iPolygon, const size_t iRing) -> std::vector<math::vec2>* {
	if (iPolygon >= polygons.size())
		return nullptr;
	auto& polygon = polygons[iPolygon];
	if (iRing == 0)
		return &polygon.outline;
	return iRing - 1 < polygon.holes.size() ? &polygon.holes[iRing - 1] : nullptr;
}

auto WalkArea::getRing(const size_t iPolygon, const size_t iRing) const -> const std::vector<math::vec2>* {
	if (iPolygon >= polygons.size())
		return nullptr;
	const auto& polygon = polygons[iPolygon];
	if (iRing == 0)
		return &polygon.outline;
	return iRing - 1 < polygon.holes.size() ? &polygon.holes[iRing - 1] : nullptr;
}

void WalkAgent::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// WalkAgent
	out << core::yaml::Key << "area" << core::yaml::Value << static_cast<uint64_t>(area);
	out << core::yaml::Key << "speed" << core::yaml::Value << speed;
	out << core::yaml::Key << "scaleSpeed" << core::yaml::Value << scaleSpeed;
	out << core::yaml::Key << "facing" << core::yaml::Value << std::string(magic_enum::enum_name(facing));
	out << core::yaml::Key << "speedParameter" << core::yaml::Value << speedParameter;
	out << core::yaml::EndMap;// WalkAgent
}

void WalkAgent::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["area"])
		area = core::UUID{node["area"].as<uint64_t>()};
	speed = node["speed"].as<float>(speed);
	scaleSpeed = node["scaleSpeed"].as<bool>(scaleSpeed);
	if (node["facing"]) {
		if (const auto parsed = magic_enum::enum_cast<Facing>(node["facing"].as<std::string>()); parsed.has_value())
			facing = parsed.value();
	}
	speedParameter = node["speedParameter"].as<std::string>(speedParameter);
	stop();
	m_started = false;
}

void WalkBehind::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// WalkBehind
	out << core::yaml::Key << "area" << core::yaml::Value << static_cast<uint64_t>(area);
	out << core::yaml::Key << "baseline" << core::yaml::Value << baseline;
	out << core::yaml::EndMap;// WalkBehind
}

void WalkBehind::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["area"])
		area = core::UUID{node["area"].as<uint64_t>()};
	baseline = node["baseline"].as<float>(baseline);
}

}// namespace owl::scene::component
