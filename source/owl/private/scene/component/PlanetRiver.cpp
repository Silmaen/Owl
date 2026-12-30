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
#include "scene/component/Hierarchy.h"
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

// Calls a function with the river, the spline and the transform of each river of a planet, in hierarchy order.
template<typename Function>
void forEachRiver(const Scene& iScene, const Entity& iPlanet, const Function& iFunction) {
	if (!iPlanet || !iPlanet.hasComponent<Hierarchy>())
		return;
	for (const auto id: iPlanet.getComponent<Hierarchy>().childrenIds) {
		const Entity child = iScene.findEntityByUUID(id);
		if (!child || !child.hasComponent<PlanetRiver>() || !child.hasComponent<Spline>())
			continue;
		iFunction(child.getComponent<PlanetRiver>(), child.getComponent<Spline>(),
				  child.hasComponent<Transform>() ? child.getComponent<Transform>().transform()
												  : math::identity<float, 4>());
	}
}

// The path of a river: its curve sampled every half width, in the frame of the planet.
auto sampleRiver(const PlanetRiver& iRiver, const math::SplineCurve& iCurve, const math::mat4& iLocal)
		-> renderer::PlanetRiverPath {
	renderer::PlanetRiverPath path{.points = {},
								   .width = iRiver.width,
								   .depth = iRiver.depth,
								   .falloff = iRiver.falloff,
								   .fill = iRiver.fill,
								   .liquid = iRiver.liquid,
								   .lake = iRiver.lake,
								   .shoreNoise = iRiver.shoreNoise};
	if (iCurve.getPoints().empty())
		return path;
	const float length = iCurve.getLength();
	const size_t count = std::clamp<size_t>(static_cast<size_t>(length / std::max(iRiver.width * 0.5f, 0.5f)) + 2, 2,
											renderer::g_planetMaxRiverPoints);
	path.points.reserve(count);
	for (size_t index = 0; index < count; ++index) {
		const float distance = length * static_cast<float>(index) / static_cast<float>(count - 1);
		const math::vec3 point = iCurve.sampleAtDistance(distance).position;
		const math::vec4 placed = iLocal * math::vec4{point.x(), point.y(), point.z(), 1.f};
		path.points.emplace_back(static_cast<double>(placed.x()), static_cast<double>(placed.y()),
								 static_cast<double>(placed.z()));
	}
	return path;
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
	forEachRiver(iScene, iPlanet,
				 [&rivers](const PlanetRiver& iRiver, const Spline& iSpline, const math::mat4& iLocal) -> void {
					 rivers.push_back(sampleRiver(iRiver, iSpline.curve, iLocal));
				 });
	return rivers;
}

void syncPlanetRivers(const Scene& iScene, const Entity& iPlanet) {
	OWL_PROFILE_FUNCTION()

	if (!iPlanet || !iPlanet.hasComponent<Planet>())
		return;
	auto& runtime = iPlanet.getComponent<Planet>().m_runtime;
	auto& sources = runtime.riverSources;
	size_t count = 0;
	bool changed = false;
	forEachRiver(iScene, iPlanet,
				 [&](const PlanetRiver& iRiver, const Spline& iSpline, const math::mat4& iLocal) -> void {
					 const size_t index = count++;
					 if (index < sources.size() && sources[index].river == iRiver &&
						 sources[index].curve == iSpline.curve && sources[index].local == iLocal)
						 return;
					 changed = true;
					 sources.resize(std::max(sources.size(), count));
					 runtime.rivers.resize(sources.size());
					 sources[index] = {.river = iRiver, .curve = iSpline.curve, .local = iLocal};
					 runtime.rivers[index] = sampleRiver(iRiver, iSpline.curve, iLocal);
				 });
	if (count != sources.size()) {
		changed = true;
		sources.resize(count);
		runtime.rivers.resize(count);
	}
	if (changed)
		++runtime.riverRevision;
}

}// namespace owl::scene::component
