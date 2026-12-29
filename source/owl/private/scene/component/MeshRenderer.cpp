/**
 * @file MeshRenderer.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "math/YamlSerializers.h"
#include "renderer/MeshCache.h"
#include "scene/component/MeshRenderer.h"

#include <algorithm>
#include <string>
#include <utility>

namespace owl::scene::component {

void MeshRenderer::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// MeshRenderer
	out << core::yaml::Key << "mesh" << core::yaml::Value << data::assets::toAssetReference(meshPath.generic_string());
	out << core::yaml::Key << "color" << core::yaml::Value << color;
	if (texture)
		out << core::yaml::Key << "texture" << core::yaml::Value << texture->getSerializeString();
	out << core::yaml::Key << "transparent" << core::yaml::Value << transparent;
	const bool anySlot = std::ranges::any_of(materials, [](const MaterialSlot& iSlot) -> bool {
		return !iSlot.material.empty() || !iSlot.overrides.isEmpty() || !iSlot.graphValues.empty();
	});
	if (anySlot) {
		out << core::yaml::Key << "materials" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& slot: materials) {
			out << core::yaml::BeginMap;
			if (!slot.material.empty())
				out << core::yaml::Key << "material" << core::yaml::Value
					<< data::assets::toAssetReference(slot.material.generic_string());
			if (!slot.overrides.isEmpty())
				out << core::yaml::Key << "overrides" << core::yaml::Value
					<< core::YamlDocument{slot.overrides.toYaml()}.getRoot();
			if (!slot.graphValues.empty()) {
				out << core::yaml::Key << "graphValues" << core::yaml::Value << core::yaml::BeginMap;
				for (const auto& [name, value]: slot.graphValues)
					out << core::yaml::Key << name << core::yaml::Value << value;
				out << core::yaml::EndMap;
			}
			out << core::yaml::EndMap;
		}
		out << core::yaml::EndSeq;
	}
	out << core::yaml::EndMap;// MeshRenderer
}

void MeshRenderer::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["mesh"])
		setMeshPath(data::assets::toAssetPath(node["mesh"].as<std::string>()));
	if (node["color"])
		color = node["color"].as<math::vec4>();
	if (node["texture"])
		texture =
				renderer::gpu::Texture2D::createFromSerializedForDeserialize(iNode, node["texture"].as<std::string>());
	if (node["transparent"])
		transparent = node["transparent"].as<bool>();
	materials.clear();
	if (const auto slots = node["materials"]; slots && slots.isSequence()) {
		for (const auto item: slots) {
			MaterialSlot slot;
			if (const auto path = item["material"]; path && path.isScalar())
				slot.material = data::assets::toAssetPath(path.as<std::string>());
			if (const auto overrides = item["overrides"]; overrides && overrides.isMap())
				slot.overrides = renderer::MaterialOverrides::fromYaml(overrides.emit());
			if (const auto values = item["graphValues"]; values && values.isMap())
				for (const auto value: values) slot.graphValues[std::string{value.getKey()}] = value.as<std::string>();
			materials.push_back(std::move(slot));
		}
	}
}

void MeshRenderer::setMeshPath(const std::filesystem::path& iPath) {
	meshPath = iPath;
	mesh.reset();
	for (auto& slot: materials) slot.invalidate();
}

}// namespace owl::scene::component
