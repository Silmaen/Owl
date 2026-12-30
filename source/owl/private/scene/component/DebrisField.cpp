/**
 * @file DebrisField.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/DebrisField.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "math/YamlSerializers.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene::component {

namespace {

constexpr double g_twoPi = 2.0 * std::numbers::pi;

// The random sequence of a cell (SplitMix64): the same numbers on every machine.
struct CellRandom {
	uint64_t state = 0;

	auto next() -> uint64_t {
		uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
		z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31u);
	}

	auto uniform() -> double { return static_cast<double>(next() >> 11u) * 0x1.0p-53; }
};

auto finiteOr(const double iValue, const double iFallback) -> double {
	return std::isfinite(iValue) ? iValue : iFallback;
}

auto finiteOr(const float iValue, const float iFallback) -> float { return std::isfinite(iValue) ? iValue : iFallback; }

auto rowCount(const DebrisField& iField) -> int32_t {
	return std::max(1, static_cast<int32_t>(std::ceil((iField.outerRadius - iField.innerRadius) /
													  static_cast<double>(iField.cellSize))));
}

auto rowRadius(const DebrisField& iField, const int32_t iRow) -> double {
	return iField.innerRadius + (static_cast<double>(iRow) + 0.5) * static_cast<double>(iField.cellSize);
}

auto sectorCount(const DebrisField& iField, const int32_t iRow) -> int32_t {
	const double sectors = std::ceil(g_twoPi * rowRadius(iField, iRow) / static_cast<double>(iField.cellSize));
	return static_cast<int32_t>(std::clamp(sectors, 1.0, 1e9));
}

auto layerCount(const DebrisField& iField) -> int32_t {
	return std::max(1, static_cast<int32_t>(std::ceil(iField.thickness / iField.cellSize)));
}

// The density of a ring across its width, from the profile sampled linearly.
auto profileAt(const DebrisField& iField, const double iRadius) -> double {
	if (iField.profile.empty())
		return 1.0;
	if (iField.profile.size() == 1)
		return static_cast<double>(iField.profile.front());
	const double span = std::max(iField.outerRadius - iField.innerRadius, 1e-9);
	const double at = std::clamp((iRadius - iField.innerRadius) / span, 0.0, 1.0) *
					  static_cast<double>(iField.profile.size() - 1);
	const auto low = static_cast<size_t>(std::floor(at));
	const size_t high = std::min(low + 1, iField.profile.size() - 1);
	const double blend = at - static_cast<double>(low);
	return static_cast<double>(iField.profile[low]) * (1.0 - blend) + static_cast<double>(iField.profile[high]) * blend;
}

auto isInside(const DebrisField& iField, const math::vec3d& iPoint) -> bool {
	switch (iField.shape) {
		case DebrisField::Shape::Ring:
			{
				const double radius = std::hypot(iPoint.x(), iPoint.z());
				return radius >= iField.innerRadius && radius <= iField.outerRadius &&
					   std::abs(iPoint.y()) <= static_cast<double>(iField.thickness) * 0.5;
			}
		case DebrisField::Shape::Box:
			return std::abs(iPoint.x()) <= static_cast<double>(iField.size.x()) * 0.5 &&
				   std::abs(iPoint.y()) <= static_cast<double>(iField.size.y()) * 0.5 &&
				   std::abs(iPoint.z()) <= static_cast<double>(iField.size.z()) * 0.5;
		case DebrisField::Shape::Sphere:
			{
				const double radius = iPoint.norm();
				return radius >= iField.innerRadius && radius <= iField.outerRadius;
			}
	}
	return false;
}

// The scale drawn from a power law between the smallest and the largest scale.
auto scaleOf(const DebrisField& iField, const double iUniform) -> float {
	const auto low = static_cast<double>(iField.minScale);
	const auto high = static_cast<double>(iField.maxScale);
	const double exponent = 1.0 - static_cast<double>(iField.sizeExponent);
	if (high <= low)
		return iField.minScale;
	if (std::abs(exponent) < 1e-6)
		return static_cast<float>(low * std::pow(high / low, iUniform));
	const double a = std::pow(low, exponent);
	const double b = std::pow(high, exponent);
	return static_cast<float>(std::pow(a + (b - a) * iUniform, 1.0 / exponent));
}

// The wave of the wakes at a place of a ring, from -1 between two wakes to 1 on one.
auto wakeWave(const DebrisField& iField, const double iRadius, const double iAngle) -> double {
	const double tilt = static_cast<double>(iField.wakeTilt) * g_twoPi / 360.0;
	const double across = (iRadius - iField.innerRadius) * std::cos(tilt) - iRadius * iAngle * std::sin(tilt);
	return std::cos(g_twoPi * across / iField.wakeLength);
}

// A uniform random rotation (Shoemake).
auto rotationOf(CellRandom& ioRandom) -> math::vec4f {
	const double u1 = ioRandom.uniform();
	const double u2 = ioRandom.uniform() * g_twoPi;
	const double u3 = ioRandom.uniform() * g_twoPi;
	const double a = std::sqrt(1.0 - u1);
	const double b = std::sqrt(u1);
	return {static_cast<float>(a * std::sin(u2)), static_cast<float>(a * std::cos(u2)),
			static_cast<float>(b * std::sin(u3)), static_cast<float>(b * std::cos(u3))};
}

void selectRing(const DebrisField& iField, const math::vec3d& iEye, const double iParameter, const double iSeconds,
				std::vector<DebrisCellKey>& oCells) {
	const auto cell = static_cast<double>(iField.cellSize);
	const double reach = static_cast<double>(iField.distance) + cell;
	const double eyeRadius = std::hypot(iEye.x(), iEye.z());
	const double eyeAngle = std::atan2(iEye.z(), iEye.x());
	const int32_t rows = rowCount(iField);
	const int32_t layers = layerCount(iField);
	const double bottom = -static_cast<double>(iField.thickness) * 0.5;
	const auto firstRow = static_cast<int32_t>(std::floor((eyeRadius - reach - iField.innerRadius) / cell));
	const auto lastRow = static_cast<int32_t>(std::floor((eyeRadius + reach - iField.innerRadius) / cell));
	const auto firstLayer = static_cast<int32_t>(std::floor((iEye.y() - reach - bottom) / cell));
	const auto lastLayer = static_cast<int32_t>(std::floor((iEye.y() + reach - bottom) / cell));
	for (int32_t row = std::max(firstRow, 0); row <= std::min(lastRow, rows - 1); ++row) {
		const double radius = rowRadius(iField, row);
		const int32_t sectors = sectorCount(iField, row);
		const double step = g_twoPi / static_cast<double>(sectors);
		const double turn = getDebrisTurn(iField, {.a = row, .b = 0, .c = 0}, iParameter, iSeconds);
		const double span = std::min(reach / radius, std::numbers::pi);
		const double relative = eyeAngle - turn;
		const auto from = static_cast<int64_t>(std::floor((relative - span) / step));
		const auto to = static_cast<int64_t>(std::floor((relative + span) / step));
		const int64_t count = std::min<int64_t>(to - from + 1, sectors);
		for (int64_t offset = 0; offset < count; ++offset) {
			const auto sector = static_cast<int32_t>(((from + offset) % sectors + sectors) % sectors);
			const double angle = (static_cast<double>(sector) + 0.5) * step + turn;
			const math::vec3d middle{radius * std::cos(angle), 0.0, radius * std::sin(angle)};
			for (int32_t layer = std::max(firstLayer, 0); layer <= std::min(lastLayer, layers - 1); ++layer) {
				const math::vec3d centre{middle.x(), bottom + (static_cast<double>(layer) + 0.5) * cell, middle.z()};
				if ((centre - iEye).norm() <= reach)
					oCells.push_back({.a = row, .b = sector, .c = layer});
			}
		}
	}
}

void selectGrid(const DebrisField& iField, const math::vec3d& iEye, std::vector<DebrisCellKey>& oCells) {
	const auto cell = static_cast<double>(iField.cellSize);
	const double reach = static_cast<double>(iField.distance) + cell;
	const double extent =
			iField.shape == DebrisField::Shape::Box
					? 0.5 * static_cast<double>(std::max({iField.size.x(), iField.size.y(), iField.size.z()}))
					: iField.outerRadius;
	const auto index = [cell](const double iValue) -> int32_t {
		return static_cast<int32_t>(std::clamp(std::floor(iValue / cell), -1e9, 1e9));
	};
	const int32_t lowest = index(-extent);
	const int32_t highest = index(extent);
	const auto range = [&](const double iAt) -> std::pair<int32_t, int32_t> {
		return {std::max(index(iAt - reach), lowest), std::min(index(iAt + reach), highest)};
	};
	const auto [x0, x1] = range(iEye.x());
	const auto [y0, y1] = range(iEye.y());
	const auto [z0, z1] = range(iEye.z());
	for (int32_t x = x0; x <= x1; ++x)
		for (int32_t y = y0; y <= y1; ++y)
			for (int32_t z = z0; z <= z1; ++z) {
				const math::vec3d centre{(static_cast<double>(x) + 0.5) * cell, (static_cast<double>(y) + 0.5) * cell,
										 (static_cast<double>(z) + 0.5) * cell};
				if ((centre - iEye).norm() <= reach)
					oCells.push_back({.a = x, .b = y, .c = z});
			}
}

}// namespace

auto DebrisField::clamped() const -> DebrisField {
	DebrisField out = *this;
	const DebrisField defaults;
	out.shape = magic_enum::enum_contains(shape) ? shape : defaults.shape;
	out.outerRadius = std::clamp(finiteOr(outerRadius, defaults.outerRadius), 1.0, 1e13);
	out.innerRadius = std::clamp(finiteOr(innerRadius, defaults.innerRadius), 0.0, out.outerRadius);
	out.thickness = std::clamp(finiteOr(thickness, defaults.thickness), 0.01f, 1e9f);
	for (size_t axis = 0; axis < 3; ++axis) out.size[axis] = std::clamp(finiteOr(size[axis], 1.f), 0.01f, 1e9f);
	if (out.profile.size() > g_debrisMaxProfile)
		out.profile.resize(g_debrisMaxProfile);
	for (auto& value: out.profile) value = std::clamp(finiteOr(value, 1.f), 0.f, 100.f);
	out.density = std::clamp(finiteOr(density, defaults.density), 0.f, 10.f);
	out.cellSize = std::clamp(finiteOr(cellSize, defaults.cellSize), 1.f, 1e7f);
	out.distance = std::clamp(finiteOr(distance, defaults.distance), 1.f, 1e8f);
	out.minScale = std::clamp(finiteOr(minScale, defaults.minScale), 0.001f, 1e6f);
	out.maxScale = std::clamp(finiteOr(maxScale, defaults.maxScale), out.minScale, 1e6f);
	out.sizeExponent = std::clamp(finiteOr(sizeExponent, defaults.sizeExponent), -10.f, 10.f);
	out.gravitationalParameter = std::max(finiteOr(gravitationalParameter, 0.0), 0.0);
	out.time = finiteOr(time, 0.0);
	out.wakeLength = std::clamp(finiteOr(wakeLength, 0.0), 0.0, 1e12);
	out.wakeTilt = std::clamp(finiteOr(wakeTilt, defaults.wakeTilt), -89.f, 89.f);
	out.wakeContrast = std::clamp(finiteOr(wakeContrast, 0.f), 0.f, 1.f);
	out.liftHeight = std::clamp(finiteOr(liftHeight, 0.f), -1e9f, 1e9f);
	out.liftWidth = std::clamp(finiteOr(liftWidth, defaults.liftWidth), 1.f, 1e12f);
	out.liftLength = std::clamp(finiteOr(liftLength, defaults.liftLength), 1.f, 1e12f);
	return out;
}

void DebrisField::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key();
	out << core::yaml::BeginMap;// DebrisField
	out << core::yaml::Key << "mesh" << core::yaml::Value << data::assets::toAssetReference(mesh);
	out << core::yaml::Key << "shape" << core::yaml::Value << std::string{magic_enum::enum_name(shape)};
	out << core::yaml::Key << "innerRadius" << core::yaml::Value << innerRadius;
	out << core::yaml::Key << "outerRadius" << core::yaml::Value << outerRadius;
	out << core::yaml::Key << "thickness" << core::yaml::Value << thickness;
	out << core::yaml::Key << "size" << core::yaml::Value << size;
	if (!profile.empty()) {
		out << core::yaml::Key << "profile" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq;
		for (const float value: profile) out << value;
		out << core::yaml::EndSeq;
	}
	out << core::yaml::Key << "density" << core::yaml::Value << density;
	out << core::yaml::Key << "cellSize" << core::yaml::Value << cellSize;
	out << core::yaml::Key << "distance" << core::yaml::Value << distance;
	out << core::yaml::Key << "minScale" << core::yaml::Value << minScale;
	out << core::yaml::Key << "maxScale" << core::yaml::Value << maxScale;
	out << core::yaml::Key << "sizeExponent" << core::yaml::Value << sizeExponent;
	out << core::yaml::Key << "seed" << core::yaml::Value << seed;
	out << core::yaml::Key << "orbit" << core::yaml::Value << orbit;
	out << core::yaml::Key << "gravitationalParameter" << core::yaml::Value << gravitationalParameter;
	if (ownClock) {
		out << core::yaml::Key << "ownClock" << core::yaml::Value << ownClock;
		out << core::yaml::Key << "time" << core::yaml::Value << time;
	}
	if (wakeLength > 0.0) {
		out << core::yaml::Key << "wakeLength" << core::yaml::Value << wakeLength;
		out << core::yaml::Key << "wakeTilt" << core::yaml::Value << wakeTilt;
		out << core::yaml::Key << "wakeContrast" << core::yaml::Value << wakeContrast;
	}
	if (liftEntity != core::UUID{0}) {
		out << core::yaml::Key << "liftEntity" << core::yaml::Value << static_cast<uint64_t>(liftEntity);
		out << core::yaml::Key << "liftHeight" << core::yaml::Value << liftHeight;
		out << core::yaml::Key << "liftWidth" << core::yaml::Value << liftWidth;
		out << core::yaml::Key << "liftLength" << core::yaml::Value << liftLength;
	}
	out << core::yaml::EndMap;// DebrisField
}

void DebrisField::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	if (node["mesh"])
		mesh = data::assets::toAssetPath(node["mesh"].as<std::string>());
	if (node["shape"])
		shape = magic_enum::enum_cast<Shape>(node["shape"].as<std::string>(), magic_enum::case_insensitive)
						.value_or(shape);
	innerRadius = node["innerRadius"].as<double>(innerRadius);
	outerRadius = node["outerRadius"].as<double>(outerRadius);
	thickness = node["thickness"].as<float>(thickness);
	if (node["size"])
		size = node["size"].as<math::vec3>();
	if (const auto read = node["profile"]; read.isSequence()) {
		profile.clear();
		for (const auto value: read) profile.push_back(value.as<float>());
	}
	density = node["density"].as<float>(density);
	cellSize = node["cellSize"].as<float>(cellSize);
	distance = node["distance"].as<float>(distance);
	minScale = node["minScale"].as<float>(minScale);
	maxScale = node["maxScale"].as<float>(maxScale);
	sizeExponent = node["sizeExponent"].as<float>(sizeExponent);
	seed = node["seed"].as<uint64_t>(seed);
	orbit = node["orbit"].as<bool>(orbit);
	gravitationalParameter = node["gravitationalParameter"].as<double>(gravitationalParameter);
	ownClock = node["ownClock"].as<bool>(ownClock);
	time = node["time"].as<double>(time);
	wakeLength = node["wakeLength"].as<double>(wakeLength);
	wakeTilt = node["wakeTilt"].as<float>(wakeTilt);
	wakeContrast = node["wakeContrast"].as<float>(wakeContrast);
	liftEntity = core::UUID{node["liftEntity"].as<uint64_t>(static_cast<uint64_t>(liftEntity))};
	liftHeight = node["liftHeight"].as<float>(liftHeight);
	liftWidth = node["liftWidth"].as<float>(liftWidth);
	liftLength = node["liftLength"].as<float>(liftLength);
	*this = clamped();
}

void DebrisClock::update(const double iTime, const uint64_t iTick) {
	const double time = finiteOr(iTime, 0.0);

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	const bool same = started && iTick == tick && time == current;
	OWL_DIAG_POP

	if (same)
		return;
	if (!started || iTick == tick) {
		previous = time;
		current = time;
		tick = iTick;
		started = true;
		return;
	}
	previous = current;
	current = time;
	tick = iTick;
}

auto DebrisClock::at(const double iAlpha) const -> double {
	const double alpha = std::isfinite(iAlpha) ? std::clamp(iAlpha, 0.0, 1.0) : 1.0;
	return previous + (current - previous) * alpha;
}

auto DebrisCellKey::packed() const -> uint64_t {
	// Three signed 21-bit indices: far past the cells a field draws around the eye.
	constexpr uint64_t mask = (uint64_t{1} << 21u) - 1;
	const auto bits = [](const int32_t iValue) -> uint64_t {
		return static_cast<uint64_t>(static_cast<int64_t>(iValue));
	};
	return (bits(a) & mask) << 42u | (bits(b) & mask) << 21u | (bits(c) & mask);
}

void selectDebrisCells(const DebrisField& iField, const math::vec3d& iEye, const double iParameter,
					   const double iSeconds, std::vector<DebrisCellKey>& oCells) {
	oCells.clear();
	const auto field = iField.clamped();
	if (field.density <= 0.f)
		return;
	if (field.shape == DebrisField::Shape::Ring)
		selectRing(field, iEye, iParameter, iSeconds, oCells);
	else
		selectGrid(field, iEye, oCells);
}

auto fillDebrisCell(const DebrisField& iField, const DebrisCellKey& iCell) -> std::vector<DebrisObject> {
	const auto field = iField.clamped();
	std::vector<DebrisObject> objects;
	if (field.density <= 0.f)
		return objects;
	CellRandom random{.state = field.seed ^ (iCell.packed() * 0xd6e8feb86659fd93ULL)};
	const auto cell = static_cast<double>(field.cellSize);
	const bool ring = field.shape == DebrisField::Shape::Ring;
	double volume = cell * cell * cell;
	double profile = 1.0;
	double step = 0.0;
	if (ring) {
		const double radius = rowRadius(field, iCell.a);
		step = g_twoPi / static_cast<double>(sectorCount(field, iCell.a));
		volume = cell * (radius * step) * cell;
		profile = profileAt(field, radius);
	}
	const bool wakes = ring && field.wakeLength > 0.0 && field.wakeContrast > 0.f;
	const double contrast = wakes ? static_cast<double>(field.wakeContrast) : 0.0;
	// With wakes, candidates are drawn at the densest and kept by the wake they fall in: the mean stays the same.
	const double expected = static_cast<double>(field.density) * volume * profile * (1.0 + contrast);
	auto count = static_cast<uint32_t>(std::min(expected, static_cast<double>(g_debrisMaxPerCell)));
	if (count < g_debrisMaxPerCell && random.uniform() < expected - static_cast<double>(count))
		++count;
	objects.reserve(count);
	const double bottom = -static_cast<double>(field.thickness) * 0.5;
	for (uint32_t index = 0; index < count; ++index) {
		// Every candidate draws the same numbers, kept or not, so the shape limits change no other object.
		const double u = random.uniform();
		const double v = random.uniform();
		const double w = random.uniform();
		const auto rotation = rotationOf(random);
		const float scale = scaleOf(field, random.uniform());
		const double keep = wakes ? random.uniform() : 0.0;
		math::vec3d position;
		if (ring) {
			const double radius = field.innerRadius + (static_cast<double>(iCell.a) + u) * cell;
			const double angle = (static_cast<double>(iCell.b) + v) * step;
			position = {radius * std::cos(angle), bottom + (static_cast<double>(iCell.c) + w) * cell,
						radius * std::sin(angle)};
			if (wakes && keep * (1.0 + contrast) > 1.0 + contrast * wakeWave(field, radius, angle))
				continue;
		} else {
			position = {(static_cast<double>(iCell.a) + u) * cell, (static_cast<double>(iCell.b) + v) * cell,
						(static_cast<double>(iCell.c) + w) * cell};
		}
		if (isInside(field, position))
			objects.push_back({.position = position, .rotation = rotation, .scale = scale});
	}
	return objects;
}

auto getDebrisTurn(const DebrisField& iField, const DebrisCellKey& iCell, const double iParameter,
				   const double iSeconds) -> double {
	if (iField.shape != DebrisField::Shape::Ring || !iField.orbit || !(iParameter > 0.0) || !std::isfinite(iSeconds))
		return 0.0;
	const double radius = std::max(rowRadius(iField.clamped(), iCell.a), 1.0);
	return std::fmod(std::sqrt(iParameter / (radius * radius * radius)) * iSeconds, g_twoPi);
}

auto getDebrisLift(const DebrisField& iField, const math::vec3d& iPoint, const math::vec3d& iMoon) -> double {
	if (iField.liftEntity == core::UUID{0} || !(std::abs(iField.liftHeight) > 0.f) ||
		iField.shape != DebrisField::Shape::Ring)
		return 0.0;
	const double radius = std::hypot(iPoint.x(), iPoint.z());
	const double moonRadius = std::hypot(iMoon.x(), iMoon.z());
	double angle = std::atan2(iPoint.z(), iPoint.x()) - std::atan2(iMoon.z(), iMoon.x());
	angle = std::remainder(angle, g_twoPi);
	const double across = (radius - moonRadius) / static_cast<double>(iField.liftWidth);
	const double along = radius * angle / static_cast<double>(iField.liftLength);
	return static_cast<double>(iField.liftHeight) * std::exp(-across * across - along * along);
}

}// namespace owl::scene::component
