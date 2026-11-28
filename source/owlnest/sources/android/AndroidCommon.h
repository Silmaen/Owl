/**
 * @file AndroidCommon.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "AndroidApk.h"

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @brief
 *  What the APK and the App Bundle writers share: byte helpers, the zip writer and the neutral description of the
 *  manifest each of them encodes in its own format.
 */
namespace owl::nest::android::detail {

using Bytes = std::vector<uint8_t>;

constexpr std::string_view g_androidUri = "http://schemas.android.com/apk/res/android";
constexpr std::string_view g_abi = "arm64-v8a";
constexpr std::string_view g_runnerLibrary = "libOwlGameRunner.so";
// The list of the game files the engine extracts at the first launch (platform/AndroidApp.h).
constexpr std::string_view g_assetList = "owl_assets.txt";
constexpr uint32_t g_none = 0xffffffff;
constexpr uint32_t g_iconResource = 0x7f010000;
// @android:style/Theme.NoTitleBar.Fullscreen.
constexpr uint32_t g_fullscreenTheme = 0x01030007;
// orientation|screenSize|screenLayout|keyboardHidden|keyboard|navigation|uiMode|density.
constexpr uint32_t g_configChanges = 0x17f0;
constexpr uint32_t g_sensorLandscape = 6;
constexpr uint32_t g_vulkan13 = 0x00403000;

// Res_value types.
constexpr uint8_t g_typeReference = 0x01;
constexpr uint8_t g_typeString = 0x03;
constexpr uint8_t g_typeIntDec = 0x10;
constexpr uint8_t g_typeIntHex = 0x11;
constexpr uint8_t g_typeBoolean = 0x12;

inline void putU8(Bytes& ioOut, const uint8_t iValue) { ioOut.push_back(iValue); }

inline void putU16(Bytes& ioOut, const uint32_t iValue) {
	ioOut.push_back(static_cast<uint8_t>(iValue));
	ioOut.push_back(static_cast<uint8_t>(iValue >> 8u));
}

inline void putU32(Bytes& ioOut, const uint32_t iValue) {
	for (uint32_t i = 0; i < 4; ++i) ioOut.push_back(static_cast<uint8_t>(iValue >> (8 * i)));
}

inline void setU32(Bytes& ioOut, const size_t iOffset, const uint32_t iValue) {
	for (uint32_t i = 0; i < 4; ++i) ioOut[iOffset + i] = static_cast<uint8_t>(iValue >> (8 * i));
}

struct XmlAttribute {
	std::string name;
	// Resource id of an `android:` attribute, 0 for an attribute without namespace.
	uint32_t resource = 0;
	uint8_t type = g_typeString;
	uint32_t data = 0;
	std::string text;
};

// An element of a document listed in order, its depth giving its parent (the last element one level up).
struct XmlElement {
	std::string name;
	uint32_t depth = 0;
	std::vector<XmlAttribute> attributes;
};

using XmlDocument = std::vector<XmlElement>;

inline auto text(std::string iName, const uint32_t iResource, std::string iValue) -> XmlAttribute {
	return {.name = std::move(iName),
			.resource = iResource,
			.type = g_typeString,
			.data = 0,
			.text = std::move(iValue)};
}

inline auto value(std::string iName, const uint32_t iResource, const uint8_t iType, const uint32_t iData)
		-> XmlAttribute {
	return {.name = std::move(iName), .resource = iResource, .type = iType, .data = iData, .text = {}};
}

inline auto flag(std::string iName, const uint32_t iResource, const bool iValue) -> XmlAttribute {
	return value(std::move(iName), iResource, g_typeBoolean, iValue ? g_none : 0);
}

inline auto readFile(const std::filesystem::path& iFile) -> Bytes {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A zip written in memory: deflated entries, or stored ones aligned for `mmap` (the 0xd935 extra field of zipalign).
class ZipBuilder {
public:
	void add(const std::string& iName, const std::span<const uint8_t> iData, const bool iCompress,
			 const size_t iAlignment = 4) {
		const auto crc = static_cast<uint32_t>(crc32(0, iData.data(), static_cast<uInt>(iData.size())));
		Bytes stored;
		std::span<const uint8_t> payload = iData;
		if (iCompress) {
			stored = deflateRaw(iData);
			payload = stored;
		}
		const auto offset = static_cast<uint32_t>(m_data.size());
		Bytes extra;
		if (!iCompress) {
			const size_t dataStart = m_data.size() + 30 + iName.size() + 6;
			const size_t padding = (iAlignment - dataStart % iAlignment) % iAlignment;
			putU16(extra, 0xd935);
			putU16(extra, static_cast<uint32_t>(2 + padding));
			putU16(extra, static_cast<uint32_t>(iAlignment));
			extra.insert(extra.end(), padding, 0);
		}
		putU32(m_data, 0x04034b50);
		putHeaderFields(m_data, iCompress, crc, payload.size(), iData.size(), iName.size());
		putU16(m_data, static_cast<uint32_t>(extra.size()));
		m_data.insert(m_data.end(), iName.begin(), iName.end());
		m_data.insert(m_data.end(), extra.begin(), extra.end());
		m_data.insert(m_data.end(), payload.begin(), payload.end());
		m_entries.push_back({.name = iName,
							 .compressed = iCompress,
							 .crc = crc,
							 .packedSize = payload.size(),
							 .size = iData.size(),
							 .offset = offset});
	}

	[[nodiscard]] auto finish() -> Bytes {
		const auto directory = static_cast<uint32_t>(m_data.size());
		for (const auto& entry: m_entries) {
			putU32(m_data, 0x02014b50);
			putU16(m_data, 20);
			putHeaderFields(m_data, entry.compressed, entry.crc, entry.packedSize, entry.size, entry.name.size());
			putU16(m_data, 0);
			putU16(m_data, 0);
			putU16(m_data, 0);
			putU16(m_data, 0);
			putU32(m_data, 0);
			putU32(m_data, entry.offset);
			m_data.insert(m_data.end(), entry.name.begin(), entry.name.end());
		}
		const auto directorySize = static_cast<uint32_t>(m_data.size() - directory);
		putU32(m_data, 0x06054b50);
		putU16(m_data, 0);
		putU16(m_data, 0);
		putU16(m_data, static_cast<uint32_t>(m_entries.size()));
		putU16(m_data, static_cast<uint32_t>(m_entries.size()));
		putU32(m_data, directorySize);
		putU32(m_data, directory);
		putU16(m_data, 0);
		return std::move(m_data);
	}

private:
	struct Entry {
		std::string name;
		bool compressed = false;
		uint32_t crc = 0;
		size_t packedSize = 0;
		size_t size = 0;
		uint32_t offset = 0;
	};

	// Version, flags, method, time, date (1980-01-01), CRC, sizes and name length of a local or central header.
	static void putHeaderFields(Bytes& ioOut, const bool iCompress, const uint32_t iCrc, const size_t iPacked,
								const size_t iSize, const size_t iNameLength) {
		putU16(ioOut, 20);
		putU16(ioOut, 0x0800);
		putU16(ioOut, iCompress ? 8 : 0);
		putU16(ioOut, 0);
		putU16(ioOut, 0x21);
		putU32(ioOut, iCrc);
		putU32(ioOut, static_cast<uint32_t>(iPacked));
		putU32(ioOut, static_cast<uint32_t>(iSize));
		putU16(ioOut, static_cast<uint32_t>(iNameLength));
	}

	static auto deflateRaw(const std::span<const uint8_t> iData) -> Bytes {
		z_stream stream{};
		deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY);
		Bytes out(deflateBound(&stream, static_cast<uLong>(iData.size())));
		stream.next_in = const_cast<Bytef*>(iData.data());// zlib's input is not const.
		stream.avail_in = static_cast<uInt>(iData.size());
		stream.next_out = out.data();
		stream.avail_out = static_cast<uInt>(out.size());
		deflate(&stream, Z_FINISH);
		out.resize(stream.total_out);
		deflateEnd(&stream);
		return out;
	}

	Bytes m_data;
	std::vector<Entry> m_entries;
};


/**
 * @brief
 *  The files of an exported game as an Android package holds them under `assets/`, and the list the engine reads to
 *  extract them at the first launch.
 */
struct GameAssets {
	/// Path in the game folder and content of each file, sorted by path.
	std::vector<std::pair<std::string, Bytes>> files;
	/// The `owl_assets.txt` content: a hash of the files, then one path per line.
	std::string list;
};

/**
 * @brief
 *  Read the files of an exported game; the export report stays on the workstation, the game never reads it.
 * @param[in] iGameDirectory The exported game folder.
 * @return The files and their list.
 */
[[nodiscard]] auto collectGameAssets(const std::filesystem::path& iGameDirectory) -> GameAssets;

/**
 * @brief
 *  The neutral description of the manifest of a game, which the binary XML of an APK and the protobuf XML of an App
 *  Bundle each encode.
 * @param[in] iManifest The values of the manifest.
 * @return The elements in document order.
 */
[[nodiscard]] auto manifestTree(const ApkManifest& iManifest) -> XmlDocument;

}// namespace owl::nest::android::detail
