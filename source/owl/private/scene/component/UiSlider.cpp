/**
 * @file UiSlider.cpp
 * @author Silmaen
 * @date 10/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/UiSlider.h"

namespace owl::scene::component {

void UiSlider::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;
	iOut.getImpl()->emitter << core::yaml::Key << "value" << core::yaml::Value << value;
	iOut.getImpl()->emitter << core::yaml::Key << "minValue" << core::yaml::Value << minValue;
	iOut.getImpl()->emitter << core::yaml::Key << "maxValue" << core::yaml::Value << maxValue;
	iOut.getImpl()->emitter << core::yaml::Key << "trackColor" << core::yaml::Value << trackColor;
	iOut.getImpl()->emitter << core::yaml::Key << "fillColor" << core::yaml::Value << fillColor;
	iOut.getImpl()->emitter << core::yaml::Key << "handleColor" << core::yaml::Value << handleColor;
	iOut.getImpl()->emitter << core::yaml::Key << "step" << core::yaml::Value << step;
	iOut.getImpl()->emitter << core::yaml::Key << "onValueChangedCallback" << core::yaml::Value
							<< onValueChangedCallback;
	iOut.getImpl()->emitter << core::yaml::Key << "clickSound" << core::yaml::Value << clickSound;
	utils::emitBox(iOut.getImpl()->emitter, box);
	utils::emitStyleRef(iOut.getImpl()->emitter, style);
	iOut.getImpl()->emitter << core::yaml::EndMap;
}

void UiSlider::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["value"])
		value = iNode.getImpl()->node["value"].as<float>();
	if (iNode.getImpl()->node["minValue"])
		minValue = iNode.getImpl()->node["minValue"].as<float>();
	if (iNode.getImpl()->node["maxValue"])
		maxValue = iNode.getImpl()->node["maxValue"].as<float>();
	if (iNode.getImpl()->node["trackColor"])
		trackColor = iNode.getImpl()->node["trackColor"].as<math::vec4>();
	if (iNode.getImpl()->node["fillColor"])
		fillColor = iNode.getImpl()->node["fillColor"].as<math::vec4>();
	if (iNode.getImpl()->node["handleColor"])
		handleColor = iNode.getImpl()->node["handleColor"].as<math::vec4>();
	if (iNode.getImpl()->node["step"])
		step = iNode.getImpl()->node["step"].as<float>();
	if (iNode.getImpl()->node["onValueChangedCallback"])
		onValueChangedCallback = iNode.getImpl()->node["onValueChangedCallback"].as<std::string>();
	if (iNode.getImpl()->node["clickSound"])
		clickSound = iNode.getImpl()->node["clickSound"].as<std::string>();
	utils::readBox(iNode.getImpl()->node, box);
	utils::readStyleRef(iNode.getImpl()->node, style);
}

}// namespace owl::scene::component
