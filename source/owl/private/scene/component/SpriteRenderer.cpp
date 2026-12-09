/**
 * @file SpriteRenderer.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/SpriteRenderer.h"

namespace owl::scene::component {

void SpriteRenderer::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// SpriteRenderer
	iOut.getImpl()->emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	if (texture) {
		if (std::abs(tilingFactor.x() - tilingFactor.y()) < 1e-6f)
			iOut.getImpl()->emitter << core::yaml::Key << "tilingFactor" << core::yaml::Value << tilingFactor.x();
		else {
			iOut.getImpl()->emitter << core::yaml::Key << "tilingFactor" << core::yaml::Value << core::yaml::Flow
									<< core::yaml::BeginSeq << tilingFactor.x() << tilingFactor.y()
									<< core::yaml::EndSeq;
		}
		iOut.getImpl()->emitter << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	}
	if (normalMap)
		iOut.getImpl()->emitter << core::yaml::Key << "normalMap" << core::yaml::Value
								<< normalMap->getSerializeString();
	if (castShadows)
		iOut.getImpl()->emitter << core::yaml::Key << "castShadows" << core::yaml::Value << castShadows;
	if (!lit)
		iOut.getImpl()->emitter << core::yaml::Key << "lit" << core::yaml::Value << lit;
	if (raycastSize.x() > 0.f || raycastSize.y() > 0.f) {
		iOut.getImpl()->emitter << core::yaml::Key << "raycastSize" << core::yaml::Value << core::yaml::Flow
								<< core::yaml::BeginSeq << raycastSize.x() << raycastSize.y() << core::yaml::EndSeq;
	}
	if (raycastZOffset != 0.f)
		iOut.getImpl()->emitter << core::yaml::Key << "raycastZOffset" << core::yaml::Value << raycastZOffset;
	iOut.getImpl()->emitter << core::yaml::EndMap;// SpriteRenderer
}

void SpriteRenderer::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["color"])
		color = iNode.getImpl()->node["color"].as<math::vec4>();
	if (auto tfNode = iNode.getImpl()->node["tilingFactor"]; tfNode) {
		if (tfNode.isSequence() && tfNode.size() >= 2)
			tilingFactor = {tfNode[0].as<float>(), tfNode[1].as<float>()};
		else
			tilingFactor = {tfNode.as<float>(), tfNode.as<float>()};
	}
	if (iNode.getImpl()->node["texture"])
		texture = renderer::gpu::Texture2D::createFromSerializedForDeserialize(
				iNode, iNode.getImpl()->node["texture"].as<std::string>());
	if (iNode.getImpl()->node["normalMap"])
		normalMap = renderer::gpu::Texture2D::createFromSerializedForDeserialize(
				iNode, iNode.getImpl()->node["normalMap"].as<std::string>());
	if (iNode.getImpl()->node["castShadows"])
		castShadows = iNode.getImpl()->node["castShadows"].as<bool>();
	if (iNode.getImpl()->node["lit"])
		lit = iNode.getImpl()->node["lit"].as<bool>();
	if (auto rsNode = iNode.getImpl()->node["raycastSize"]; rsNode && rsNode.isSequence() && rsNode.size() >= 2)
		raycastSize = {rsNode[0].as<float>(), rsNode[1].as<float>()};
	if (iNode.getImpl()->node["raycastZOffset"])
		raycastZOffset = iNode.getImpl()->node["raycastZOffset"].as<float>();
}

}// namespace owl::scene::component
