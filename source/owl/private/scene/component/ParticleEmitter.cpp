/**
 * @file ParticleEmitter.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/ParticleEmitter.h"

#include "ParticleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "renderer/gpu/Texture.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cstdint>
#include <string>

namespace owl::scene::component {

namespace {

template<typename Enum>
void readEnum(const core::YamlNode& iNode, Enum& oValue) {
	if (!iNode)
		return;
	if (const auto parsed = magic_enum::enum_cast<Enum>(iNode.as<std::string>()); parsed.has_value())
		oValue = parsed.value();
}

template<typename T>
void readValue(const core::YamlNode& iNode, T& oValue) {
	if (iNode)
		oValue = iNode.as<T>();
}

void readEmission(const core::YamlNode& iNode, renderer::ParticleEmitterSettings& ioSettings) {
	readValue(iNode["maxParticles"], ioSettings.maxParticles);
	ioSettings.maxParticles = std::clamp(ioSettings.maxParticles, 1u, renderer::g_maxParticles);
	readValue(iNode["rate"], ioSettings.rate);
	readValue(iNode["burst"], ioSettings.burst);
	readValue(iNode["duration"], ioSettings.duration);
	readValue(iNode["loop"], ioSettings.loop);
	readValue(iNode["lifetimeMin"], ioSettings.lifetimeMin);
	readValue(iNode["lifetimeMax"], ioSettings.lifetimeMax);
	readEnum(iNode["shape"], ioSettings.shape);
	readValue(iNode["shapeSize"], ioSettings.shapeSize);
	readValue(iNode["coneAngle"], ioSettings.coneAngle);
	readValue(iNode["speedMin"], ioSettings.speedMin);
	readValue(iNode["speedMax"], ioSettings.speedMax);
	readValue(iNode["velocity"], ioSettings.velocity);
	readValue(iNode["gravity"], ioSettings.gravity);
	readValue(iNode["drag"], ioSettings.drag);
	readValue(iNode["windResponse"], ioSettings.windResponse);
	readValue(iNode["seed"], ioSettings.seed);
}

void readLook(const core::YamlNode& iNode, renderer::ParticleEmitterSettings& ioSettings) {
	readValue(iNode["sizeMin"], ioSettings.sizeMin);
	readValue(iNode["sizeMax"], ioSettings.sizeMax);
	utils::readCurve(iNode["sizeOverLife"], ioSettings.sizeOverLife);
	readValue(iNode["spinMin"], ioSettings.spinMin);
	readValue(iNode["spinMax"], ioSettings.spinMax);
	readValue(iNode["color"], ioSettings.color);
	utils::readGradient(iNode["colorOverLife"], ioSettings.colorOverLife);
	readValue(iNode["emissive"], ioSettings.emissive);
	readValue(iNode["softDistance"], ioSettings.softDistance);
	readEnum(iNode["blend"], ioSettings.blend);
	readValue(iNode["castShadows"], ioSettings.castShadows);
	readValue(iNode["lit"], ioSettings.lit);
	readEnum(iNode["space"], ioSettings.space);
	if (iNode["texture"])
		ioSettings.textureReference = iNode["texture"].as<std::string>();
	readValue(iNode["trailLength"], ioSettings.trailLength);
	ioSettings.trailLength = std::min(ioSettings.trailLength, renderer::g_maxParticleTrail);
	readValue(iNode["trailInterval"], ioSettings.trailInterval);
	readValue(iNode["trailWidth"], ioSettings.trailWidth);
}

}// namespace

void ParticleEmitter::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	const auto& set = settings;
	out << core::yaml::Key << key() << core::yaml::BeginMap;
	out << core::yaml::Key << "playOnStart" << core::yaml::Value << playOnStart;
	if (smokeVolume != core::UUID{0}) {
		out << core::yaml::Key << "smokeVolume" << core::yaml::Value << static_cast<uint64_t>(smokeVolume);
		out << core::yaml::Key << "smokeAmount" << core::yaml::Value << smokeAmount;
		out << core::yaml::Key << "smokeRadius" << core::yaml::Value << smokeRadius;
	}
	out << core::yaml::Key << "maxParticles" << core::yaml::Value << set.maxParticles;
	out << core::yaml::Key << "rate" << core::yaml::Value << set.rate;
	out << core::yaml::Key << "burst" << core::yaml::Value << set.burst;
	out << core::yaml::Key << "duration" << core::yaml::Value << set.duration;
	out << core::yaml::Key << "loop" << core::yaml::Value << set.loop;
	out << core::yaml::Key << "lifetimeMin" << core::yaml::Value << set.lifetimeMin;
	out << core::yaml::Key << "lifetimeMax" << core::yaml::Value << set.lifetimeMax;
	out << core::yaml::Key << "shape" << core::yaml::Value << std::string{magic_enum::enum_name(set.shape)};
	out << core::yaml::Key << "shapeSize" << core::yaml::Value << set.shapeSize;
	out << core::yaml::Key << "coneAngle" << core::yaml::Value << set.coneAngle;
	out << core::yaml::Key << "speedMin" << core::yaml::Value << set.speedMin;
	out << core::yaml::Key << "speedMax" << core::yaml::Value << set.speedMax;
	out << core::yaml::Key << "velocity" << core::yaml::Value << set.velocity;
	out << core::yaml::Key << "gravity" << core::yaml::Value << set.gravity;
	out << core::yaml::Key << "drag" << core::yaml::Value << set.drag;
	if (set.windResponse > 0.f)
		out << core::yaml::Key << "windResponse" << core::yaml::Value << set.windResponse;
	out << core::yaml::Key << "sizeMin" << core::yaml::Value << set.sizeMin;
	out << core::yaml::Key << "sizeMax" << core::yaml::Value << set.sizeMax;
	utils::emitCurve(out, "sizeOverLife", set.sizeOverLife);
	out << core::yaml::Key << "spinMin" << core::yaml::Value << set.spinMin;
	out << core::yaml::Key << "spinMax" << core::yaml::Value << set.spinMax;
	out << core::yaml::Key << "color" << core::yaml::Value << set.color;
	utils::emitGradient(out, "colorOverLife", set.colorOverLife);
	out << core::yaml::Key << "emissive" << core::yaml::Value << set.emissive;
	if (set.softDistance > 0.f)
		out << core::yaml::Key << "softDistance" << core::yaml::Value << set.softDistance;
	out << core::yaml::Key << "blend" << core::yaml::Value << std::string{magic_enum::enum_name(set.blend)};
	if (set.castShadows)
		out << core::yaml::Key << "castShadows" << core::yaml::Value << set.castShadows;
	if (set.lit)
		out << core::yaml::Key << "lit" << core::yaml::Value << set.lit;
	out << core::yaml::Key << "space" << core::yaml::Value << std::string{magic_enum::enum_name(set.space)};
	if (const auto reference = set.texture ? set.texture->getSerializeString() : set.textureReference;
		!reference.empty())
		out << core::yaml::Key << "texture" << core::yaml::Value << reference;
	out << core::yaml::Key << "trailLength" << core::yaml::Value << set.trailLength;
	out << core::yaml::Key << "trailInterval" << core::yaml::Value << set.trailInterval;
	out << core::yaml::Key << "trailWidth" << core::yaml::Value << set.trailWidth;
	out << core::yaml::Key << "seed" << core::yaml::Value << set.seed;
	out << core::yaml::EndMap;
}

void ParticleEmitter::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	settings = {};
	readValue(node["playOnStart"], playOnStart);
	smokeVolume = core::UUID{node["smokeVolume"] ? node["smokeVolume"].as<uint64_t>() : 0};
	smokeAmount = node["smokeAmount"] ? std::max(node["smokeAmount"].as<float>(), 0.f) : 1.f;
	smokeRadius = node["smokeRadius"] ? std::max(node["smokeRadius"].as<float>(), 0.001f) : 0.5f;
	readEmission(node, settings);
	readLook(node, settings);
	m_slot.system.reset();
}

}// namespace owl::scene::component
