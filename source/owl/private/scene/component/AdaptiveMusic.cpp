/**
 * @file AdaptiveMusic.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "scene/component/AdaptiveMusic.h"

#include <algorithm>
#include <string>

namespace owl::scene::component {

void AdaptiveMusic::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;
	out << core::yaml::Key << "initialState" << core::yaml::Value << initialState;
	out << core::yaml::Key << "stateKey" << core::yaml::Value << stateKey;
	out << core::yaml::Key << "playOnStart" << core::yaml::Value << playOnStart;
	out << core::yaml::Key << "fadeSeconds" << core::yaml::Value << music.fadeSeconds;
	out << core::yaml::Key << "layers" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& layer: music.layers) {
		out << core::yaml::Flow << core::yaml::BeginMap;
		out << core::yaml::Key << "name" << core::yaml::Value << layer.name;
		out << core::yaml::Key << "asset" << core::yaml::Value << data::assets::toAssetReference(layer.asset);
		out << core::yaml::Key << "volume" << core::yaml::Value << layer.volume;
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::Key << "states" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& state: music.states) {
		out << core::yaml::BeginMap;
		out << core::yaml::Key << "name" << core::yaml::Value << state.name;
		out << core::yaml::Key << "layers" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto& layer: state.layers) out << layer;
		out << core::yaml::EndSeq;
		out << core::yaml::Key << "stinger" << core::yaml::Value << data::assets::toAssetReference(state.stinger);
		out << core::yaml::EndMap;
	}
	out << core::yaml::EndSeq;
	out << core::yaml::EndMap;
}

void AdaptiveMusic::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	initialState = node["initialState"].as<std::string>("");
	stateKey = node["stateKey"].as<std::string>("");
	playOnStart = node["playOnStart"].as<bool>(true);
	music = {};
	music.fadeSeconds = std::max(0.f, node["fadeSeconds"].as<float>(2.f));
	if (const auto layers = node["layers"]; layers.isSequence()) {
		for (const auto layer: layers)
			music.layers.push_back({.name = layer["name"].as<std::string>(""),
									.asset = data::assets::toAssetPath(layer["asset"].as<std::string>("")),
									.volume = std::max(0.f, layer["volume"].as<float>(1.f))});
	}
	if (const auto states = node["states"]; states.isSequence()) {
		for (const auto state: states) {
			sound::MusicState read{.name = state["name"].as<std::string>(""),
								   .layers = {},
								   .stinger = data::assets::toAssetPath(state["stinger"].as<std::string>(""))};
			if (const auto stateLayers = state["layers"]; stateLayers.isSequence())
				for (const auto layer: stateLayers) read.layers.push_back(layer.as<std::string>(""));
			music.states.push_back(std::move(read));
		}
	}
	runtimePlayer.reset();
}

}// namespace owl::scene::component
