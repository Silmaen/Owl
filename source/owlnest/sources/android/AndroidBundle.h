/**
 * @file AndroidBundle.h
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "AndroidApk.h"
#include "ApkSigner.h"

#include <core/expected.h>

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

namespace owl::nest::android {

/**
 * @brief
 *  Why an App Bundle could not be written.
 */
enum struct BundleError : uint8_t {
	/// No exported game folder.
	NoGame,
	/// No library of the Android runner (`lib/arm64-v8a/libOwlGameRunner.so`).
	NoRunner,
	/// The JAR signature failed (keystore, OpenSSL).
	Signing,
	/// The bundle file could not be written.
	Write,
	/// A file of the game or of the runner could not be read.
	Read,
};

/**
 * @brief
 *  Describe a bundle error for the user.
 * @param[in] iError The error.
 * @return A short human-readable message.
 */
[[nodiscard]] auto getErrorMessage(BundleError iError) -> std::string_view;

/**
 * @brief
 *  The `AndroidManifest.xml` of the base module of a bundle: the XML tree of the APK manifest in the protocol buffer
 *  form of `aapt2 --proto-format`.
 * @param[in] iManifest The values of the manifest.
 * @return The encoded `XmlNode`.
 */
[[nodiscard]] auto makeProtoManifest(const ApkManifest& iManifest) -> std::vector<uint8_t>;

/**
 * @brief
 *  The `resources.pb` of the base module of a bundle holding the launcher icon (`res/mipmap/icon.png`), the protocol
 *  buffer form of the `resources.arsc` of an APK.
 * @param[in] iPackage The package name of the game.
 * @return The encoded `ResourceTable`.
 */
[[nodiscard]] auto makeProtoResources(std::string_view iPackage) -> std::vector<uint8_t>;

/**
 * @brief
 *  The `BundleConfig.pb` of a bundle: the version of the tool that wrote it, the defaults for the rest.
 * @return The encoded `BundleConfig`.
 */
[[nodiscard]] auto makeBundleConfig() -> std::vector<uint8_t>;

/**
 * @brief
 *  Write the Android App Bundle (`.aab`) of an exported game for Google Play: one base module holding the manifest,
 *  the launcher icon, the libraries of the Android runner and the game files, signed as a JAR.
 *
 *  The game folder and the runner folder are the ones `writeApk` takes; no Android SDK nor JDK is needed.
 * @param[in] iGameDirectory The exported game folder (its files become the assets).
 * @param[in] iRunnerDirectory The Android runner folder (its `.so` files under `lib/arm64-v8a`).
 * @param[in] iIcon PNG launcher icon, empty for none.
 * @param[in] iManifest The values of the manifest.
 * @param[in] iKey The key of the JAR signature: the upload key of the developer.
 * @param[in] iOutput The `.aab` file to write.
 * @return Nothing, the error otherwise.
 */
[[nodiscard]] auto writeBundle(const std::filesystem::path& iGameDirectory,
							   const std::filesystem::path& iRunnerDirectory, const std::filesystem::path& iIcon,
							   const ApkManifest& iManifest, const SigningKey& iKey,
							   const std::filesystem::path& iOutput) -> expected<void, BundleError>;

}// namespace owl::nest::android
