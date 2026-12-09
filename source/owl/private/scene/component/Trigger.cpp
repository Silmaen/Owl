/**
 * @file Trigger.cpp
 * @author Silmaen
 * @date 1/28/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "scene/component/Trigger.h"

namespace owl::scene::component {

void Trigger::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;
	iOut.getImpl()->emitter << core::yaml::Key << "Type" << core::yaml::Value
							<< std::string(magic_enum::enum_name(trigger.type));
	if (trigger.type == SceneTrigger::TriggerType::Teleport || trigger.type == SceneTrigger::TriggerType::Victory ||
		trigger.type == SceneTrigger::TriggerType::Death) {
		if (!trigger.levelName.empty())
			iOut.getImpl()->emitter << core::yaml::Key << "LevelName" << core::yaml::Value
									<< data::assets::toAssetReference(trigger.levelName);
		if (!trigger.targetName.empty())
			iOut.getImpl()->emitter << core::yaml::Key << "TargetName" << core::yaml::Value << trigger.targetName;
	}
	if (trigger.type == SceneTrigger::TriggerType::Timer) {
		iOut.getImpl()->emitter << core::yaml::Key << "TimerDuration" << core::yaml::Value << trigger.timerDuration;
		iOut.getImpl()->emitter << core::yaml::Key << "TimerRepeating" << core::yaml::Value << trigger.timerRepeating;
	}
	if (trigger.type == SceneTrigger::TriggerType::Interaction) {
		iOut.getImpl()->emitter << core::yaml::Key << "InteractionRange" << core::yaml::Value
								<< trigger.interactionRange;
	}
	if (!trigger.callbackName.empty()) {
		iOut.getImpl()->emitter << core::yaml::Key << "CallbackName" << core::yaml::Value << trigger.callbackName;
	}
	iOut.getImpl()->emitter << core::yaml::EndMap;
}

void Trigger::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["Type"]) {
		const auto triggerType =
				magic_enum::enum_cast<SceneTrigger::TriggerType>(iNode.getImpl()->node["Type"].as<std::string>());
		if (triggerType.has_value())
			trigger.type = triggerType.value();
	}
	if (iNode.getImpl()->node["LevelName"])
		trigger.levelName = data::assets::toAssetPath(iNode.getImpl()->node["LevelName"].as<std::string>());
	if (iNode.getImpl()->node["TargetName"])
		trigger.targetName = iNode.getImpl()->node["TargetName"].as<std::string>();
	if (iNode.getImpl()->node["TimerDuration"])
		trigger.timerDuration = iNode.getImpl()->node["TimerDuration"].as<float>();
	if (iNode.getImpl()->node["TimerRepeating"])
		trigger.timerRepeating = iNode.getImpl()->node["TimerRepeating"].as<bool>();
	if (iNode.getImpl()->node["InteractionRange"])
		trigger.interactionRange = iNode.getImpl()->node["InteractionRange"].as<float>();
	if (iNode.getImpl()->node["CallbackName"])
		trigger.callbackName = iNode.getImpl()->node["CallbackName"].as<std::string>();
}

}// namespace owl::scene::component
