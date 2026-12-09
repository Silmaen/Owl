/**
 * @file Animator.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "core/YamlNode.h"
#include "scene/component/Animator.h"

#include <magic_enum/magic_enum.hpp>

#include <string>
#include <utility>

namespace owl::scene::component {

namespace {

template<typename Enum>
auto readEnum(const core::YamlNode& iNode, const Enum iDefault) -> Enum {
	if (!iNode.isScalar())
		return iDefault;
	return magic_enum::enum_cast<Enum>(iNode.as<std::string>(std::string{})).value_or(iDefault);
}

void emitMachine(core::YamlEmitter& ioOut, const data::animation::StateMachine& iMachine) {
	ioOut << core::yaml::Key << "entry" << core::yaml::Value << iMachine.entryState;
	ioOut << core::yaml::Key << "parameters" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& parameter: iMachine.parameters) {
		ioOut << core::yaml::Flow << core::yaml::BeginMap << core::yaml::Key << "name" << core::yaml::Value
			  << parameter.name;
		ioOut << core::yaml::Key << "type" << core::yaml::Value << std::string{magic_enum::enum_name(parameter.type)};
		ioOut << core::yaml::Key << "value" << core::yaml::Value << parameter.value << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "states" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& state: iMachine.states) {
		ioOut << core::yaml::Flow << core::yaml::BeginMap << core::yaml::Key << "name" << core::yaml::Value
			  << state.name;
		ioOut << core::yaml::Key << "clip" << core::yaml::Value << state.clip;
		ioOut << core::yaml::Key << "speed" << core::yaml::Value << state.speed;
		ioOut << core::yaml::Key << "loop" << core::yaml::Value << state.loop << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "transitions" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& transition: iMachine.transitions) {
		ioOut << core::yaml::BeginMap << core::yaml::Key << "from" << core::yaml::Value << transition.from;
		ioOut << core::yaml::Key << "to" << core::yaml::Value << transition.to;
		ioOut << core::yaml::Key << "duration" << core::yaml::Value << transition.duration;
		ioOut << core::yaml::Key << "exitTime" << core::yaml::Value << transition.exitTime;
		ioOut << core::yaml::Key << "conditions" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& condition: transition.conditions) {
			ioOut << core::yaml::Flow << core::yaml::BeginMap << core::yaml::Key << "parameter" << core::yaml::Value
				  << condition.parameter;
			ioOut << core::yaml::Key << "op" << core::yaml::Value << std::string{magic_enum::enum_name(condition.op)};
			ioOut << core::yaml::Key << "threshold" << core::yaml::Value << condition.threshold << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

auto readTransition(const core::YamlNode& iNode) -> data::animation::StateTransition {
	data::animation::StateTransition transition;
	transition.from = iNode["from"].as<std::string>(std::string{});
	transition.to = iNode["to"].as<std::string>(std::string{});
	transition.duration = iNode["duration"].as<float>(transition.duration);
	transition.exitTime = iNode["exitTime"].as<float>(transition.exitTime);
	if (const auto conditions = iNode["conditions"]; conditions.isSequence()) {
		for (const auto item: conditions) {
			data::animation::TransitionCondition condition;
			condition.parameter = item["parameter"].as<std::string>(std::string{});
			condition.op = readEnum(item["op"], data::animation::ConditionOp::Greater);
			condition.threshold = item["threshold"].as<float>(0.f);
			transition.conditions.push_back(std::move(condition));
		}
	}
	return transition;
}

auto readMachine(const core::YamlNode& iNode) -> data::animation::StateMachine {
	data::animation::StateMachine machine;
	machine.entryState = iNode["entry"].as<std::string>(std::string{});
	if (const auto parameters = iNode["parameters"]; parameters.isSequence()) {
		for (const auto item: parameters) {
			data::animation::StateParameter parameter;
			parameter.name = item["name"].as<std::string>(std::string{});
			parameter.type = readEnum(item["type"], data::animation::ParameterType::Float);
			parameter.value = item["value"].as<float>(0.f);
			machine.parameters.push_back(std::move(parameter));
		}
	}
	if (const auto states = iNode["states"]; states.isSequence()) {
		for (const auto item: states) {
			data::animation::AnimationState state;
			state.name = item["name"].as<std::string>(std::string{});
			state.clip = item["clip"].as<std::string>(std::string{});
			state.speed = item["speed"].as<float>(1.f);
			state.loop = item["loop"].as<bool>(true);
			machine.states.push_back(std::move(state));
		}
	}
	if (const auto transitions = iNode["transitions"]; transitions.isSequence()) {
		for (const auto item: transitions) machine.transitions.push_back(readTransition(item));
	}
	return machine;
}

}// namespace

void Animator::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Animator
	out << core::yaml::Key << "playing" << core::yaml::Value << playing;
	out << core::yaml::Key << "speed" << core::yaml::Value << speed;
	if (preview)
		out << core::yaml::Key << "preview" << core::yaml::Value << preview;
	emitMachine(out, machine);
	out << core::yaml::EndMap;// Animator
}

void Animator::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	playing = node["playing"].as<bool>(playing);
	speed = node["speed"].as<float>(speed);
	preview = node["preview"].as<bool>(false);
	machine = readMachine(node);
	invalidate();
}

void Animator::invalidate() {
	player.invalidate();
	pose.clear();
	boneMatrices.clear();
	skinMatrices.clear();
	source = nullptr;
}

}// namespace owl::scene::component
