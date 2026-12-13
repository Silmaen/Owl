/**
 * @file AndroidCommon.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "AndroidApk.h"
#include "packaging/Zip.h"

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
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

using packaging::Bytes;
using packaging::putU16;
using packaging::putU32;
using packaging::readBytes;
using packaging::setU32;
using packaging::writeBytes;
using packaging::ZipEntry;
using packaging::ZipWriter;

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

/**
 * @brief
 *  The files of an exported game as an Android package holds them under `assets/`, and the list the engine reads to
 *  extract them at the first launch.
 */
struct GameAssets {
	/// Path in the game folder and file on the disk of each file, sorted by path.
	std::vector<std::pair<std::string, std::filesystem::path>> files;
	/// The `owl_assets.txt` content: a hash of the files, then one path per line.
	std::string list;
};

/**
 * @brief
 *  List the files of an exported game and hash them, streamed from the disk; the export report stays on the
 *  workstation, the game never reads it.
 * @param[in] iGameDirectory The exported game folder.
 * @return The files and their list, or nothing when a file cannot be read.
 */
[[nodiscard]] auto collectGameAssets(const std::filesystem::path& iGameDirectory) -> std::optional<GameAssets>;

/**
 * @brief
 *  The SHA-256 of a zip entry content, a file streamed from the disk.
 * @param[in] iContent The content.
 * @return The digest, or nothing when the file cannot be read.
 */
[[nodiscard]] auto sha256Of(const packaging::ZipContent& iContent) -> std::optional<Bytes>;

/**
 * @brief
 *  The neutral description of the manifest of a game, which the binary XML of an APK and the protobuf XML of an App
 *  Bundle each encode.
 * @param[in] iManifest The values of the manifest.
 * @return The elements in document order.
 */
[[nodiscard]] auto manifestTree(const ApkManifest& iManifest) -> XmlDocument;

}// namespace owl::nest::android::detail
