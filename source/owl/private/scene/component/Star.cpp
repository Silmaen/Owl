/**
 * @file Star.cpp
 * @author Silmaen
 * @date 26/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "renderer/ColorEncoder.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Light.h"
#include "scene/component/Star.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace owl::scene::component {

auto Star::getFalloff(const double iDistance) const -> double {
	if (referenceDistance <= 0.)
		return 1.;
	// A metre keeps the inverse square finite at the centre of the star.
	const double ratio = referenceDistance / std::max(iDistance, 1.);
	return ratio * ratio;
}

auto Star::getAngularRadius(const double iDistance) const -> double {
	if (radius <= 0.)
		return 0.;
	if (iDistance <= radius)
		return std::numbers::pi / 2.;
	return std::asin(radius / iDistance);
}

auto Star::colorOfTemperature(const float iKelvin) -> math::vec3 {
	// Fit of the black-body colours of the CIE 1964 observer (Tanner Helland), per hundred kelvins.
	const double hundreds = static_cast<double>(std::clamp(iKelvin, 1000.f, 40000.f)) / 100.;
	const double red = hundreds <= 66. ? 255. : 329.698727446 * std::pow(hundreds - 60., -0.1332047592);
	const double green = hundreds <= 66. ? 99.4708025861 * std::log(hundreds) - 161.1195681661
										 : 288.1221695283 * std::pow(hundreds - 60., -0.0755148492);
	double blue = 255.;
	if (hundreds <= 19.)
		blue = 0.;
	else if (hundreds < 66.)
		blue = 138.5177312231 * std::log(hundreds - 10.) - 305.0447927307;
	const auto channel = [](const double iValue) -> float {
		return static_cast<float>(std::clamp(iValue, 0., 255.) / 255.);
	};
	return {channel(red), channel(green), channel(blue)};
}

void Star::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Star
	out << core::yaml::Key << "referenceDistance" << core::yaml::Value << referenceDistance;
	out << core::yaml::Key << "radius" << core::yaml::Value << radius;
	out << core::yaml::Key << "temperature" << core::yaml::Value << temperature;
	out << core::yaml::EndMap;// Star
}

void Star::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["referenceDistance"])
		referenceDistance = std::max(node["referenceDistance"].as<double>(), 0.);
	if (node["radius"])
		radius = std::max(node["radius"].as<double>(), 0.);
	if (node["temperature"])
		temperature = std::max(node["temperature"].as<float>(), 0.f);
}

auto getLightLinearColor(const Entity& iLight) -> math::vec3 {
	if (!iLight || !iLight.hasComponent<Light>())
		return {0.f, 0.f, 0.f};
	math::vec3 color = iLight.getComponent<Light>().color;
	if (iLight.hasComponent<Star>() && iLight.getComponent<Star>().temperature > 0.f)
		color = Star::colorOfTemperature(iLight.getComponent<Star>().temperature);
	return {renderer::ColorEncoder::srgbToLinear(color.x()), renderer::ColorEncoder::srgbToLinear(color.y()),
			renderer::ColorEncoder::srgbToLinear(color.z())};
}

auto getStarLight(const Entity& iLight, const math::vec3d& iReceiver) -> StarLight {
	StarLight result;
	if (!iLight || !iLight.hasComponent<Light>() || iLight.getScene() == nullptr)
		return result;
	const auto& light = iLight.getComponent<Light>();
	const Scene& scene = *iLight.getScene();
	const math::vec3 linear = getLightLinearColor(iLight);
	const float intensity = std::max(light.intensity, 0.f);
	if (iLight.hasComponent<Star>()) {
		const auto* star = &iLight.getComponent<Star>();
		const math::vec3d delta = scene.getEntityWorldPosition(iLight) - iReceiver;
		const double distance = delta.norm();
		result.toLight = distance > 0. ? delta / distance : math::vec3d{0., 1., 0.};
		result.illuminance = linear * (intensity * static_cast<float>(star->getFalloff(distance)));
		result.angularRadius = std::min(static_cast<float>(star->getAngularRadius(distance)), g_maxAngularRadius);
		result.star = true;
		return result;
	}
	const math::vec4 forward = scene.getWorldTransform(iLight)() * math::vec4{0.f, 0.f, -1.f, 0.f};
	const math::vec3d toLight{-static_cast<double>(forward.x()), -static_cast<double>(forward.y()),
							  -static_cast<double>(forward.z())};
	const double norm = toLight.norm();
	result.toLight = norm > 0. ? toLight / norm : math::vec3d{0., 1., 0.};
	result.illuminance = linear * intensity;
	result.angularRadius = std::clamp(light.angularRadius, 0.f, g_maxAngularRadius);
	return result;
}

auto getBrightness(const StarLight& iLight) -> float {
	const auto& linear = iLight.illuminance;
	return 0.2126f * linear.x() + 0.7152f * linear.y() + 0.0722f * linear.z();
}

}// namespace owl::scene::component
