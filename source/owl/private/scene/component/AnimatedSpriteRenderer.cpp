/**
 * @file AnimatedSpriteRenderer.cpp
 * @author Silmaen
 * @date 09/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/SpeedCurveYaml.h"
#include "scene/component/AnimatedSpriteRenderer.h"

#include <cstdint>

namespace owl::scene::component {

void AnimatedSpriteRenderer::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// AnimatedSpriteRenderer
	iOut.getImpl()->emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	if (texture)
		iOut.getImpl()->emitter << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	iOut.getImpl()->emitter << core::yaml::Key << "columns" << core::yaml::Value << columns;
	iOut.getImpl()->emitter << core::yaml::Key << "rows" << core::yaml::Value << rows;
	iOut.getImpl()->emitter << core::yaml::Key << "firstFrame" << core::yaml::Value << firstFrame;
	iOut.getImpl()->emitter << core::yaml::Key << "lastFrame" << core::yaml::Value << lastFrame;
	iOut.getImpl()->emitter << core::yaml::Key << "frameDuration" << core::yaml::Value << frameDuration;
	iOut.getImpl()->emitter << core::yaml::Key << "loop" << core::yaml::Value << loop;
	if (!lit)
		iOut.getImpl()->emitter << core::yaml::Key << "lit" << core::yaml::Value << lit;
	emitSpeedCurve(iOut.getImpl()->emitter, speedCurve);
	if (raycastSize.x() > 0.f || raycastSize.y() > 0.f) {
		iOut.getImpl()->emitter << core::yaml::Key << "raycastSize" << core::yaml::Value << core::yaml::Flow
								<< core::yaml::BeginSeq << raycastSize.x() << raycastSize.y() << core::yaml::EndSeq;
	}
	if (raycastZOffset != 0.f)
		iOut.getImpl()->emitter << core::yaml::Key << "raycastZOffset" << core::yaml::Value << raycastZOffset;
	iOut.getImpl()->emitter << core::yaml::EndMap;// AnimatedSpriteRenderer
}

void AnimatedSpriteRenderer::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["color"])
		color = iNode.getImpl()->node["color"].as<math::vec4>();
	if (iNode.getImpl()->node["texture"])
		texture = renderer::gpu::Texture2D::createFromSerializedForDeserialize(
				iNode, iNode.getImpl()->node["texture"].as<std::string>());
	if (iNode.getImpl()->node["columns"])
		columns = iNode.getImpl()->node["columns"].as<uint32_t>();
	if (iNode.getImpl()->node["rows"])
		rows = iNode.getImpl()->node["rows"].as<uint32_t>();
	if (iNode.getImpl()->node["firstFrame"])
		firstFrame = iNode.getImpl()->node["firstFrame"].as<uint32_t>();
	if (iNode.getImpl()->node["lastFrame"])
		lastFrame = iNode.getImpl()->node["lastFrame"].as<uint32_t>();
	if (iNode.getImpl()->node["lit"])
		lit = iNode.getImpl()->node["lit"].as<bool>();
	if (iNode.getImpl()->node["frameDuration"])
		frameDuration = iNode.getImpl()->node["frameDuration"].as<float>();
	if (iNode.getImpl()->node["loop"])
		loop = iNode.getImpl()->node["loop"].as<bool>();
	readSpeedCurve(iNode.getImpl()->node["speedCurve"], speedCurve);
	if (auto rsNode = iNode.getImpl()->node["raycastSize"]; rsNode && rsNode.isSequence() && rsNode.size() >= 2)
		raycastSize = {rsNode[0].as<float>(), rsNode[1].as<float>()};
	if (iNode.getImpl()->node["raycastZOffset"])
		raycastZOffset = iNode.getImpl()->node["raycastZOffset"].as<float>();
}

}// namespace owl::scene::component
