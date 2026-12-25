/**
 * @file Atmosphere.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/PerlinNoise.h"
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

auto Atmosphere::hasWind() const -> bool {
	return enabled && (wind.normSq() > 0.f || windAloft.normSq() > 0.f || gustStrength > 0.f);
}

auto Atmosphere::getWind(const double iAltitude, const math::vec3d& iOffset, const double iSeconds) const
		-> math::vec3d {
	if (!hasWind() || iAltitude > static_cast<double>(height))
		return {0.0, 0.0, 0.0};
	const double share = std::clamp(iAltitude / static_cast<double>(std::max(windAloftAltitude, 1.f)), 0.0, 1.0);
	const auto toDouble = [](const math::vec3& iVector) -> math::vec3d {
		return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
	};
	const math::vec3d low = toDouble(wind);
	const math::vec3d high = toDouble(windAloft);
	const math::vec3d base = low + (high - low) * share;
	if (gustStrength <= 0.f)
		return base;
	static const math::PerlinNoise s_gusts{0x9e3779b9u};
	const double scale = static_cast<double>(std::max(gustScale, 0.01f));
	const math::vec3d cell = (iOffset - base * iSeconds) / scale;
	const auto drift = static_cast<float>(iSeconds * 0.1);
	const auto x = static_cast<float>(cell.x());
	const auto y = static_cast<float>(cell.y());
	const auto z = static_cast<float>(cell.z());
	const math::vec3d gust = toDouble({s_gusts.noise(x, y, z + drift), s_gusts.noise(x + 31.7f, y - drift, z + 11.3f),
									   s_gusts.noise(x - 17.1f, y + 23.9f, z - drift)});
	return base + gust * static_cast<double>(gustStrength);
}

void Atmosphere::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Atmosphere
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "surfaceDensity" << core::yaml::Value << surfaceDensity;
	out << core::yaml::Key << "scaleHeight" << core::yaml::Value << scaleHeight;
	out << core::yaml::Key << "height" << core::yaml::Value << height;
	if (wind.normSq() > 0.f || windAloft.normSq() > 0.f || gustStrength > 0.f) {
		out << core::yaml::Key << "wind" << core::yaml::Value << wind;
		out << core::yaml::Key << "windAloft" << core::yaml::Value << windAloft;
		out << core::yaml::Key << "windAloftAltitude" << core::yaml::Value << windAloftAltitude;
		out << core::yaml::Key << "gustStrength" << core::yaml::Value << gustStrength;
		out << core::yaml::Key << "gustScale" << core::yaml::Value << gustScale;
	}
	out << core::yaml::EndMap;// Atmosphere
}

void Atmosphere::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	surfaceDensity = std::max(node["surfaceDensity"].as<float>(surfaceDensity), 0.f);
	scaleHeight = std::max(node["scaleHeight"].as<float>(scaleHeight), minScaleHeight);
	height = std::max(node["height"].as<float>(height), 0.f);
	wind = node["wind"].as<math::vec3>(wind);
	windAloft = node["windAloft"].as<math::vec3>(windAloft);
	windAloftAltitude = std::max(node["windAloftAltitude"].as<float>(windAloftAltitude), 1.f);
	gustStrength = std::max(node["gustStrength"].as<float>(gustStrength), 0.f);
	gustScale = std::max(node["gustScale"].as<float>(gustScale), 0.01f);
}

}// namespace owl::scene::component
