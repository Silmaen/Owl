/**
 * @file AssemblyDrawing.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/AssemblyDrawing.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace owl::scene::component {

namespace {
void emitChanged(core::YamlEmitter& ioOut, const char* iKey, const float iValue, const float iDefault) {
	if (std::not_equal_to<>{}(iValue, iDefault))
		ioOut << core::yaml::Key << iKey << core::yaml::Value << iValue;
}

auto readBounded(const core::YamlNode& iNode, const float iDefault, const float iMax) -> float {
	if (!iNode)
		return iDefault;
	const auto value = iNode.as<float>();
	return std::isfinite(value) ? std::clamp(value, 0.f, iMax) : iDefault;
}
}// namespace

void AssemblyDrawing::serialize(const core::Serializer& iOut) const {
	const AssemblyDrawing defaults;
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// AssemblyDrawing
	out << core::yaml::Key << "merge" << core::yaml::Value << merge;
	out << core::yaml::Key << "impostor" << core::yaml::Value << impostor;
	emitChanged(out, "flexibility", flexibility, defaults.flexibility);
	emitChanged(out, "maxBend", maxBend, defaults.maxBend);
	out << core::yaml::EndMap;// AssemblyDrawing
}

void AssemblyDrawing::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	const AssemblyDrawing defaults;
	merge = node["merge"] ? node["merge"].as<bool>() : true;
	impostor = node["impostor"] && node["impostor"].as<bool>();
	flexibility = readBounded(node["flexibility"], defaults.flexibility, std::numeric_limits<float>::max());
	maxBend = readBounded(node["maxBend"], defaults.maxBend, 90.f);
}

}// namespace owl::scene::component
