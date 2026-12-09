/**
 * @file BackgroundTexture.cpp
 * @author Silmaen
 * @date 02/15/26
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/BackgroundTexture.h"

namespace owl::scene::component {

void BackgroundTexture::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// BackgroundTexture
	iOut.getImpl()->emitter << core::yaml::Key << "mode" << core::yaml::Value << static_cast<int>(mode);
	iOut.getImpl()->emitter << core::yaml::Key << "type" << core::yaml::Value << static_cast<int>(type);
	iOut.getImpl()->emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	iOut.getImpl()->emitter << core::yaml::Key << "topColor" << core::yaml::Value << topColor;
	if (texture) {
		iOut.getImpl()->emitter << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	}
	iOut.getImpl()->emitter << core::yaml::EndMap;// BackgroundTexture
}

void BackgroundTexture::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["mode"])
		mode = static_cast<Mode>(iNode.getImpl()->node["mode"].as<int>());
	if (iNode.getImpl()->node["type"])
		type = static_cast<Type>(iNode.getImpl()->node["type"].as<int>());
	if (iNode.getImpl()->node["color"])
		color = iNode.getImpl()->node["color"].as<math::vec4>();
	if (iNode.getImpl()->node["topColor"])
		topColor = iNode.getImpl()->node["topColor"].as<math::vec4>();
	if (iNode.getImpl()->node["texture"])
		texture = renderer::gpu::Texture2D::createFromSerializedForDeserialize(
				iNode, iNode.getImpl()->node["texture"].as<std::string>());
}

}// namespace owl::scene::component
