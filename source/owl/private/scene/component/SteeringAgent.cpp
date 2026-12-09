/**
 * @file SteeringAgent.cpp
 * @author Silmaen
 * @date 10/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/SteeringAgent.h"

#include <magic_enum/magic_enum.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace owl::scene::component {

namespace {

void emitWeights(core::YamlEmitter& ioOut, const SteeringWeights& iWeights) {
	ioOut << core::yaml::Key << "weights" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginMap;
	const auto emit = [&ioOut](const char* iKey, const float iValue) -> void {
		ioOut << core::yaml::Key << iKey << core::yaml::Value << iValue;
	};
	emit("seek", iWeights.seek);
	emit("flee", iWeights.flee);
	emit("arrive", iWeights.arrive);
	emit("pursue", iWeights.pursue);
	emit("evade", iWeights.evade);
	emit("wander", iWeights.wander);
	emit("separation", iWeights.separation);
	emit("alignment", iWeights.alignment);
	emit("cohesion", iWeights.cohesion);
	emit("avoidance", iWeights.avoidance);
	emit("formation", iWeights.formation);
	ioOut << core::yaml::EndMap;
}

auto readWeights(const core::YamlNode& iNode) -> SteeringWeights {
	SteeringWeights weights;
	if (!iNode.isMap())
		return weights;
	weights.seek = iNode["seek"].as<float>(weights.seek);
	weights.flee = iNode["flee"].as<float>(weights.flee);
	weights.arrive = iNode["arrive"].as<float>(weights.arrive);
	weights.pursue = iNode["pursue"].as<float>(weights.pursue);
	weights.evade = iNode["evade"].as<float>(weights.evade);
	weights.wander = iNode["wander"].as<float>(weights.wander);
	weights.separation = iNode["separation"].as<float>(weights.separation);
	weights.alignment = iNode["alignment"].as<float>(weights.alignment);
	weights.cohesion = iNode["cohesion"].as<float>(weights.cohesion);
	weights.avoidance = iNode["avoidance"].as<float>(weights.avoidance);
	weights.formation = iNode["formation"].as<float>(weights.formation);
	return weights;
}

}// namespace

auto SteeringWeights::find(const std::string_view iName) -> float* {
	const std::array<std::pair<std::string_view, float*>, 11> weights{{{"seek", &seek},
																	   {"flee", &flee},
																	   {"arrive", &arrive},
																	   {"pursue", &pursue},
																	   {"evade", &evade},
																	   {"wander", &wander},
																	   {"separation", &separation},
																	   {"alignment", &alignment},
																	   {"cohesion", &cohesion},
																	   {"avoidance", &avoidance},
																	   {"formation", &formation}}};
	for (const auto& [name, weight]: weights)
		if (name == iName)
			return weight;
	return nullptr;
}

void SteeringAgent::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// SteeringAgent
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "plane" << core::yaml::Value << std::string(magic_enum::enum_name(plane));
	out << core::yaml::Key << "maxSpeed" << core::yaml::Value << maxSpeed;
	out << core::yaml::Key << "maxAcceleration" << core::yaml::Value << maxAcceleration;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "turn" << core::yaml::Value << turn;
	out << core::yaml::Key << "target" << core::yaml::Value << static_cast<uint64_t>(target);
	out << core::yaml::Key << "targetPoint" << core::yaml::Value << targetPoint;
	emitWeights(out, weights);
	out << core::yaml::Key << "slowRadius" << core::yaml::Value << slowRadius;
	out << core::yaml::Key << "panicDistance" << core::yaml::Value << panicDistance;
	out << core::yaml::Key << "prediction" << core::yaml::Value << prediction;
	out << core::yaml::Key << "wander" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginMap;
	out << core::yaml::Key << "radius" << core::yaml::Value << wanderSettings.radius;
	out << core::yaml::Key << "distance" << core::yaml::Value << wanderSettings.distance;
	out << core::yaml::Key << "jitter" << core::yaml::Value << wanderSettings.jitter;
	out << core::yaml::EndMap;
	out << core::yaml::Key << "flock" << core::yaml::Value << flock;
	out << core::yaml::Key << "neighbourRadius" << core::yaml::Value << neighbourRadius;
	out << core::yaml::Key << "separationDistance" << core::yaml::Value << separationDistance;
	out << core::yaml::Key << "lookAhead" << core::yaml::Value << lookAhead;
	out << core::yaml::Key << "leader" << core::yaml::Value << static_cast<uint64_t>(leader);
	out << core::yaml::Key << "slot" << core::yaml::Value << slot;
	out << core::yaml::EndMap;// SteeringAgent
}

void SteeringAgent::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	if (node["plane"]) {
		if (const auto parsed = magic_enum::enum_cast<ai::SteeringPlane>(node["plane"].as<std::string>());
			parsed.has_value())
			plane = parsed.value();
	}
	maxSpeed = node["maxSpeed"].as<float>(maxSpeed);
	maxAcceleration = node["maxAcceleration"].as<float>(maxAcceleration);
	radius = node["radius"].as<float>(radius);
	turn = node["turn"].as<bool>(turn);
	if (node["target"])
		target = core::UUID{node["target"].as<uint64_t>()};
	if (node["targetPoint"])
		targetPoint = node["targetPoint"].as<math::vec3>();
	weights = readWeights(node["weights"]);
	slowRadius = node["slowRadius"].as<float>(slowRadius);
	panicDistance = node["panicDistance"].as<float>(panicDistance);
	prediction = node["prediction"].as<float>(prediction);
	if (const auto wanderNode = node["wander"]; wanderNode.isMap()) {
		wanderSettings.radius = wanderNode["radius"].as<float>(wanderSettings.radius);
		wanderSettings.distance = wanderNode["distance"].as<float>(wanderSettings.distance);
		wanderSettings.jitter = wanderNode["jitter"].as<float>(wanderSettings.jitter);
	}
	flock = node["flock"].as<std::string>(flock);
	neighbourRadius = node["neighbourRadius"].as<float>(neighbourRadius);
	separationDistance = node["separationDistance"].as<float>(separationDistance);
	lookAhead = node["lookAhead"].as<float>(lookAhead);
	if (node["leader"])
		leader = core::UUID{node["leader"].as<uint64_t>()};
	if (node["slot"])
		slot = node["slot"].as<math::vec3>();
	m_velocity = {0.f, 0.f, 0.f};
	m_wander = {};
	m_targetTracked = core::UUID{0};
}

}// namespace owl::scene::component
