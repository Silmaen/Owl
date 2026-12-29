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
#include <cmath>
#include <cstddef>
#include <vector>

namespace owl::scene::component {

namespace {

// The two levels of a profile around an altitude and the share of the way from the first to the second.
struct Bracket {
	const AirLevel* low;
	const AirLevel* high;
	double share;
};

auto bracketOf(const std::vector<AirLevel>& iProfile, const double iAltitude) -> Bracket {
	if (iAltitude <= static_cast<double>(iProfile.front().altitude))
		return {.low = &iProfile.front(), .high = &iProfile.front(), .share = 0.0};
	for (size_t index = 1; index < iProfile.size(); ++index) {
		const auto& low = iProfile[index - 1];
		const auto& high = iProfile[index];
		if (iAltitude > static_cast<double>(high.altitude))
			continue;
		const double span = static_cast<double>(high.altitude - low.altitude);
		return {.low = &low,
				.high = &high,
				.share = span > 0.0 ? (iAltitude - static_cast<double>(low.altitude)) / span : 0.0};
	}
	return {.low = &iProfile.back(), .high = &iProfile.back(), .share = 0.0};
}

auto lerp(const float iLow, const float iHigh, const double iShare) -> double {
	return static_cast<double>(iLow) + (static_cast<double>(iHigh) - static_cast<double>(iLow)) * iShare;
}

}// namespace

auto Atmosphere::getDensity(const double iAltitude) const -> double {
	if (!enabled || iAltitude > static_cast<double>(height))
		return 0.0;
	const double altitude = std::max(iAltitude, 0.0);
	const auto scale = static_cast<double>(std::max(scaleHeight, minScaleHeight));
	if (profile.empty())
		return static_cast<double>(surfaceDensity) * math::exp(-altitude / scale);
	const auto [low, high, share] = bracketOf(profile, altitude);
	if (low == high) {
		const double above = std::max(altitude - static_cast<double>(low->altitude), 0.0);
		return static_cast<double>(low->density) * math::exp(-above / scale);
	}
	if (low->density <= 0.f || high->density <= 0.f)
		return lerp(low->density, high->density, share);
	return math::exp(lerp(std::log(low->density), std::log(high->density), share));
}

auto Atmosphere::getTemperature(const double iAltitude) const -> double {
	if (profile.empty())
		return static_cast<double>(temperature);
	const auto [low, high, share] = bracketOf(profile, iAltitude);
	return lerp(low->temperature, high->temperature, share);
}

auto Atmosphere::getMolarMass(const double iAltitude) const -> double {
	if (profile.empty())
		return static_cast<double>(molarMass);
	const auto [low, high, share] = bracketOf(profile, iAltitude);
	return lerp(low->molarMass, high->molarMass, share);
}

auto Atmosphere::getPressure(const double iAltitude, const double iSurfaceGravity) const -> double {
	if (profile.empty())
		return getDensity(iAltitude) * iSurfaceGravity * static_cast<double>(std::max(scaleHeight, minScaleHeight));
	return getDensity(iAltitude) * gasConstant * getTemperature(iAltitude) / std::max(getMolarMass(iAltitude), 1e-6);
}

auto Atmosphere::getSpeedOfSound(const double iAltitude) const -> double {
	return std::sqrt(static_cast<double>(std::max(heatRatio, 1.f)) * gasConstant *
					 std::max(getTemperature(iAltitude), 0.0) / std::max(getMolarMass(iAltitude), 1e-6));
}

auto Atmosphere::clamped() const -> Atmosphere {
	Atmosphere air = *this;
	air.surfaceDensity = std::max(air.surfaceDensity, 0.f);
	air.scaleHeight = std::max(air.scaleHeight, minScaleHeight);
	air.height = std::max(air.height, 0.f);
	air.temperature = std::max(air.temperature, 0.f);
	air.molarMass = std::max(air.molarMass, 0.0001f);
	air.heatRatio = std::clamp(air.heatRatio, 1.f, 2.f);
	if (air.profile.size() > g_atmosphereMaxLevels)
		air.profile.resize(g_atmosphereMaxLevels);
	for (auto& level: air.profile) {
		level.altitude = std::max(level.altitude, 0.f);
		level.density = std::max(level.density, 0.f);
		level.temperature = std::max(level.temperature, 0.f);
		level.molarMass = std::max(level.molarMass, 0.0001f);
	}
	std::ranges::stable_sort(air.profile, {}, &AirLevel::altitude);
	return air;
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
	out << core::yaml::Key << "temperature" << core::yaml::Value << temperature;
	out << core::yaml::Key << "molarMass" << core::yaml::Value << molarMass;
	out << core::yaml::Key << "heatRatio" << core::yaml::Value << heatRatio;
	if (!profile.empty()) {
		out << core::yaml::Key << "profile" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& level: profile) {
			out << core::yaml::Flow << core::yaml::BeginMap;
			out << core::yaml::Key << "altitude" << core::yaml::Value << level.altitude;
			out << core::yaml::Key << "density" << core::yaml::Value << level.density;
			out << core::yaml::Key << "temperature" << core::yaml::Value << level.temperature;
			out << core::yaml::Key << "molarMass" << core::yaml::Value << level.molarMass;
			out << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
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
	temperature = node["temperature"].as<float>(temperature);
	molarMass = node["molarMass"].as<float>(molarMass);
	heatRatio = node["heatRatio"].as<float>(heatRatio);
	profile.clear();
	if (const auto levels = node["profile"]; levels.isSequence())
		for (const auto level: levels) {
			AirLevel read;
			read.altitude = level["altitude"].as<float>(read.altitude);
			read.density = level["density"].as<float>(read.density);
			read.temperature = level["temperature"].as<float>(read.temperature);
			read.molarMass = level["molarMass"].as<float>(read.molarMass);
			profile.push_back(read);
		}
	*this = clamped();
}

}// namespace owl::scene::component
