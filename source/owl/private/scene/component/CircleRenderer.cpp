/**
 * @file CircleRenderer.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/CircleRenderer.h"

namespace owl::scene::component {

void CircleRenderer::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// CircleRenderer
	iOut.getImpl()->emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	iOut.getImpl()->emitter << core::yaml::Key << "thickness" << core::yaml::Value << thickness;
	iOut.getImpl()->emitter << core::yaml::Key << "fade" << core::yaml::Value << fade;
	iOut.getImpl()->emitter << core::yaml::EndMap;// CircleRenderer
}

void CircleRenderer::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["color"])
		color = iNode.getImpl()->node["color"].as<math::vec4>();
	if (iNode.getImpl()->node["thickness"])
		thickness = iNode.getImpl()->node["thickness"].as<float>();
	if (iNode.getImpl()->node["fade"])
		fade = iNode.getImpl()->node["fade"].as<float>();
}


}// namespace owl::scene::component
