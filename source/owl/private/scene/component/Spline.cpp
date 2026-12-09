/**
 * @file Spline.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Spline.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace owl::scene::component {

namespace {

void readPoints(const core::YamlNode& iList, std::vector<math::SplinePoint>& oPoints) {
	oPoints.clear();
	if (!iList.isSequence())
		return;
	for (const auto item: iList) {
		math::SplinePoint point;
		if (item.isSequence()) {
			point.position = item.as<math::vec3>();
		} else {
			if (item["position"])
				point.position = item["position"].as<math::vec3>();
			if (item["tangentIn"])
				point.tangentIn = item["tangentIn"].as<math::vec3>();
			if (item["tangentOut"])
				point.tangentOut = item["tangentOut"].as<math::vec3>();
		}
		oPoints.push_back(point);
	}
}

void readLanes(const core::YamlNode& iList, std::vector<Spline::Lane>& oLanes) {
	oLanes.clear();
	if (!iList.isSequence())
		return;
	for (const auto item: iList)
		oLanes.push_back({.name = item["name"].as<std::string>(std::string{}),
						  .offset = item["offset"].as<float>(0.f),
						  .height = item["height"].as<float>(0.f)});
}

void readStops(const core::YamlNode& iList, std::vector<SplineFollower::Stop>& oStops) {
	oStops.clear();
	if (!iList.isSequence())
		return;
	for (const auto item: iList)
		oStops.push_back({.point = item["point"].as<uint32_t>(0), .seconds = item["seconds"].as<float>(1.f)});
}

}// namespace

void Spline::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Spline
	out << core::yaml::Key << "interpolation" << core::yaml::Value
		<< std::string(magic_enum::enum_name(curve.getInterpolation()));
	out << core::yaml::Key << "closed" << core::yaml::Value << curve.isClosed();
	out << core::yaml::Key << "resolution" << core::yaml::Value << curve.getResolution();
	out << core::yaml::Key << "up" << core::yaml::Value << up;
	const bool bezier = curve.getInterpolation() == math::SplineInterpolation::Bezier;
	out << core::yaml::Key << "points" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& point: curve.getPoints()) {
		if (!bezier) {
			out << point.position;
			continue;
		}
		out << core::yaml::Flow << core::yaml::BeginMap;
		out << core::yaml::Key << "position" << core::yaml::Value << point.position;
		out << core::yaml::Key << "tangentIn" << core::yaml::Value << point.tangentIn;
		out << core::yaml::Key << "tangentOut" << core::yaml::Value << point.tangentOut;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::Key << "lanes" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& lane: lanes) {
		out << core::yaml::Flow << core::yaml::BeginMap;
		out << core::yaml::Key << "name" << core::yaml::Value << lane.name;
		out << core::yaml::Key << "offset" << core::yaml::Value << lane.offset;
		out << core::yaml::Key << "height" << core::yaml::Value << lane.height;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;// Spline
}

void Spline::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["interpolation"]) {
		if (const auto parsed =
					magic_enum::enum_cast<math::SplineInterpolation>(node["interpolation"].as<std::string>());
			parsed.has_value())
			curve.setInterpolation(parsed.value());
	}
	if (node["closed"])
		curve.setClosed(node["closed"].as<bool>());
	if (node["resolution"])
		curve.setResolution(node["resolution"].as<uint32_t>());
	if (node["up"])
		up = node["up"].as<math::vec3>();
	std::vector<math::SplinePoint> points;
	readPoints(node["points"], points);
	curve.setPoints(std::move(points));
	readLanes(node["lanes"], lanes);
}

auto Spline::findLane(const std::string_view iName) const -> const Lane* {
	const auto found = std::ranges::find(lanes, iName, &Lane::name);
	return found == lanes.end() ? nullptr : &*found;
}

auto Spline::getLateral(const math::vec3& iTangent) const -> math::vec3 {
	const math::vec3 lateral = iTangent ^ up;
	const float length = lateral.norm();
	return length > std::numeric_limits<float>::epsilon() ? lateral * (1.f / length) : math::vec3{0.f, 0.f, 0.f};
}

auto Spline::sample(const float iDistance, const std::string_view iLane, const float iOffset) const
		-> math::SplineSample {
	auto result = curve.sampleAtDistance(iDistance);
	float offset = iOffset;
	float height = 0.f;
	if (const auto* lane = iLane.empty() ? nullptr : findLane(iLane); lane != nullptr) {
		offset += lane->offset;
		height = lane->height;
	}
	const float upLength = up.norm();
	const math::vec3 upUnit = upLength > 0.f ? up * (1.f / upLength) : math::vec3{0.f, 0.f, 0.f};
	result.position = result.position + getLateral(result.tangent) * offset + upUnit * height;
	return result;
}

void SplineFollower::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// SplineFollower
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "spline" << core::yaml::Value << static_cast<uint64_t>(spline);
	out << core::yaml::Key << "lane" << core::yaml::Value << lane;
	out << core::yaml::Key << "offset" << core::yaml::Value << offset;
	out << core::yaml::Key << "speed" << core::yaml::Value << speed;
	out << core::yaml::Key << "startDistance" << core::yaml::Value << startDistance;
	out << core::yaml::Key << "mode" << core::yaml::Value << std::string(magic_enum::enum_name(mode));
	out << core::yaml::Key << "orient" << core::yaml::Value << orient;
	if (!stops.empty()) {
		out << core::yaml::Key << "stops" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& [point, seconds]: stops)
			out << core::yaml::Flow << core::yaml::BeginMap << core::yaml::Key << "point" << core::yaml::Value << point
				<< core::yaml::Key << "seconds" << core::yaml::Value << seconds << core::yaml::EndMap;
		out << core::yaml::EndSeq;
	}
	out << core::yaml::EndMap;// SplineFollower
}

void SplineFollower::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["spline"])
		spline = core::UUID{node["spline"].as<uint64_t>()};
	if (node["lane"])
		lane = node["lane"].as<std::string>();
	if (node["offset"])
		offset = node["offset"].as<float>();
	if (node["speed"])
		speed = node["speed"].as<float>();
	if (node["startDistance"])
		startDistance = node["startDistance"].as<float>();
	if (node["mode"]) {
		if (const auto parsed = magic_enum::enum_cast<Mode>(node["mode"].as<std::string>()); parsed.has_value())
			mode = parsed.value();
	}
	if (node["orient"])
		orient = node["orient"].as<bool>();
	readStops(node["stops"], stops);
	m_started = false;
	m_wait = 0.f;
}

}// namespace owl::scene::component
