/**
 * @file PcgEvaluate.cpp
 * @author Silmaen
 * @date 28/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/pcg/PcgGraph.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace owl::scene::pcg {

namespace {

constexpr float g_maskThreshold = 0.5f;

// SplitMix64: the hash of every random stream, the same on every target.
constexpr auto mix(uint64_t iValue) -> uint64_t {
	iValue += 0x9e3779b97f4a7c15ull;
	iValue = (iValue ^ (iValue >> 30u)) * 0xbf58476d1ce4e5b9ull;
	iValue = (iValue ^ (iValue >> 27u)) * 0x94d049bb133111ebull;
	return iValue ^ (iValue >> 31u);
}

constexpr auto toUnit(const uint64_t iHash) -> float {
	return static_cast<float>(iHash >> 40u) / static_cast<float>(1u << 24u);
}

auto latticeValue(const uint64_t iSeed, const int64_t iX, const int64_t iY) -> float {
	return toUnit(mix(iSeed ^ mix(static_cast<uint64_t>(iX) ^ mix(static_cast<uint64_t>(iY)))));
}

// Value noise read along a row: the corners of a lattice cell are hashed once for all the points inside it.
class NoiseRow {
public:
	explicit NoiseRow(const uint64_t iSeed) : m_seed{iSeed} {}

	void start(const float iY) {
		const float floorY = std::floor(iY);
		const float frac = iY - floorY;
		m_cellY = static_cast<int64_t>(floorY);
		m_smoothY = frac * frac * (3.f - 2.f * frac);
		m_started = false;
	}

	auto at(const float iX) -> float {
		const float floorX = std::floor(iX);
		if (const auto cell = static_cast<int64_t>(floorX); !m_started || cell != m_cellX) {
			m_cellX = cell;
			m_started = true;
			m_corners = {latticeValue(m_seed, cell, m_cellY), latticeValue(m_seed, cell + 1, m_cellY),
						 latticeValue(m_seed, cell, m_cellY + 1), latticeValue(m_seed, cell + 1, m_cellY + 1)};
		}
		const float frac = iX - floorX;
		const float smooth = frac * frac * (3.f - 2.f * frac);
		return std::lerp(std::lerp(m_corners[0], m_corners[1], smooth), std::lerp(m_corners[2], m_corners[3], smooth),
						 m_smoothY);
	}

private:
	uint64_t m_seed;
	int64_t m_cellX = 0;
	int64_t m_cellY = 0;
	float m_smoothY = 0.f;
	bool m_started = false;
	std::array<float, 4> m_corners{};
};

auto toFloat(const std::string& iText, const float iFallback) -> float {
	float value = iFallback;
	if (std::from_chars(iText.data(), iText.data() + iText.size(), value).ec != std::errc{})
		return iFallback;
	return value;
}

auto toInt(const std::string& iText, const int64_t iFallback) -> int64_t {
	int64_t value = iFallback;
	if (const auto [end, error] = std::from_chars(iText.data(), iText.data() + iText.size(), value);
		error != std::errc{}) {
		const float asFloat = toFloat(iText, static_cast<float>(iFallback));
		return static_cast<int64_t>(asFloat);
	}
	return value;
}

auto isSolid(const Field& iField, const int64_t iX, const int64_t iY, const bool iOutside) -> bool {
	if (iX < 0 || iY < 0 || iX >= static_cast<int64_t>(iField.size.x()) || iY >= static_cast<int64_t>(iField.size.y()))
		return iOutside;
	return iField.get(static_cast<uint32_t>(iX), static_cast<uint32_t>(iY)) >= g_maskThreshold;
}

// Nodes that work cell by cell or draw cells at random: on a finer region they keep their result on the reference one.
auto isCellNode(const std::string_view iType) -> bool {
	static constexpr std::array<std::string_view, 8> g_types{"source.random",        "source.rooms",  "field.cellular",
															 "field.largest_region", "field.edge",    "points.scatter",
															 "points.filter",        "points.to_mask"};
	return std::ranges::contains(g_types, iType);
}

class Evaluator {
public:
	// With the result on the reference region, the evaluation is the one of a finer region.
	Evaluator(const Graph& iGraph, const Region& iRegion, Result& ioResult, const Result* iReference = nullptr)
		: m_graph{iGraph}, m_region{iRegion}, m_result{ioResult}, mp_reference{iReference} {
		if (mp_reference == nullptr)
			return;
		const auto ratio = [](const uint32_t iSize, const uint32_t iFrom) -> float {
			return iFrom > 1 ? static_cast<float>(iSize - 1) / static_cast<float>(iFrom - 1) : 1.f;
		};
		m_scale = {ratio(iRegion.size.x(), iReference->size.x()), ratio(iRegion.size.y(), iReference->size.y())};
	}

	auto run() -> bool {
		const auto order = sortNodes();
		if (!order)
			return false;
		std::map<core::UUID, size_t> readers;
		for (const auto& link: m_graph.links) ++readers[link.fromNode];
		for (const auto* node: *order) {
			m_result.values[node->id] = compute(*node);
			if (m_region.keepValues)
				continue;
			for (const auto& link: m_graph.links) {
				if (link.toNode == node->id && --readers[link.fromNode] == 0)
					m_result.values.erase(link.fromNode);
			}
		}
		std::vector<const GraphNode*> outputs;
		for (const auto& node: m_graph.nodes) {
			if (node.type.starts_with("output."))
				outputs.push_back(&node);
		}
		std::ranges::sort(outputs, [](const GraphNode* iLhs, const GraphNode* iRhs) -> bool {
			return std::tuple{iLhs->position[1], iLhs->position[0], static_cast<uint64_t>(iLhs->id)} <
				   std::tuple{iRhs->position[1], iRhs->position[0], static_cast<uint64_t>(iRhs->id)};
		});
		for (const auto* node: outputs) writeOutput(*node);
		return true;
	}

private:
	[[nodiscard]] auto emptyField() const -> Field {
		return {.size = m_region.size, .values = std::vector<float>(m_region.size.surface(), 0.f)};
	}

	[[nodiscard]] auto nodeSeed(const GraphNode& iNode) const -> uint64_t {
		const auto offset = static_cast<uint64_t>(toInt(Graph::getValue(iNode, "seed"), 0));
		return mix(m_region.seed ^ mix(static_cast<uint64_t>(iNode.id) ^ mix(offset)));
	}

	[[nodiscard]] auto number(const GraphNode& iNode, const std::string_view iParam) const -> float {
		return toFloat(Graph::getValue(iNode, iParam), 0.f);
	}

	[[nodiscard]] auto integer(const GraphNode& iNode, const std::string_view iParam) const -> int64_t {
		return toInt(Graph::getValue(iNode, iParam), 0);
	}

	auto input(const GraphNode& iNode, const std::string& iPin) -> std::optional<PinValue> {
		const auto link = std::ranges::find_if(m_graph.links, [&](const GraphLink& iLink) -> bool {
			return iLink.toNode == iNode.id && iLink.toPin == iPin;
		});
		if (link != m_graph.links.end()) {
			if (const auto values = m_result.values.find(link->fromNode); values != m_result.values.end()) {
				if (const auto found = values->second.find(link->fromPin); found != values->second.end())
					return found->second;
			}
		}
		m_result.warnings.push_back(std::format("Input '{}' of node {} ({}) is not linked.", iPin,
												static_cast<uint64_t>(iNode.id), iNode.type));
		return std::nullopt;
	}

	auto fieldInput(const GraphNode& iNode, const std::string& iPin) -> Field {
		if (auto value = input(iNode, iPin); value && std::holds_alternative<Field>(*value))
			return std::get<Field>(std::move(*value));
		return emptyField();
	}

	auto pointsInput(const GraphNode& iNode, const std::string& iPin) -> Points {
		if (auto value = input(iNode, iPin); value && std::holds_alternative<Points>(*value))
			return std::get<Points>(std::move(*value));
		return {};
	}

	// Kahn's order: every node after the nodes its inputs read, none when a node depends on itself.
	[[nodiscard]] auto sortNodes() const -> std::optional<std::vector<const GraphNode*>> {
		std::map<core::UUID, size_t> pending;
		for (const auto& node: m_graph.nodes) pending[node.id] = 0;
		for (const auto& link: m_graph.links) {
			if (pending.contains(link.fromNode) && pending.contains(link.toNode))
				++pending[link.toNode];
		}
		std::vector<const GraphNode*> order;
		order.reserve(m_graph.nodes.size());
		for (const auto& node: m_graph.nodes) {
			if (pending[node.id] == 0)
				order.push_back(&node);
		}
		for (size_t next = 0; next < order.size(); ++next) {
			for (const auto& link: m_graph.links) {
				if (link.fromNode != order[next]->id || !pending.contains(link.toNode))
					continue;
				if (--pending[link.toNode] == 0)
					order.push_back(m_graph.findNode(link.toNode));
			}
		}
		if (order.size() != m_graph.nodes.size()) {
			OWL_CORE_WARN("PcgGraph: {} nodes depend on themselves.", m_graph.nodes.size() - order.size())
			return std::nullopt;
		}
		return order;
	}

	// Column or row of a cell on the reference region: the first and the last cells of the two regions coincide.
	[[nodiscard]] auto toReference(const uint32_t iCell, const size_t iAxis) const -> float {
		return mp_reference == nullptr ? static_cast<float>(iCell) : static_cast<float>(iCell) / m_scale[iAxis];
	}

	// The result of a node on the reference region, its fields drawn out over this one, its points in their own cells.
	[[nodiscard]] auto fromReference(const GraphNode& iNode) const -> std::map<std::string, PinValue> {
		const auto found = mp_reference->values.find(iNode.id);
		if (found == mp_reference->values.end())
			return {};
		auto pins = found->second;
		for (auto& [name, value]: pins) {
			if (const auto* coarse = std::get_if<Field>(&value); coarse != nullptr)
				value = stretched(*coarse);
		}
		return pins;
	}

	[[nodiscard]] auto stretched(const Field& iCoarse) const -> Field {
		auto result = emptyField();
		const math::vec2ui last{iCoarse.size.x() - 1, iCoarse.size.y() - 1};
		for (uint32_t y = 0; y < m_region.size.y(); ++y) {
			const float row = toReference(y, 1);
			const auto top = std::min(static_cast<uint32_t>(row), last.y());
			const auto bottom = std::min(top + 1, last.y());
			for (uint32_t x = 0; x < m_region.size.x(); ++x) {
				const float column = toReference(x, 0);
				const auto left = std::min(static_cast<uint32_t>(column), last.x());
				const auto right = std::min(left + 1, last.x());
				const float across = column - static_cast<float>(left);
				result.values[static_cast<size_t>(y) * m_region.size.x() + x] =
						std::lerp(std::lerp(iCoarse.get(left, top), iCoarse.get(right, top), across),
								  std::lerp(iCoarse.get(left, bottom), iCoarse.get(right, bottom), across),
								  row - static_cast<float>(top));
			}
		}
		return result;
	}

	auto compute(const GraphNode& iNode) -> std::map<std::string, PinValue> {
		const auto& type = iNode.type;
		if (mp_reference != nullptr && isCellNode(type))
			return fromReference(iNode);
		if (type == "source.noise")
			return {{"Field", noise(iNode)}};
		if (type == "source.random") {
			auto result = emptyField();
			const auto seed = nodeSeed(iNode);
			for (uint32_t y = 0; y < m_region.size.y(); ++y) {
				for (uint32_t x = 0; x < m_region.size.x(); ++x)
					result.values[static_cast<size_t>(y) * m_region.size.x() + x] = latticeValue(seed, x, y);
			}
			return {{"Field", result}};
		}
		if (type == "source.constant") {
			auto result = emptyField();
			std::ranges::fill(result.values, number(iNode, "value"));
			return {{"Field", result}};
		}
		if (type == "source.gradient")
			return {{"Field", gradient(iNode)}};
		if (type == "field.threshold") {
			auto result = fieldInput(iNode, "Field");
			const float low = number(iNode, "min");
			const float high = number(iNode, "max");
			for (auto& value: result.values) value = value >= low && value <= high ? 1.f : 0.f;
			return {{"Mask", result}};
		}
		if (type == "field.combine")
			return {{"Field", combine(iNode)}};
		if (type == "field.invert") {
			auto result = fieldInput(iNode, "Field");
			for (auto& value: result.values) value = 1.f - value;
			return {{"Field", result}};
		}
		if (type == "field.blur")
			return {{"Field", mp_reference == nullptr
									  ? blur(fieldInput(iNode, "Field"), integer(iNode, "radius"))
									  : wideBlur(fieldInput(iNode, "Field"), integer(iNode, "radius"))}};
		if (type == "field.cellular")
			return {{"Mask", cellular(iNode)}};
		if (type == "source.rooms") {
			auto [mask, rooms] = roomsAndCorridors(iNode);
			return {{"Mask", std::move(mask)}, {"Rooms", std::move(rooms)}};
		}
		if (type == "field.largest_region")
			return {{"Mask", largestRegion(fieldInput(iNode, "Mask"))}};
		if (type == "field.edge")
			return {{"Mask", edge(iNode)}};
		if (type == "points.scatter")
			return {{"Points", scatter(iNode)}};
		if (type == "points.filter") {
			auto result = pointsInput(iNode, "Points");
			const auto filter = fieldInput(iNode, "Field");
			const float low = number(iNode, "min");
			const float high = number(iNode, "max");
			std::erase_if(result.cells, [&](const math::vec2ui& iCell) -> bool {
				const float value = filter.get(iCell.x(), iCell.y());
				return value < low || value > high;
			});
			return {{"Points", result}};
		}
		if (type == "points.to_mask")
			return {{"Mask", pointsToMask(pointsInput(iNode, "Points"), integer(iNode, "radius"))}};
		if (type == "points.craters")
			return {{"Field", craters(iNode)}};
		if (type == "output.tiles" || type == "output.erase")
			return {{"Mask", fieldInput(iNode, "Mask")}};
		if (type == "output.points")
			return {{"Points", pointsInput(iNode, "Points")}};
		if (type == "output.height")
			return {{"Height", fieldInput(iNode, "Height")}};
		m_result.warnings.push_back(
				std::format("Node {} has the unknown type '{}'.", static_cast<uint64_t>(iNode.id), type));
		return {};
	}

	[[nodiscard]] auto noise(const GraphNode& iNode) const -> Field {
		auto result = emptyField();
		const float scale = std::max(1.f, number(iNode, "scale"));
		const auto octaves = std::clamp<int64_t>(integer(iNode, "octaves"), 1, 8);
		const float persistence = std::clamp(number(iNode, "persistence"), 0.f, 1.f);
		const auto seed = nodeSeed(iNode);
		struct Octave {
			NoiseRow row;
			float amplitude;
			float frequency;
		};
		std::vector<Octave> layers;
		float weight = 0.f;
		float amplitude = 1.f;
		float frequency = 1.f / scale;
		const auto total = octaves + finerOctaves(scale, octaves);
		for (int64_t octave = 0; octave < total; ++octave) {
			layers.push_back({.row = NoiseRow{mix(seed + static_cast<uint64_t>(octave))},
							  .amplitude = amplitude,
							  .frequency = frequency});
			if (octave < octaves)
				weight += amplitude;
			amplitude *= persistence;
			frequency *= 2.f;
		}
		for (uint32_t y = 0; y < m_region.size.y(); ++y) {
			const float row = toReference(y, 1);
			for (auto& layer: layers) layer.row.start(row * layer.frequency);
			for (uint32_t x = 0; x < m_region.size.x(); ++x) {
				const float column = toReference(x, 0);
				float sum = 0.f;
				for (size_t octave = 0; octave < layers.size(); ++octave) {
					auto& layer = layers[octave];
					const float value = layer.row.at(column * layer.frequency);
					// An octave of a finer region adds its detail around the relief of the reference one.
					sum += layer.amplitude * (std::cmp_less(octave, octaves) ? value : value - 0.5f);
				}
				result.values[static_cast<size_t>(y) * m_region.size.x() + x] = weight > 0.f ? sum / weight : 0.f;
			}
		}
		return result;
	}

	// Octaves a finer region adds to a noise whose finest features already were the size of a reference cell or two.
	[[nodiscard]] auto finerOctaves(const float iScale, const int64_t iOctaves) const -> int64_t {
		const float finest = iScale / static_cast<float>(1u << static_cast<uint32_t>(iOctaves - 1));
		if (mp_reference == nullptr || finest > 2.f)
			return 0;
		return std::lround(std::floor(std::log2(std::min(m_scale[0], m_scale[1])) + 0.01f));
	}

	[[nodiscard]] auto gradient(const GraphNode& iNode) const -> Field {
		auto result = emptyField();
		const auto direction = Graph::getValue(iNode, "direction");
		const float width = static_cast<float>(std::max(1u, m_region.size.x() - 1));
		const float height = static_cast<float>(std::max(1u, m_region.size.y() - 1));
		for (uint32_t y = 0; y < m_region.size.y(); ++y) {
			for (uint32_t x = 0; x < m_region.size.x(); ++x) {
				const float u = static_cast<float>(x) / width;
				const float v = static_cast<float>(y) / height;
				float value = u;
				if (direction == "vertical")
					value = v;
				else if (direction == "radial")
					value = std::min(1.f, std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)) * 2.f);
				result.values[static_cast<size_t>(y) * m_region.size.x() + x] = value;
			}
		}
		return result;
	}

	auto combine(const GraphNode& iNode) -> Field {
		auto result = fieldInput(iNode, "A");
		const auto other = fieldInput(iNode, "B");
		const auto operation = Graph::getValue(iNode, "operation");
		for (size_t i = 0; i < result.values.size() && i < other.values.size(); ++i) {
			auto& value = result.values[i];
			const float rhs = other.values[i];
			if (operation == "add")
				value += rhs;
			else if (operation == "subtract")
				value -= rhs;
			else if (operation == "multiply")
				value *= rhs;
			else if (operation == "min")
				value = std::min(value, rhs);
			else if (operation == "max")
				value = std::max(value, rhs);
			else
				value = (value + rhs) * 0.5f;
		}
		return result;
	}

	[[nodiscard]] auto blur(const Field& iField, const int64_t iRadius) const -> Field {
		auto result = emptyField();
		const auto radius = std::clamp<int64_t>(iRadius, 1, 16);
		const auto width = static_cast<int64_t>(m_region.size.x());
		const auto height = static_cast<int64_t>(m_region.size.y());
		for (int64_t y = 0; y < height; ++y) {
			for (int64_t x = 0; x < width; ++x) {
				float sum = 0.f;
				uint32_t count = 0;
				for (int64_t dy = -radius; dy <= radius; ++dy) {
					for (int64_t dx = -radius; dx <= radius; ++dx) {
						if (x + dx < 0 || y + dy < 0 || x + dx >= width || y + dy >= height)
							continue;
						sum += iField.get(static_cast<uint32_t>(x + dx), static_cast<uint32_t>(y + dy));
						++count;
					}
				}
				result.values[static_cast<size_t>(y * width + x)] = count > 0 ? sum / static_cast<float>(count) : 0.f;
			}
		}
		return result;
	}

	// The blur of a finer region, its square as wide on the ground: rows then columns of running sums, whatever the radius.
	[[nodiscard]] auto wideBlur(Field iField, const int64_t iRadius) const -> Field {
		const auto radius = static_cast<float>(std::clamp<int64_t>(iRadius, 1, 16));
		const auto width = static_cast<size_t>(m_region.size.x());
		const auto height = static_cast<size_t>(m_region.size.y());
		const auto pass = [&iField](const size_t iFirst, const size_t iStep, const size_t iCount, const size_t iHalf,
									std::vector<double>& ioSums) -> void {
			ioSums.assign(iCount + 1, 0.0);
			for (size_t i = 0; i < iCount; ++i)
				ioSums[i + 1] = ioSums[i] + static_cast<double>(iField.values[iFirst + i * iStep]);
			for (size_t i = 0; i < iCount; ++i) {
				const size_t from = i > iHalf ? i - iHalf : 0;
				const size_t to = std::min(i + iHalf + 1, iCount);
				iField.values[iFirst + i * iStep] =
						static_cast<float>((ioSums[to] - ioSums[from]) / static_cast<double>(to - from));
			}
		};
		const auto halfOf = [radius](const float iScale) -> size_t {
			return static_cast<size_t>(std::lround((radius + 0.5f) * iScale - 0.5f));
		};
		std::vector<double> sums;
		for (size_t y = 0; y < height; ++y) pass(y * width, 1, width, halfOf(m_scale[0]), sums);
		for (size_t x = 0; x < width; ++x) pass(x, width, height, halfOf(m_scale[1]), sums);
		return iField;
	}

	auto cellular(const GraphNode& iNode) -> Field {
		auto current = fieldInput(iNode, "Mask");
		const auto iterations = std::clamp<int64_t>(integer(iNode, "iterations"), 0, 16);
		const auto birth = integer(iNode, "birth");
		const auto survival = integer(iNode, "survival");
		const bool solidEdges = Graph::getValue(iNode, "edges") != "open";
		for (auto& value: current.values) value = value >= g_maskThreshold ? 1.f : 0.f;
		for (int64_t step = 0; step < iterations; ++step) {
			auto next = current;
			for (uint32_t y = 0; y < m_region.size.y(); ++y) {
				for (uint32_t x = 0; x < m_region.size.x(); ++x) {
					int64_t count = 0;
					for (int64_t dy = -1; dy <= 1; ++dy) {
						for (int64_t dx = -1; dx <= 1; ++dx) {
							if ((dx != 0 || dy != 0) && isSolid(current, x + dx, y + dy, solidEdges))
								++count;
						}
					}
					const bool alive = isSolid(current, x, y, solidEdges) ? count >= survival : count >= birth;
					next.values[static_cast<size_t>(y) * m_region.size.x() + x] = alive ? 1.f : 0.f;
				}
			}
			current = std::move(next);
		}
		return current;
	}

	// Rooms placed at random without overlap, each joined to the nearest room placed before it by an L corridor.
	[[nodiscard]] auto roomsAndCorridors(const GraphNode& iNode) const -> std::pair<Field, Points> {
		struct Room {
			int64_t x, y, width, height;
		};
		auto mask = emptyField();
		Points centres;
		const auto width = static_cast<int64_t>(m_region.size.x());
		const auto height = static_cast<int64_t>(m_region.size.y());
		const auto count = std::clamp<int64_t>(integer(iNode, "count"), 1, 64);
		const auto minSize = std::clamp<int64_t>(integer(iNode, "min_size"), 2, 32);
		const auto maxSize = std::max(minSize, std::clamp<int64_t>(integer(iNode, "max_size"), 2, 64));
		const auto corridor = std::clamp<int64_t>(integer(iNode, "corridor"), 1, 4);
		uint64_t state = nodeSeed(iNode);
		const auto roll = [&state](const int64_t iLow, const int64_t iHigh) -> int64_t {
			state = mix(state);
			return iLow + static_cast<int64_t>(state % static_cast<uint64_t>(iHigh - iLow + 1));
		};
		const auto carve = [&](const int64_t iX, const int64_t iY) -> void {
			if (iX >= 1 && iY >= 1 && iX < width - 1 && iY < height - 1)
				mask.values[static_cast<size_t>(iY * width + iX)] = 1.f;
		};
		std::vector<Room> rooms;
		// A room keeps one cell of wall to the edge of the region and to the other rooms.
		for (int64_t attempt = 0; attempt < count * 16 && std::cmp_less(rooms.size(), count); ++attempt) {
			const auto roomWidth = roll(minSize, maxSize);
			const auto roomHeight = roll(minSize, maxSize);
			if (roomWidth > width - 2 || roomHeight > height - 2)
				continue;
			const Room room{.x = roll(1, width - 1 - roomWidth),
							.y = roll(1, height - 1 - roomHeight),
							.width = roomWidth,
							.height = roomHeight};
			if (std::ranges::any_of(rooms, [&room](const Room& iOther) -> bool {
					return room.x <= iOther.x + iOther.width && iOther.x <= room.x + room.width &&
						   room.y <= iOther.y + iOther.height && iOther.y <= room.y + room.height;
				}))
				continue;
			for (int64_t y = room.y; y < room.y + room.height; ++y)
				for (int64_t x = room.x; x < room.x + room.width; ++x) carve(x, y);
			const int64_t centreX = room.x + room.width / 2;
			const int64_t centreY = room.y + room.height / 2;
			if (!rooms.empty()) {
				const auto nearest = std::ranges::min_element(rooms, {}, [&](const Room& iOther) -> int64_t {
					const int64_t dx = iOther.x + iOther.width / 2 - centreX;
					const int64_t dy = iOther.y + iOther.height / 2 - centreY;
					return dx * dx + dy * dy;
				});
				const int64_t toX = nearest->x + nearest->width / 2;
				const int64_t toY = nearest->y + nearest->height / 2;
				const bool horizontalFirst = roll(0, 1) == 0;
				const int64_t bendX = horizontalFirst ? toX : centreX;
				const int64_t bendY = horizontalFirst ? centreY : toY;
				for (int64_t side = 0; side < corridor; ++side) {
					for (int64_t x = std::min(centreX, toX); x <= std::max(centreX, toX); ++x) carve(x, bendY + side);
					for (int64_t y = std::min(centreY, toY); y <= std::max(centreY, toY); ++y) carve(bendX + side, y);
				}
			}
			rooms.push_back(room);
			centres.cells.emplace_back(static_cast<uint32_t>(centreX), static_cast<uint32_t>(centreY));
		}
		return {std::move(mask), std::move(centres)};
	}

	// Flood fill over the four side neighbours; the first largest part found is kept.
	[[nodiscard]] auto largestRegion(const Field& iMask) const -> Field {
		const auto width = m_region.size.x();
		const auto cells = static_cast<size_t>(m_region.size.surface());
		std::vector<int32_t> part(cells, -1);
		std::vector<size_t> sizes;
		std::vector<size_t> stack;
		for (size_t start = 0; start < cells; ++start) {
			if (part[start] >= 0 || start >= iMask.values.size() || iMask.values[start] < g_maskThreshold)
				continue;
			const auto id = static_cast<int32_t>(sizes.size());
			sizes.push_back(0);
			stack.push_back(start);
			part[start] = id;
			while (!stack.empty()) {
				const auto cell = stack.back();
				stack.pop_back();
				++sizes.back();
				const auto x = cell % width;
				const auto y = cell / width;
				for (const auto& [dx, dy]: {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
					const auto nx = static_cast<int64_t>(x) + dx;
					const auto ny = static_cast<int64_t>(y) + dy;
					if (nx < 0 || ny < 0 || nx >= static_cast<int64_t>(width) ||
						ny >= static_cast<int64_t>(m_region.size.y()))
						continue;
					const auto next = static_cast<size_t>(ny) * width + static_cast<size_t>(nx);
					if (part[next] >= 0 || iMask.values[next] < g_maskThreshold)
						continue;
					part[next] = id;
					stack.push_back(next);
				}
			}
		}
		auto result = emptyField();
		if (sizes.empty())
			return result;
		const auto kept = static_cast<int32_t>(std::ranges::max_element(sizes) - sizes.begin());
		for (size_t i = 0; i < cells; ++i) result.values[i] = part[i] == kept ? 1.f : 0.f;
		return result;
	}

	auto edge(const GraphNode& iNode) -> Field {
		const auto mask = fieldInput(iNode, "Mask");
		const bool diagonals = Graph::getValue(iNode, "neighbours") != "4";
		auto result = emptyField();
		for (uint32_t y = 0; y < m_region.size.y(); ++y) {
			for (uint32_t x = 0; x < m_region.size.x(); ++x) {
				if (!isSolid(mask, x, y, false))
					continue;
				bool border = false;
				for (int64_t dy = -1; dy <= 1 && !border; ++dy) {
					for (int64_t dx = -1; dx <= 1 && !border; ++dx) {
						if ((dx == 0 && dy == 0) || (!diagonals && dx != 0 && dy != 0))
							continue;
						border = !isSolid(mask, x + dx, y + dy, false);
					}
				}
				result.values[static_cast<size_t>(y) * m_region.size.x() + x] = border ? 1.f : 0.f;
			}
		}
		return result;
	}

	auto scatter(const GraphNode& iNode) -> Points {
		const auto mask = fieldInput(iNode, "Mask");
		std::vector<math::vec2ui> candidates;
		for (uint32_t y = 0; y < m_region.size.y(); ++y) {
			for (uint32_t x = 0; x < m_region.size.x(); ++x) {
				if (mask.get(x, y) >= g_maskThreshold)
					candidates.emplace_back(x, y);
			}
		}
		uint64_t state = nodeSeed(iNode);
		for (size_t i = candidates.size(); i > 1; --i) {
			state = mix(state);
			std::swap(candidates[i - 1], candidates[static_cast<size_t>(state % i)]);
		}
		const float density = std::clamp(number(iNode, "density"), 0.f, 1.f);
		const auto tries = static_cast<size_t>(std::lround(density * static_cast<float>(candidates.size())));
		const auto spacing = std::clamp<int64_t>(integer(iNode, "spacing"), 0, 64);
		std::vector<bool> blocked(m_region.size.surface(), false);
		Points result;
		for (size_t i = 0; i < tries; ++i) {
			const auto& cell = candidates[i];
			if (blocked[static_cast<size_t>(cell.y()) * m_region.size.x() + cell.x()])
				continue;
			result.cells.push_back(cell);
			for (int64_t dy = 1 - spacing; dy < spacing; ++dy) {
				for (int64_t dx = 1 - spacing; dx < spacing; ++dx) {
					const int64_t x = cell.x() + dx;
					const int64_t y = cell.y() + dy;
					if (dx * dx + dy * dy >= spacing * spacing || x < 0 || y < 0 ||
						x >= static_cast<int64_t>(m_region.size.x()) || y >= static_cast<int64_t>(m_region.size.y()))
						continue;
					blocked[static_cast<size_t>(y) * m_region.size.x() + static_cast<size_t>(x)] = true;
				}
			}
		}
		return result;
	}

	[[nodiscard]] auto pointsToMask(const Points& iPoints, const int64_t iRadius) const -> Field {
		auto result = emptyField();
		const auto radius = std::clamp<int64_t>(iRadius, 0, 16);
		for (const auto& cell: iPoints.cells) {
			for (int64_t dy = -radius; dy <= radius; ++dy) {
				for (int64_t dx = -radius; dx <= radius; ++dx) {
					const int64_t x = cell.x() + dx;
					const int64_t y = cell.y() + dy;
					if (x < 0 || y < 0 || x >= static_cast<int64_t>(m_region.size.x()) ||
						y >= static_cast<int64_t>(m_region.size.y()))
						continue;
					result.values[static_cast<size_t>(y) * m_region.size.x() + static_cast<size_t>(x)] = 1.f;
				}
			}
		}
		return result;
	}

	// Radius of a crater drawn from a power law of the exponent on [min, max] (uniform for 0), by inverse sampling.
	[[nodiscard]] static auto craterRadius(const float iUnit, const float iMin, const float iMax, const float iSlope)
			-> float {
		if (iSlope <= 0.f || iMax <= iMin)
			return std::lerp(iMin, iMax, iUnit);
		const float low = std::pow(iMin, -iSlope);
		const float high = std::pow(iMax, -iSlope);
		return std::clamp(std::pow(std::lerp(low, high, iUnit), -1.f / iSlope), iMin, iMax);
	}

	// Each crater adds its relief over its footprint only: -depth at the centre up to the rim crest, then ejecta.
	auto craters(const GraphNode& iNode) -> Field {
		const auto centres = pointsInput(iNode, "Points");
		auto result = fieldInput(iNode, "Field");
		const float minRadius = std::clamp(number(iNode, "min_radius"), 0.5f, 256.f);
		const float maxRadius = std::max(minRadius, std::clamp(number(iNode, "max_radius"), 0.5f, 256.f));
		const float slope = std::clamp(number(iNode, "slope"), 0.f, 4.f);
		const float depth = std::clamp(number(iNode, "depth"), 0.f, 1.f);
		const float rim = std::clamp(number(iNode, "rim"), 0.f, 1.f);
		const float ejecta = std::clamp(number(iNode, "ejecta"), 0.f, 4.f);
		const auto width = static_cast<int64_t>(m_region.size.x());
		const auto height = static_cast<int64_t>(m_region.size.y());
		const auto seed = nodeSeed(iNode);
		for (size_t index = 0; index < centres.cells.size(); ++index) {
			const auto& cell = centres.cells[index];
			// The radius in cells of the reference region, stretched with the region.
			const float drawn =
					craterRadius(toUnit(mix(seed ^ mix(static_cast<uint64_t>(index)))), minRadius, maxRadius, slope);
			const float radius = drawn * std::min(m_scale[0], m_scale[1]);
			const float bowl = depth * drawn / maxRadius;
			const float crest = rim * bowl;
			const float reach = radius * (1.f + ejecta);
			const float centreX = static_cast<float>(cell.x()) * m_scale[0] + 0.5f;
			const float centreY = static_cast<float>(cell.y()) * m_scale[1] + 0.5f;
			const auto fromX = std::max<int64_t>(0, static_cast<int64_t>(std::floor(centreX - reach)));
			const auto toX = std::min<int64_t>(width - 1, static_cast<int64_t>(std::ceil(centreX + reach)));
			const auto fromY = std::max<int64_t>(0, static_cast<int64_t>(std::floor(centreY - reach)));
			const auto toY = std::min<int64_t>(height - 1, static_cast<int64_t>(std::ceil(centreY + reach)));
			for (int64_t y = fromY; y <= toY; ++y) {
				for (int64_t x = fromX; x <= toX; ++x) {
					const float dx = static_cast<float>(x) + 0.5f - centreX;
					const float dy = static_cast<float>(y) + 0.5f - centreY;
					const float distance = std::sqrt(dx * dx + dy * dy);
					if (distance >= reach)
						continue;
					const float t = distance / radius;
					float relief = 0.f;
					if (t < 1.f) {
						relief = -bowl + (bowl + crest) * t * t;
					} else {
						// Ejecta thin out as the cube of the distance and vanish at their reach.
						const float fade = 1.f - (t - 1.f) / ejecta;
						relief = crest * fade * fade / (t * t * t);
					}
					result.values[static_cast<size_t>(y * width + x)] += relief;
				}
			}
		}
		return result;
	}

	void writeOutput(const GraphNode& iNode) {
		const auto values = m_result.values.find(iNode.id);
		if (values == m_result.values.end())
			return;
		if (iNode.type == "output.height") {
			if (const auto pin = values->second.find("Height"); pin != values->second.end())
				if (const auto* heights = std::get_if<Field>(&pin->second); heights != nullptr)
					m_result.height = *heights;
			return;
		}
		const bool erase = iNode.type == "output.erase";
		const auto tile =
				erase ? int32_t{-1} : static_cast<int32_t>(std::clamp<int64_t>(integer(iNode, "tile"), 0, 65535));
		for (const auto& [pin, value]: values->second) {
			if (const auto* mask = std::get_if<Field>(&value); mask != nullptr) {
				for (size_t i = 0; i < mask->values.size() && i < m_result.tiles.size(); ++i) {
					if (mask->values[i] >= g_maskThreshold)
						m_result.tiles[i] = tile;
				}
			} else if (const auto* cells = std::get_if<Points>(&value); cells != nullptr) {
				for (const auto& cell: cells->cells) {
					const auto x = static_cast<size_t>(std::lround(static_cast<float>(cell.x()) * m_scale[0]));
					const auto y = static_cast<size_t>(std::lround(static_cast<float>(cell.y()) * m_scale[1]));
					m_result.tiles[y * m_region.size.x() + x] = tile;
				}
			}
		}
	}

	const Graph& m_graph;
	Region m_region;
	Result& m_result;
	// The result on the reference region, null when the region is its own reference.
	const Result* mp_reference = nullptr;
	// Cells of the region for one of the reference, along each axis.
	std::array<float, 2> m_scale{1.f, 1.f};
};

// Evaluate over a region, from the result on its reference region when it is a finer one.
auto evaluateRegion(const Graph& iGraph, const Region& iRegion, const Result* iReference)
		-> expected<Result, PcgError> {
	Result result{.size = iRegion.size,
				  .tiles = std::vector<int32_t>(iRegion.size.surface(), g_UntouchedTile),
				  .values = {},
				  .warnings = {},
				  .height = {}};
	if (Evaluator evaluator{iGraph, iRegion, result, iReference}; !evaluator.run()) {
		OWL_CORE_WARN("PcgGraph: The graph has a cycle, nothing generated.")
		return unexpected{PcgError::Cycle};
	}
	return result;
}

}// namespace

auto evaluate(const Graph& iGraph, const Region& iRegion) -> expected<Result, PcgError> {
	OWL_PROFILE_FUNCTION()

	if (iRegion.size.surface() == 0) {
		OWL_CORE_WARN("PcgGraph: The region to generate has no cell.")
		return unexpected{PcgError::EmptyRegion};
	}
	const math::vec2ui reference{std::min(iRegion.reference.x(), iRegion.size.x()),
								 std::min(iRegion.reference.y(), iRegion.size.y())};
	if (reference.surface() == 0 || reference == iRegion.size)
		return evaluateRegion(iGraph, iRegion, nullptr);
	const auto coarse = evaluateRegion(iGraph, {.size = reference, .seed = iRegion.seed}, nullptr);
	if (!coarse)
		return unexpected{coarse.error()};
	return evaluateRegion(iGraph, iRegion, &*coarse);
}

}// namespace owl::scene::pcg
