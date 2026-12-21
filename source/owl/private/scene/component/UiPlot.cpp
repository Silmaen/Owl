/**
 * @file UiPlot.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/UiPlot.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene::component {

namespace {

void trim(std::vector<math::vec2>& ioPoints, const uint32_t iMaxPoints) {
	if (iMaxPoints > 0 && ioPoints.size() > iMaxPoints)
		ioPoints.erase(ioPoints.begin(), ioPoints.end() - static_cast<std::ptrdiff_t>(iMaxPoints));
}

// A range with a length: a flat or empty one is widened around its value.
auto widened(float iMin, float iMax) -> std::pair<float, float> {
	if (!(iMax > iMin)) {
		const float middle = std::isfinite(iMin) ? iMin : 0.f;
		return {middle - 0.5f, middle + 0.5f};
	}
	return {iMin, iMax};
}

}// namespace

auto UiPlot::addSeries(const std::string& iName, const math::vec4& iColor) -> size_t {
	series.push_back({.name = iName, .color = iColor, .width = 2.f, .points = {}});
	return series.size() - 1;
}

auto UiPlot::setPoints(const size_t iSeries, std::vector<math::vec2> iPoints) -> bool {
	if (iSeries >= series.size())
		return false;
	trim(iPoints, maxPoints);
	series[iSeries].points = std::move(iPoints);
	return true;
}

auto UiPlot::addPoint(const size_t iSeries, const math::vec2& iPoint) -> bool {
	if (iSeries >= series.size())
		return false;
	series[iSeries].points.push_back(iPoint);
	trim(series[iSeries].points, maxPoints);
	return true;
}

auto UiPlot::getRange() const -> std::array<float, 4> {
	float xMin = xRange.x();
	float xMax = xRange.y();
	float yMin = yRange.x();
	float yMax = yRange.y();
	if (autoRange) {
		bool any = false;
		for (const auto& line: series) {
			for (const auto& point: line.points) {
				if (!std::isfinite(point.x()) || !std::isfinite(point.y()))
					continue;
				if (!any) {
					xMin = xMax = point.x();
					yMin = yMax = point.y();
					any = true;
					continue;
				}
				xMin = std::min(xMin, point.x());
				xMax = std::max(xMax, point.x());
				yMin = std::min(yMin, point.y());
				yMax = std::max(yMax, point.y());
			}
		}
		if (!any) {
			xMin = 0.f;
			xMax = 1.f;
			yMin = 0.f;
			yMax = 1.f;
		}
	}
	const auto [x0, x1] = widened(xMin, xMax);
	const auto [y0, y1] = widened(yMin, yMax);
	return {x0, x1, y0, y1};
}

auto UiPlot::getTicks(const float iMin, const float iMax, const uint32_t iIntervals) -> std::vector<float> {
	const uint32_t count = std::max<uint32_t>(iIntervals, 1);
	std::vector<float> ticks;
	ticks.reserve(count + 1);
	for (uint32_t i = 0; i <= count; ++i)
		ticks.push_back(iMin + (iMax - iMin) * static_cast<float>(i) / static_cast<float>(count));
	return ticks;
}

auto UiPlot::clipSegment(math::vec2& ioFrom, math::vec2& ioTo, const math::vec2& iMin, const math::vec2& iMax) -> bool {
	// Liang-Barsky.
	float low = 0.f;
	float high = 1.f;
	const math::vec2 delta = ioTo - ioFrom;
	const std::array<float, 4> p{-delta.x(), delta.x(), -delta.y(), delta.y()};
	const std::array<float, 4> q{ioFrom.x() - iMin.x(), iMax.x() - ioFrom.x(), ioFrom.y() - iMin.y(),
								 iMax.y() - ioFrom.y()};
	for (size_t i = 0; i < 4; ++i) {
		if (std::abs(p[i]) < 1e-9f) {
			if (q[i] < 0.f)
				return false;
			continue;
		}
		const float t = q[i] / p[i];
		if (p[i] < 0.f)
			low = std::max(low, t);
		else
			high = std::min(high, t);
	}
	if (low > high)
		return false;
	const math::vec2 from = ioFrom;
	ioFrom = from + delta * low;
	ioTo = from + delta * high;
	return true;
}

void UiPlot::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "series" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& line: series) {
		emitter << core::yaml::BeginMap;
		emitter << core::yaml::Key << "name" << core::yaml::Value << line.name;
		emitter << core::yaml::Key << "color" << core::yaml::Value << line.color;
		emitter << core::yaml::Key << "width" << core::yaml::Value << line.width;
		emitter << core::yaml::Key << "points" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const auto& point: line.points) emitter << point.x() << point.y();
		emitter << core::yaml::EndSeq;
		emitter << core::yaml::EndMap;
	}
	emitter << core::yaml::EndSeq;
	emitter << core::yaml::Key << "autoRange" << core::yaml::Value << autoRange;
	emitter << core::yaml::Key << "xRange" << core::yaml::Value << xRange;
	emitter << core::yaml::Key << "yRange" << core::yaml::Value << yRange;
	emitter << core::yaml::Key << "xTicks" << core::yaml::Value << xTicks;
	emitter << core::yaml::Key << "yTicks" << core::yaml::Value << yTicks;
	emitter << core::yaml::Key << "xLabel" << core::yaml::Value << xLabel;
	emitter << core::yaml::Key << "yLabel" << core::yaml::Value << yLabel;
	emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	emitter << core::yaml::Key << "showGrid" << core::yaml::Value << showGrid;
	emitter << core::yaml::Key << "showLegend" << core::yaml::Value << showLegend;
	emitter << core::yaml::Key << "maxPoints" << core::yaml::Value << maxPoints;
	emitter << core::yaml::Key << "backgroundColor" << core::yaml::Value << backgroundColor;
	emitter << core::yaml::Key << "axisColor" << core::yaml::Value << axisColor;
	emitter << core::yaml::Key << "gridColor" << core::yaml::Value << gridColor;
	emitter << core::yaml::Key << "textColor" << core::yaml::Value << textColor;
	utils::emitStyleRef(emitter, style);
	emitter << core::yaml::EndMap;
}

namespace {

template<typename Node, typename Value>
void readValue(const Node& iNode, const char* iKey, Value& oValue) {
	if (const auto field = iNode[iKey]; field)
		oValue = field.template as<Value>();
}

}// namespace

void UiPlot::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (const auto list = node["series"]; list && list.isSequence()) {
		series.clear();
		for (const auto item: list) {
			UiPlotSeries line;
			readValue(item, "name", line.name);
			readValue(item, "color", line.color);
			readValue(item, "width", line.width);
			if (const auto points = item["points"]; points && points.isSequence()) {
				std::vector<float> flat;
				for (const auto value: points) flat.push_back(value.as<float>());
				for (size_t i = 0; i + 1 < flat.size(); i += 2) line.points.emplace_back(flat[i], flat[i + 1]);
			}
			series.push_back(std::move(line));
		}
	}
	readValue(node, "autoRange", autoRange);
	readValue(node, "xRange", xRange);
	readValue(node, "yRange", yRange);
	readValue(node, "xTicks", xTicks);
	readValue(node, "yTicks", yTicks);
	readValue(node, "xLabel", xLabel);
	readValue(node, "yLabel", yLabel);
	readValue(node, "fontSize", fontSize);
	readValue(node, "showGrid", showGrid);
	readValue(node, "showLegend", showLegend);
	readValue(node, "maxPoints", maxPoints);
	readValue(node, "backgroundColor", backgroundColor);
	readValue(node, "axisColor", axisColor);
	readValue(node, "gridColor", gridColor);
	readValue(node, "textColor", textColor);
	utils::readStyleRef(node, style);
}

}// namespace owl::scene::component
