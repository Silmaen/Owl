/**
 * @file Light.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "renderer/ShadowCascades.h"
#include "scene/component/Light.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace owl::scene::component {

void Light::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Light
	out << core::yaml::Key << "type" << core::yaml::Value << std::string(magic_enum::enum_name(type));
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "color" << core::yaml::Value << color;
	out << core::yaml::Key << "intensity" << core::yaml::Value << intensity;
	out << core::yaml::Key << "range" << core::yaml::Value << range;
	out << core::yaml::Key << "size" << core::yaml::Value << size;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "innerAngle" << core::yaml::Value << innerAngle;
	out << core::yaml::Key << "outerAngle" << core::yaml::Value << outerAngle;
	out << core::yaml::Key << "castShadows" << core::yaml::Value << castShadows;
	out << core::yaml::Key << "shadowDistance" << core::yaml::Value << shadowDistance;
	out << core::yaml::Key << "cascadeCount" << core::yaml::Value << cascadeCount;
	if (!cascadeSplits.empty()) {
		out << core::yaml::Key << "cascadeSplits" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const float split: cascadeSplits) out << split;
		out << core::yaml::EndSeq;
	}
	// Only an exact copy of the default blend is left out of the file.
	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	if (cascadeSplitBlend != Light{}.cascadeSplitBlend)
		out << core::yaml::Key << "cascadeSplitBlend" << core::yaml::Value << cascadeSplitBlend;
	OWL_DIAG_POP

	out << core::yaml::Key << "shadowResolution" << core::yaml::Value << shadowResolution;
	out << core::yaml::Key << "shadowBias" << core::yaml::Value << shadowBias;
	out << core::yaml::Key << "angularRadius" << core::yaml::Value << angularRadius;
	if (flare > 0.f)
		out << core::yaml::Key << "flare" << core::yaml::Value << flare;
	out << core::yaml::EndMap;// Light
}

void Light::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["type"]) {
		if (const auto parsed = magic_enum::enum_cast<Type>(node["type"].as<std::string>()); parsed.has_value())
			type = parsed.value();
	}
	if (node["enabled"])
		enabled = node["enabled"].as<bool>();
	if (node["color"])
		color = node["color"].as<math::vec3>();
	if (node["intensity"])
		intensity = node["intensity"].as<float>();
	if (node["range"])
		range = node["range"].as<float>();
	if (node["size"]) {
		const auto read = node["size"].as<math::vec2>();
		size = {std::max(read.x(), g_minAreaSize), std::max(read.y(), g_minAreaSize)};
	}
	if (node["radius"])
		radius = std::max(node["radius"].as<float>(), g_minAreaSize);
	if (node["innerAngle"])
		innerAngle = node["innerAngle"].as<float>();
	if (node["outerAngle"])
		outerAngle = node["outerAngle"].as<float>();
	if (node["castShadows"])
		castShadows = node["castShadows"].as<bool>();
	if (node["shadowDistance"])
		shadowDistance = node["shadowDistance"].as<float>();
	if (node["cascadeCount"])
		cascadeCount = std::clamp(node["cascadeCount"].as<uint32_t>(), 1u, 4u);
	cascadeSplits.clear();
	if (const auto read = node["cascadeSplits"]; read.isSequence())
		for (const auto split: read)
			if (cascadeSplits.size() < renderer::g_maxShadowCascades)
				cascadeSplits.push_back(std::max(split.as<float>(), 0.f));
	if (node["cascadeSplitBlend"])
		cascadeSplitBlend = std::clamp(node["cascadeSplitBlend"].as<float>(), 0.f, 1.f);
	if (node["shadowResolution"])
		shadowResolution = std::clamp(node["shadowResolution"].as<uint32_t>(), 256u, 4096u);
	if (node["shadowBias"])
		shadowBias = node["shadowBias"].as<float>();
	if (node["angularRadius"])
		angularRadius = std::clamp(node["angularRadius"].as<float>(), 0.f, g_maxAngularRadius);
	if (node["flare"])
		flare = std::max(node["flare"].as<float>(), 0.f);
}

}// namespace owl::scene::component
