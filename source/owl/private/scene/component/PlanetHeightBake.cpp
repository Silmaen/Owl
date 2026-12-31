/**
 * @file PlanetHeightBake.cpp
 * @author Silmaen
 * @date 27/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/Core.h"
#include "data/assets/AssetSearchPaths.h"
#include "scene/component/Planet.h"

#include <xxhash.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <iterator>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::scene::component {

namespace {

constexpr std::array<uint8_t, 4> g_magic{'O', 'W', 'L', 'H'};
// Raised when the bytes or the PCG evaluation change: every map baked before is then evaluated again.
constexpr uint32_t g_bakeVersion = 1;
constexpr size_t g_keySize = 32;
constexpr size_t g_headerSize = g_magic.size() + sizeof(uint32_t) + g_keySize + 2 * sizeof(uint32_t);

template<typename T>
void append(std::vector<uint8_t>& ioBytes, const T& iValue) {
	const auto offset = ioBytes.size();
	ioBytes.resize(offset + sizeof(T));
	std::memcpy(ioBytes.data() + offset, &iValue, sizeof(T));
}

template<typename T>
auto read(const std::span<const uint8_t> iBytes, const size_t iOffset) -> T {
	T value{};
	std::memcpy(&value, iBytes.data() + iOffset, sizeof(T));
	return value;
}

// The maps evaluated last, by key: an edited, undone or played planet does not evaluate its graph again.
class EvaluatedHeights {
public:
	[[nodiscard]] auto find(const std::string_view iKey) -> shared<const renderer::PlanetHeightMap> {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		const auto found = std::ranges::find(m_maps, iKey, &Entry::key);
		if (found == m_maps.end())
			return nullptr;
		std::rotate(m_maps.begin(), found, std::next(found));
		return m_maps.front().map;
	}

	void keep(const std::string& iKey, const renderer::PlanetHeightMap& iMap) {
		const auto bytes = bytesOf(iMap);
		if (iMap.empty() || bytes > g_maxBytes)
			return;
		auto map = mkShared<const renderer::PlanetHeightMap>(iMap);
		const std::scoped_lock<std::mutex> lock{m_mutex};
		if (std::ranges::contains(m_maps, iKey, &Entry::key))
			return;
		m_maps.insert(m_maps.begin(), Entry{.key = iKey, .map = std::move(map)});
		m_bytes += bytes;
		while (m_bytes > g_maxBytes) {
			m_bytes -= bytesOf(*m_maps.back().map);
			m_maps.pop_back();
		}
	}

private:
	struct Entry {
		std::string key;
		shared<const renderer::PlanetHeightMap> map;
	};

	static constexpr size_t g_maxBytes = size_t{64} * 1024 * 1024;

	static auto bytesOf(const renderer::PlanetHeightMap& iMap) -> size_t {
		return iMap.values.size() * sizeof(float) + iMap.packed.size() * sizeof(uint16_t);
	}

	std::mutex m_mutex;
	// The most recently used first.
	std::vector<Entry> m_maps;
	size_t m_bytes = 0;
};

auto evaluatedHeights() -> EvaluatedHeights& {
	static EvaluatedHeights heights;
	return heights;
}

}// namespace

auto getPlanetHeightsKey(const std::string_view iGraphText, const uint32_t iResolution, const uint64_t iSeed,
						 const bool iDistinctSides, const uint32_t iReferenceResolution) -> std::string {
	const uint32_t side = std::clamp(iResolution, Planet::minHeightResolution, Planet::maxHeightResolution);
	const uint32_t reference = Planet::getReferenceSide(iReferenceResolution, side);
	const auto settings = std::format("|{}|{}|{}{}{}", side, iSeed, g_bakeVersion, iDistinctSides ? "|sides" : "",
									  reference == side ? std::string{} : std::format("|reference {}", reference));
	XXH3_state_t* state = XXH3_createState();
	XXH3_128bits_reset(state);
	XXH3_128bits_update(state, iGraphText.data(), iGraphText.size());
	XXH3_128bits_update(state, settings.data(), settings.size());
	const auto hash = XXH3_128bits_digest(state);
	XXH3_freeState(state);
	return std::format("{:016x}{:016x}", hash.high64, hash.low64);
}

auto getBakedPlanetHeightsPath(const std::string_view iKey) -> std::string {
	return std::format("{}/{}.owlheights", g_bakedPlanetHeightsFolder, iKey);
}

auto encodePlanetHeights(const renderer::PlanetHeightMap& iMap, const std::string_view iKey) -> std::vector<uint8_t> {
	std::vector<uint8_t> bytes;
	bytes.reserve(g_headerSize + iMap.values.size() * sizeof(float) + iMap.packed.size() * sizeof(uint16_t));
	bytes.insert(bytes.end(), g_magic.begin(), g_magic.end());
	append(bytes, g_bakeVersion);
	std::array<char, g_keySize> key{};
	std::ranges::copy_n(iKey.begin(), static_cast<std::ptrdiff_t>(std::min(iKey.size(), g_keySize)), key.begin());
	bytes.insert(bytes.end(), key.begin(), key.end());
	append(bytes, iMap.size.x());
	append(bytes, iMap.size.y());
	// A packed map is written in its 16 bits: the size of the payload tells the two apart.
	for (const float value: iMap.values) append(bytes, value);
	for (const uint16_t value: iMap.packed) append(bytes, value);
	return bytes;
}

auto decodePlanetHeights(const std::span<const uint8_t> iBytes, const std::string_view iKey)
		-> std::optional<renderer::PlanetHeightMap> {
	if (iBytes.size() < g_headerSize || !std::ranges::equal(iBytes.first(g_magic.size()), g_magic))
		return std::nullopt;
	size_t offset = g_magic.size();
	if (read<uint32_t>(iBytes, offset) != g_bakeVersion)
		return std::nullopt;
	offset += sizeof(uint32_t);
	const std::string_view key{reinterpret_cast<const char*>(iBytes.data() + offset), g_keySize};
	if (iKey.size() != g_keySize || key != iKey)
		return std::nullopt;
	offset += g_keySize;
	const auto width = read<uint32_t>(iBytes, offset);
	const auto height = read<uint32_t>(iBytes, offset + sizeof(uint32_t));
	offset += 2 * sizeof(uint32_t);
	const auto cells = static_cast<size_t>(width) * height;
	// A graph gives square windows: six of them one above the other are those of a map with a relief per side.
	constexpr uint32_t sides = renderer::PlanetHeightMap::g_sides;
	const uint32_t windows = width > 0 && height == width * sides ? sides : 1;
	if (width > Planet::maxHeightResolution || height > Planet::maxHeightResolution * windows)
		return std::nullopt;
	renderer::PlanetHeightMap map{.size = {width, height}, .values = {}, .packed = {}, .windows = windows};
	if (iBytes.size() == offset + cells * sizeof(float)) {
		map.values.resize(cells);
		std::memcpy(map.values.data(), iBytes.data() + offset, cells * sizeof(float));
	} else if (iBytes.size() == offset + cells * sizeof(uint16_t)) {
		map.packed.resize(cells);
		std::memcpy(map.packed.data(), iBytes.data() + offset, cells * sizeof(uint16_t));
	} else {
		return std::nullopt;
	}
	return map;
}

auto loadPlanetHeights(const std::string& iGraphText, const std::string& iSourceName, const uint32_t iResolution,
					   const uint64_t iSeed, const bool iDistinctSides, const uint32_t iReferenceResolution)
		-> renderer::PlanetHeightMap {
	OWL_PROFILE_FUNCTION()

	const auto key = getPlanetHeightsKey(iGraphText, iResolution, iSeed, iDistinctSides, iReferenceResolution);
	if (const auto bytes = data::assets::readAssetBytes(getBakedPlanetHeightsPath(key)); bytes) {
		if (auto map = decodePlanetHeights(*bytes, key); map)
			return std::move(*map);
		OWL_CORE_WARN("Planet: The baked heights of '{}' cannot be read, the graph is evaluated.", iSourceName)
	}
	if (const auto kept = evaluatedHeights().find(key); kept)
		return *kept;
	auto map = evaluatePlanetHeights(iGraphText, iSourceName, iResolution, iSeed, iDistinctSides, iReferenceResolution);
	evaluatedHeights().keep(key, map);
	return map;
}

auto isPlanetHeightsKept(const std::string_view iKey) -> bool { return evaluatedHeights().find(iKey) != nullptr; }

}// namespace owl::scene::component
