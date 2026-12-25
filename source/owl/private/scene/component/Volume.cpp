/**
 * @file Volume.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "math/linAlgebra.h"
#include "scene/component/Volume.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cstdint>
#include <string>

namespace owl::scene::component {

namespace {

template<typename E>
void readEnum(const core::YamlNode& iNode, E& oValue) {
	if (!iNode)
		return;
	if (const auto value = magic_enum::enum_cast<E>(iNode.as<std::string>()); value.has_value())
		oValue = *value;
}

}// namespace

void Volume::inject(const math::vec3& iLocal, const float iRadius, const float iAmount) {
	if (look.source != renderer::VolumeSource::Grid)
		return;
	if (!m_runtime.grid ||
		m_runtime.grid->getResolution() != std::clamp(gridResolution, 2u, renderer::g_maxVolumeGridResolution))
		m_runtime.grid = mkShared<renderer::VolumeGrid>(gridResolution);
	m_runtime.grid->inject(iLocal + math::vec3{0.5f, 0.5f, 0.5f}, iRadius, iAmount);
}

namespace {
auto localOf(const math::mat4& iWorld, const math::vec3& iPoint) -> math::vec3 {
	const math::vec4 local = inverse(iWorld) * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return math::vec3{local.x(), local.y(), local.z()};
}

auto meanScaleOf(const math::mat4& iWorld) -> float {
	float sum = 0.f;
	for (size_t col = 0; col < 3; ++col) sum += math::vec3{iWorld(0, col), iWorld(1, col), iWorld(2, col)}.norm();
	return std::max(sum / 3.f, 1e-6f);
}
}// namespace

void Volume::injectAt(const math::mat4& iWorld, const math::vec3& iPoint, const float iRadius, const float iAmount) {
	inject(localOf(iWorld, iPoint), iRadius / meanScaleOf(iWorld), iAmount);
}

auto Volume::getSmokeAt(const math::mat4& iWorld, const math::vec3& iPoint) const -> float {
	if (!m_runtime.grid)
		return 0.f;
	return m_runtime.grid->sample(localOf(iWorld, iPoint) + math::vec3{0.5f, 0.5f, 0.5f});
}

void Volume::advance(const math::vec3& iLocalWind, const math::vec3& iWorldWind, const float iSeconds) {
	const float drift = std::max(windDrift, 0.f);
	m_runtime.drift += iWorldWind * (drift * iSeconds);
	if (m_runtime.grid)
		m_runtime.grid->step(iLocalWind * drift, dissipation, iSeconds);
}

void Volume::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// Volume
	out << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	out << core::yaml::Key << "shape" << core::yaml::Value << std::string{magic_enum::enum_name(look.shape)};
	out << core::yaml::Key << "source" << core::yaml::Value << std::string{magic_enum::enum_name(look.source)};
	out << core::yaml::Key << "density" << core::yaml::Value << look.density;
	out << core::yaml::Key << "extinction" << core::yaml::Value << look.extinction;
	out << core::yaml::Key << "albedo" << core::yaml::Value << look.albedo;
	out << core::yaml::Key << "anisotropy" << core::yaml::Value << look.anisotropy;
	out << core::yaml::Key << "noiseScale" << core::yaml::Value << look.noiseScale;
	out << core::yaml::Key << "coverage" << core::yaml::Value << look.coverage;
	out << core::yaml::Key << "edgeFade" << core::yaml::Value << look.edgeFade;
	if (texture)
		out << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	out << core::yaml::Key << "textureSlices" << core::yaml::Value << look.textureSlices;
	out << core::yaml::Key << "windDrift" << core::yaml::Value << windDrift;
	out << core::yaml::Key << "gridResolution" << core::yaml::Value << gridResolution;
	out << core::yaml::Key << "dissipation" << core::yaml::Value << dissipation;
	out << core::yaml::Key << "castShadows" << core::yaml::Value << castShadows;
	out << core::yaml::EndMap;// Volume
}

void Volume::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	enabled = node["enabled"].as<bool>(enabled);
	readEnum(node["shape"], look.shape);
	readEnum(node["source"], look.source);
	look.density = std::max(node["density"].as<float>(look.density), 0.f);
	look.extinction = std::max(node["extinction"].as<float>(look.extinction), 0.f);
	look.albedo = node["albedo"].as<math::vec3>(look.albedo);
	look.anisotropy = std::clamp(node["anisotropy"].as<float>(look.anisotropy), -0.9f, 0.9f);
	look.noiseScale = std::max(node["noiseScale"].as<float>(look.noiseScale), 0.001f);
	look.coverage = std::clamp(node["coverage"].as<float>(look.coverage), 0.f, 1.f);
	look.edgeFade = std::clamp(node["edgeFade"].as<float>(look.edgeFade), 0.f, 1.f);
	if (node["texture"])
		texture =
				renderer::gpu::Texture2D::createFromSerializedForDeserialize(iNode, node["texture"].as<std::string>());
	look.textureSlices = std::max(node["textureSlices"].as<uint32_t>(look.textureSlices), 1u);
	windDrift = std::max(node["windDrift"].as<float>(windDrift), 0.f);
	gridResolution =
			std::clamp(node["gridResolution"].as<uint32_t>(gridResolution), 2u, renderer::g_maxVolumeGridResolution);
	dissipation = std::max(node["dissipation"].as<float>(dissipation), 0.f);
	castShadows = node["castShadows"].as<bool>(castShadows);
}

}// namespace owl::scene::component
