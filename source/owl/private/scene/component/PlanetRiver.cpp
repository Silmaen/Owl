/**
 * @file PlanetRiver.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/component/PlanetRiver.h"

#include "core/SerializerImpl.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Planet.h"
#include "scene/component/Spline.h"
#include "scene/component/Transform.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace owl::scene::component {

namespace {

auto clampedFinite(const float iValue, const float iMin, const float iMax, const float iFallback) -> float {
	return std::isfinite(iValue) ? std::clamp(iValue, iMin, iMax) : iFallback;
}

}// namespace

void PlanetRiver::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// PlanetRiver
	out << core::yaml::Key << "width" << core::yaml::Value << width;
	out << core::yaml::Key << "depth" << core::yaml::Value << depth;
	out << core::yaml::Key << "falloff" << core::yaml::Value << falloff;
	out << core::yaml::Key << "fill" << core::yaml::Value << fill;
	out << core::yaml::Key << "liquid" << core::yaml::Value << liquid;
	if (lake)
		out << core::yaml::Key << "lake" << core::yaml::Value << lake;
	if (shoreNoise > 0.f)
		out << core::yaml::Key << "shoreNoise" << core::yaml::Value << shoreNoise;
	out << core::yaml::EndMap;// PlanetRiver
}

void PlanetRiver::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	const PlanetRiver defaults;
	if (node["width"])
		width = clampedFinite(node["width"].as<float>(), 0.f, 1e7f, defaults.width);
	if (node["depth"])
		depth = clampedFinite(node["depth"].as<float>(), 0.f, 1e7f, defaults.depth);
	if (node["falloff"])
		falloff = clampedFinite(node["falloff"].as<float>(), 0.f, 1e7f, defaults.falloff);
	if (node["fill"])
		fill = clampedFinite(node["fill"].as<float>(), 0.f, 1.f, defaults.fill);
	if (node["liquid"])
		liquid = node["liquid"].as<std::string>();
	if (node["lake"])
		lake = node["lake"].as<bool>();
	if (node["shoreNoise"])
		shoreNoise = clampedFinite(node["shoreNoise"].as<float>(), 0.f, 1e7f, defaults.shoreNoise);
}

auto collectPlanetRivers(const Scene& iScene, const Entity& iPlanet) -> std::vector<renderer::PlanetRiverPath> {
	std::vector<renderer::PlanetRiverPath> rivers;
	if (!iPlanet)
		return rivers;
	for (const auto& child: iScene.getChildren(iPlanet)) {
		if (!child.hasComponent<PlanetRiver>() || !child.hasComponent<Spline>())
			continue;
		const auto& river = child.getComponent<PlanetRiver>();
		const auto& spline = child.getComponent<Spline>();
		const math::mat4 local = child.hasComponent<Transform>() ? child.getComponent<Transform>().transform()
																 : math::identity<float, 4>();
		renderer::PlanetRiverPath path{.points = {},
									   .width = river.width,
									   .depth = river.depth,
									   .falloff = river.falloff,
									   .fill = river.fill,
									   .liquid = river.liquid,
									   .lake = river.lake,
									   .shoreNoise = river.shoreNoise};
		const float length = spline.curve.getLength();
		const size_t count =
				spline.curve.getPoints().empty()
						? 0
						: std::clamp<size_t>(static_cast<size_t>(length / std::max(river.width * 0.5f, 0.5f)) + 2, 2,
											 renderer::g_planetMaxRiverPoints);
		path.points.reserve(count);
		for (size_t index = 0; index < count; ++index) {
			const float distance = length * static_cast<float>(index) / static_cast<float>(count - 1);
			const math::vec3 point = spline.curve.sampleAtDistance(distance).position;
			const math::vec4 placed = local * math::vec4{point.x(), point.y(), point.z(), 1.f};
			path.points.emplace_back(static_cast<double>(placed.x()), static_cast<double>(placed.y()),
									 static_cast<double>(placed.z()));
		}
		rivers.push_back(std::move(path));
	}
	return rivers;
}

void syncPlanetRivers(const Scene& iScene, const Entity& iPlanet) {
	if (!iPlanet || !iPlanet.hasComponent<Planet>())
		return;
	auto rivers = collectPlanetRivers(iScene, iPlanet);
	auto& runtime = iPlanet.getComponent<Planet>().m_runtime;
	if (!(rivers == runtime.rivers))
		runtime.rivers = std::move(rivers);
}

}// namespace owl::scene::component
