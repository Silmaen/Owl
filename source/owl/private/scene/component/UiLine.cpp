/**
 * @file UiLine.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/UiLine.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>

namespace owl::scene::component {

namespace {

auto lengthOf(const math::vec2& iVector) -> float { return std::sqrt(iVector * iVector); }

template<typename Node, typename Value>
void readValue(const Node& iNode, const char* iKey, Value& oValue) {
	if (const auto field = iNode[iKey]; field)
		oValue = field.template as<Value>();
}

void emitEnd(core::YamlEmitter& ioEmitter, const char* iKey, const UiLineEnd& iEnd) {
	if (!iEnd.isAttached())
		return;
	ioEmitter << core::yaml::Key << iKey << core::yaml::Value << core::yaml::BeginMap;
	ioEmitter << core::yaml::Key << "attach" << core::yaml::Value << std::string{magic_enum::enum_name(iEnd.attach)};
	ioEmitter << core::yaml::Key << "target" << core::yaml::Value << static_cast<uint64_t>(iEnd.target);
	if (iEnd.attach == UiLineEnd::Attach::Widget)
		ioEmitter << core::yaml::Key << "anchor" << core::yaml::Value << iEnd.anchor;
	else
		ioEmitter << core::yaml::Key << "offset" << core::yaml::Value << iEnd.offset;
	ioEmitter << core::yaml::EndMap;
}

void readEnd(const core::YamlNode& iNode, const char* iKey, UiLineEnd& oEnd) {
	oEnd = {};
	const auto node = iNode[iKey];
	if (!node || !node.isMap())
		return;
	oEnd.attach = magic_enum::enum_cast<UiLineEnd::Attach>(node["attach"].as<std::string>(std::string{}))
						  .value_or(UiLineEnd::Attach::None);
	oEnd.target = core::UUID{node["target"].as<uint64_t>(0)};
	readValue(node, "anchor", oEnd.anchor);
	readValue(node, "offset", oEnd.offset);
}

}// namespace

auto UiLine::getPoints(const UiRect::Bounds& iBounds, const float iScale) const -> std::vector<math::vec2> {
	std::vector<math::vec2> path;
	path.reserve(points.size() + 2);
	for (const auto& point: points) {
		const math::vec2 local =
				normalized ? math::vec2{point.x() * iBounds.size.x(), point.y() * iBounds.size.y()} : point * iScale;
		path.push_back(iBounds.position + local);
	}
	return path;
}

void UiLine::attachEnds(std::vector<math::vec2>& ioPath, const std::optional<math::vec2>& iStart,
						const std::optional<math::vec2>& iEnd) {
	if (iStart) {
		if (ioPath.empty())
			ioPath.push_back(*iStart);
		else
			ioPath.front() = *iStart;
	}
	if (iEnd) {
		if (ioPath.size() < 2)
			ioPath.push_back(*iEnd);
		else
			ioPath.back() = *iEnd;
	}
}

auto UiLine::getSegments(const std::span<const math::vec2> iPath, const bool iClosed, const float iDash,
						 const float iGap) -> std::vector<std::pair<math::vec2, math::vec2>> {
	std::vector<std::pair<math::vec2, math::vec2>> segments;
	if (iPath.size() < 2)
		return segments;
	const size_t count = iClosed && iPath.size() > 2 ? iPath.size() : iPath.size() - 1;
	if (iDash <= 0.f) {
		for (size_t i = 0; i < count; ++i) segments.emplace_back(iPath[i], iPath[(i + 1) % iPath.size()]);
		return segments;
	}
	// The dash pattern runs on along the whole path, across its corners.
	const float gap = std::max(iGap, 0.f);
	const float period = iDash + gap;
	float phase = 0.f;
	for (size_t i = 0; i < count; ++i) {
		const math::vec2 from = iPath[i];
		const math::vec2 delta = iPath[(i + 1) % iPath.size()] - from;
		const float length = lengthOf(delta);
		if (length <= 1e-4f)
			continue;
		float along = 0.f;
		while (along < length) {
			const float inPeriod = std::fmod(phase + along, period);
			const bool drawn = inPeriod < iDash;
			const float step = std::min(length - along, (drawn ? iDash : period) - inPeriod);
			if (drawn && step > 1e-4f)
				segments.emplace_back(from + delta * (along / length), from + delta * ((along + step) / length));
			along += std::max(step, 1e-4f);
		}
		phase = std::fmod(phase + length, period);
	}
	return segments;
}

auto UiLine::getArrowBarbs(const math::vec2& iTip, const math::vec2& iFrom, const float iSize)
		-> std::array<math::vec2, 2> {
	const math::vec2 back = iFrom - iTip;
	const float length = lengthOf(back);
	if (length <= 1e-4f)
		return {iTip, iTip};
	const math::vec2 axis = back * (iSize / length);
	// Barbs at 25 degrees on each side of the line.
	constexpr float cosine = 0.906307787f;
	constexpr float sine = 0.422618262f;
	return {iTip + math::vec2{axis.x() * cosine - axis.y() * sine, axis.x() * sine + axis.y() * cosine},
			iTip + math::vec2{axis.x() * cosine + axis.y() * sine, -axis.x() * sine + axis.y() * cosine}};
}

void UiLine::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "points" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
	for (const auto& point: points) emitter << point.x() << point.y();
	emitter << core::yaml::EndSeq;
	emitter << core::yaml::Key << "normalized" << core::yaml::Value << normalized;
	emitter << core::yaml::Key << "width" << core::yaml::Value << width;
	emitter << core::yaml::Key << "color" << core::yaml::Value << color;
	emitter << core::yaml::Key << "closed" << core::yaml::Value << closed;
	emitter << core::yaml::Key << "dashLength" << core::yaml::Value << dashLength;
	emitter << core::yaml::Key << "gapLength" << core::yaml::Value << gapLength;
	emitter << core::yaml::Key << "startArrow" << core::yaml::Value << startArrow;
	emitter << core::yaml::Key << "endArrow" << core::yaml::Value << endArrow;
	emitter << core::yaml::Key << "arrowSize" << core::yaml::Value << arrowSize;
	emitEnd(emitter, "start", start);
	emitEnd(emitter, "end", end);
	utils::emitStyleRef(emitter, style);
	emitter << core::yaml::EndMap;
}

void UiLine::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (const auto list = node["points"]; list && list.isSequence()) {
		points.clear();
		std::vector<float> flat;
		for (const auto value: list) flat.push_back(value.as<float>());
		for (size_t i = 0; i + 1 < flat.size(); i += 2) points.emplace_back(flat[i], flat[i + 1]);
	}
	readValue(node, "normalized", normalized);
	readValue(node, "width", width);
	readValue(node, "color", color);
	readValue(node, "closed", closed);
	readValue(node, "dashLength", dashLength);
	readValue(node, "gapLength", gapLength);
	readValue(node, "startArrow", startArrow);
	readValue(node, "endArrow", endArrow);
	readValue(node, "arrowSize", arrowSize);
	readEnd(node, "start", start);
	readEnd(node, "end", end);
	utils::readStyleRef(node, style);
}

}// namespace owl::scene::component
