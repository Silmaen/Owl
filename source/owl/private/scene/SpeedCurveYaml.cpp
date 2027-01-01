/**
 * @file SpeedCurveYaml.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/SpeedCurveYaml.h"

#include <magic_enum/magic_enum.hpp>

#include <string>

namespace owl::scene {

void emitSpeedCurve(core::YamlEmitter& ioEmitter, const math::Curve& iCurve) {
	if (!iCurve.empty())
		emitCurve(ioEmitter, "speedCurve", iCurve);
}

void emitCurve(core::YamlEmitter& ioEmitter, const char* iKey, const math::Curve& iCurve) {
	ioEmitter << core::yaml::Key << iKey;
	ioEmitter << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "interpolation" << core::yaml::Value
			  << std::string{magic_enum::enum_name(iCurve.getInterpolation())};
	ioEmitter << core::yaml::Key << "keys" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& k: iCurve.keys())
		ioEmitter << core::yaml::Flow << core::yaml::BeginSeq << k.time << k.value << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndSeq;
	ioEmitter << core::yaml::EndMap;
}

void readSpeedCurve(const core::YamlNode& iNode, math::Curve& oCurve) {
	oCurve.clear();
	if (!iNode || !iNode.isMap())
		return;
	if (const auto interp = iNode["interpolation"]) {
		const auto cast = magic_enum::enum_cast<math::CurveInterpolation>(interp.as<std::string>());
		if (cast.has_value())
			oCurve.setInterpolation(cast.value());
	}
	if (const auto keys = iNode["keys"]; keys && keys.isSequence()) {
		for (const auto entry: keys) {
			if (entry.isSequence() && entry.size() >= 2)
				oCurve.addKey({entry[0].as<float>(), entry[1].as<float>()});
		}
	}
}

}// namespace owl::scene
