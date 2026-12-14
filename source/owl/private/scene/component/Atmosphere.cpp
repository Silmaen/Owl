/**
 * @file Atmosphere.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/elementaryFunctions.h"
#include "scene/component/Atmosphere.h"

#include <algorithm>

namespace owl::scene::component {

auto Atmosphere::getDensity(const double iAltitude) const -> double {
	if (!enabled || iAltitude > static_cast<double>(height))
		return 0.0;
	const double altitude = std::max(iAltitude, 0.0);
	const auto scale = static_cast<double>(std::max(scaleHeight, minScaleHeight));
	return static_cast<double>(surfaceDensity) * math::exp(-altitude / scale);
}

auto Atmosphere::getPressure(const double iAltitude, const double iSurfaceGravity) const -> double {
	return getDensity(iAltitude) * iSurfaceGravity * static_cast<double>(std::max(scaleHeight, minScaleHeight));
}

void Atmosphere::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Atmosphere
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "surfaceDensity" << core::yaml::Value << surfaceDensity;
	out << core::yaml::Key << "scaleHeight" << core::yaml::Value << scaleHeight;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	out << core::yaml::EndMap;// Atmosphere
}

void Atmosphere::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	surfaceDensity = std::max(node["surfaceDensity"].as<float>(surfaceDensity), 0.f);
	scaleHeight = std::max(node["scaleHeight"].as<float>(scaleHeight), minScaleHeight);
	height = std::max(node["height"].as<float>(height), 0.f);
}

}// namespace owl::scene::component
