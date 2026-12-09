/**
 * @file Transform.cpp
 * @author Silmaen
 * @date 1/29/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "scene/component/Transform.h"

namespace owl::scene::component {

void Transform::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// Transform
	iOut.getImpl()->emitter << core::yaml::Key << "translation" << core::yaml::Value << transform.translation();
	iOut.getImpl()->emitter << core::yaml::Key << "rotation" << core::yaml::Value << transform.rotation();
	iOut.getImpl()->emitter << core::yaml::Key << "scale" << core::yaml::Value << transform.scale();
	iOut.getImpl()->emitter << core::yaml::EndMap;// Transform
}

void Transform::deserialize(const core::Serializer& iNode) {
	if (iNode.getImpl()->node["translation"])
		transform.translation() = iNode.getImpl()->node["translation"].as<math::vec3>();
	if (iNode.getImpl()->node["rotation"])
		transform.rotation() = iNode.getImpl()->node["rotation"].as<math::vec3>();
	if (iNode.getImpl()->node["scale"])
		transform.scale() = iNode.getImpl()->node["scale"].as<math::vec3>();
}

}// namespace owl::scene::component
