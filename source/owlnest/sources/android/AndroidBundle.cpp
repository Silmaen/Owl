/**
 * @file AndroidBundle.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AndroidBundle.h"

#include "AndroidCommon.h"

#include <core/Log.h>

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace owl::nest::android {

namespace {

using namespace detail;

// The version of bundletool the layout follows.
constexpr std::string_view g_bundletoolVersion = "1.18.3";
constexpr uint32_t g_packageId = 0x7f;
constexpr std::string_view g_iconPath = "res/mipmap/icon.png";
// Longest line of a JAR manifest, line break excluded.
constexpr size_t g_jarLineLength = 72;

// ----==== Protocol buffers: the few wire types the bundle needs ====----

void putVarint(Bytes& ioOut, uint64_t iValue) {
	while (iValue >= 0x80) {
		ioOut.push_back(static_cast<uint8_t>(iValue | 0x80U));
		iValue >>= 7U;
	}
	ioOut.push_back(static_cast<uint8_t>(iValue));
}

void putVarintField(Bytes& ioOut, const uint32_t iField, const uint64_t iValue) {
	putVarint(ioOut, uint64_t{iField} << 3U);
	putVarint(ioOut, iValue);
}

void putBytesField(Bytes& ioOut, const uint32_t iField, const std::span<const uint8_t> iBytes) {
	putVarint(ioOut, (uint64_t{iField} << 3U) | 2U);
	putVarint(ioOut, iBytes.size());
	ioOut.insert(ioOut.end(), iBytes.begin(), iBytes.end());
}

void putStringField(Bytes& ioOut, const uint32_t iField, const std::string_view iText) {
	putBytesField(ioOut, iField, {reinterpret_cast<const uint8_t*>(iText.data()), iText.size()});
}

// ----==== The manifest as a protocol buffer XML ====----

// The resources the manifest refers to by id.
auto referenceName(const uint32_t iResource) -> std::string {
	if (iResource == g_iconResource)
		return "mipmap/icon";
	if (iResource == g_fullscreenTheme)
		return "android:style/Theme.NoTitleBar.Fullscreen";
	return {};
}

// The text of an attribute, as it would be written in the XML source.
auto attributeText(const XmlAttribute& iAttribute) -> std::string {
	switch (iAttribute.type) {
		case g_typeIntDec:
			return std::to_string(static_cast<int32_t>(iAttribute.data));
		case g_typeIntHex:
			return std::format("0x{:x}", iAttribute.data);
		case g_typeBoolean:
			return iAttribute.data != 0 ? "true" : "false";
		case g_typeReference:
			return "@" + referenceName(iAttribute.data);
		default:
			return iAttribute.text;
	}
}

// The typed value of an attribute, the `Item` message of aapt2.
auto compiledItem(const XmlAttribute& iAttribute) -> Bytes {
	Bytes item;
	Bytes inner;
	switch (iAttribute.type) {
		case g_typeReference:
			putVarintField(inner, 2, iAttribute.data);
			putStringField(inner, 3, referenceName(iAttribute.data));
			putBytesField(item, 1, inner);
			break;
		case g_typeIntDec:
			putVarintField(inner, 6, iAttribute.data);
			putBytesField(item, 7, inner);
			break;
		case g_typeIntHex:
			putVarintField(inner, 7, iAttribute.data);
			putBytesField(item, 7, inner);
			break;
		case g_typeBoolean:
			putVarintField(inner, 8, iAttribute.data != 0 ? 1 : 0);
			putBytesField(item, 7, inner);
			break;
		default:
			putStringField(inner, 1, iAttribute.text);
			putBytesField(item, 2, inner);
			break;
	}
	return item;
}

auto encodeAttribute(const XmlAttribute& iAttribute) -> Bytes {
	Bytes out;
	if (iAttribute.resource != 0)
		putStringField(out, 1, g_androidUri);
	putStringField(out, 2, iAttribute.name);
	putStringField(out, 3, attributeText(iAttribute));
	if (iAttribute.resource != 0)
		putVarintField(out, 5, iAttribute.resource);
	putBytesField(out, 6, compiledItem(iAttribute));
	return out;
}

// NOLINTNEXTLINE(misc-no-recursion) an element then the ones below it, as deep as the manifest, a few levels
auto encodeElement(const XmlDocument& iDocument, size_t& ioIndex) -> Bytes {
	const auto& element = iDocument[ioIndex];
	++ioIndex;
	Bytes out;
	if (element.depth == 0) {
		Bytes declaration;
		putStringField(declaration, 1, "android");
		putStringField(declaration, 2, g_androidUri);
		putBytesField(out, 1, declaration);
	}
	putStringField(out, 3, element.name);
	for (const auto& attribute: element.attributes) putBytesField(out, 4, encodeAttribute(attribute));
	while (ioIndex < iDocument.size() && iDocument[ioIndex].depth > element.depth) {
		Bytes node;
		putBytesField(node, 1, encodeElement(iDocument, ioIndex));
		putBytesField(out, 5, node);
	}
	return out;
}

// ----==== JAR signature ====----

auto sha256(const std::span<const uint8_t> iData) -> Bytes {
	Bytes digest(EVP_MAX_MD_SIZE);
	unsigned int length = 0;
	EVP_Digest(iData.data(), iData.size(), digest.data(), &length, EVP_sha256(), nullptr);
	digest.resize(length);
	return digest;
}

auto asBytes(const std::string_view iText) -> std::span<const uint8_t> {
	return {reinterpret_cast<const uint8_t*>(iText.data()), iText.size()};
}

auto base64(const std::span<const uint8_t> iData) -> std::string {
	std::string out(4 * ((iData.size() + 2) / 3) + 1, '\0');
	const auto length =
			EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), iData.data(), static_cast<int>(iData.size()));
	out.resize(static_cast<size_t>(length));
	return out;
}

// A manifest line cut at 72 bytes, the next lines starting with a space, never inside a UTF-8 sequence.
auto wrapLine(const std::string& iLine) -> std::string {
	std::string out;
	size_t start = 0;
	size_t limit = g_jarLineLength;
	while (iLine.size() - start > limit) {
		auto end = start + limit;
		while (end > start + 1 && (static_cast<uint8_t>(iLine[end]) & 0xC0U) == 0x80U) --end;
		out += iLine.substr(start, end - start) + "\r\n ";
		start = end;
		limit = g_jarLineLength - 1;
	}
	return out + iLine.substr(start) + "\r\n";
}

struct JarFiles {
	std::string manifest;
	std::string signatureFile;
	Bytes signatureBlock;
};

// MANIFEST.MF, the signature file listing the digest of each of its sections, and the PKCS #7 block signing it.
auto signJar(const std::vector<std::pair<std::string, Bytes>>& iEntries, const SigningKey& iKey)
		-> std::optional<JarFiles> {
	JarFiles files;
	files.manifest = "Manifest-Version: 1.0\r\nCreated-By: Owl Nest\r\n\r\n";
	std::vector<std::pair<std::string, std::string>> sections;
	for (const auto& [name, data]: iEntries) {
		auto section = wrapLine("Name: " + name) + wrapLine("SHA-256-Digest: " + base64(sha256(data))) + "\r\n";
		files.manifest += section;
		sections.emplace_back(name, std::move(section));
	}
	files.signatureFile = "Signature-Version: 1.0\r\nCreated-By: Owl Nest\r\n" +
						  wrapLine("SHA-256-Digest-Manifest: " + base64(sha256(asBytes(files.manifest)))) + "\r\n";
	for (const auto& [name, section]: sections)
		files.signatureFile +=
				wrapLine("Name: " + name) + wrapLine("SHA-256-Digest: " + base64(sha256(asBytes(section)))) + "\r\n";
	files.signatureBlock = iKey.signPkcs7(asBytes(files.signatureFile));
	if (files.signatureBlock.empty())
		return std::nullopt;
	return files;
}

}// namespace

auto getErrorMessage(const BundleError iError) -> std::string_view {
	switch (iError) {
		case BundleError::NoGame:
			return "no exported game";
		case BundleError::NoRunner:
			return "no Android runner (download or import it)";
		case BundleError::Signing:
			return "the App Bundle could not be signed";
		case BundleError::Write:
			return "the App Bundle could not be written";
		case BundleError::Read:
			return "a file of the game or of the runner could not be read";
	}
	return "unknown error";
}

auto makeProtoManifest(const ApkManifest& iManifest) -> std::vector<uint8_t> {
	const auto document = detail::manifestTree(iManifest);
	size_t index = 0;
	Bytes node;
	putBytesField(node, 1, encodeElement(document, index));
	return node;
}

auto makeProtoResources(const std::string_view iPackage) -> std::vector<uint8_t> {
	Bytes reference;
	putStringField(reference, 1, g_iconPath);
	putVarintField(reference, 2, 1);// PNG.
	Bytes item;
	putBytesField(item, 5, reference);
	Bytes value;
	putBytesField(value, 4, item);
	Bytes configValue;
	putBytesField(configValue, 1, {});
	putBytesField(configValue, 2, value);
	Bytes entryId;
	putVarintField(entryId, 1, 0);
	Bytes entry;
	putBytesField(entry, 1, entryId);
	putStringField(entry, 2, "icon");
	putBytesField(entry, 6, configValue);
	Bytes typeId;
	putVarintField(typeId, 1, 1);
	Bytes type;
	putBytesField(type, 1, typeId);
	putStringField(type, 2, "mipmap");
	putBytesField(type, 3, entry);
	Bytes packageId;
	putVarintField(packageId, 1, g_packageId);
	Bytes package;
	putBytesField(package, 1, packageId);
	putStringField(package, 2, iPackage);
	putBytesField(package, 3, type);
	Bytes table;
	putBytesField(table, 2, package);
	return table;
}

auto makeBundleConfig() -> std::vector<uint8_t> {
	Bytes tool;
	putStringField(tool, 2, g_bundletoolVersion);
	Bytes config;
	putBytesField(config, 1, tool);
	return config;
}

auto writeBundle(const std::filesystem::path& iGameDirectory, const std::filesystem::path& iRunnerDirectory,
				 const std::filesystem::path& iIcon, const ApkManifest& iManifest, const SigningKey& iKey,
				 const std::filesystem::path& iOutput) -> expected<void, BundleError> {
	if (!is_directory(iGameDirectory)) {
		OWL_CORE_WARN("AndroidBundle: No exported game in '{}'.", iGameDirectory.string())
		return unexpected{BundleError::NoGame};
	}
	const auto libraries = iRunnerDirectory / "lib" / std::string{g_abi};
	if (!is_regular_file(libraries / std::string{g_runnerLibrary})) {
		OWL_CORE_WARN("AndroidBundle: No {} in '{}'.", g_runnerLibrary, libraries.string())
		return unexpected{BundleError::NoRunner};
	}
	auto manifest = iManifest;
	manifest.hasIcon = !iIcon.empty() && is_regular_file(iIcon);

	std::vector<std::pair<std::string, Bytes>> entries;
	entries.emplace_back("BundleConfig.pb", makeBundleConfig());
	entries.emplace_back("base/manifest/AndroidManifest.xml", makeProtoManifest(manifest));
	if (manifest.hasIcon) {
		auto icon = readBytes(iIcon);
		if (!icon)
			return unexpected{BundleError::Read};
		entries.emplace_back("base/res/mipmap/icon.png", std::move(*icon));
		entries.emplace_back("base/resources.pb", makeProtoResources(manifest.package));
	}
	std::vector<std::filesystem::path> sharedLibraries;
	for (const auto& entry: std::filesystem::directory_iterator(libraries))
		if (entry.is_regular_file() && entry.path().extension() == ".so")
			sharedLibraries.push_back(entry.path());
	std::ranges::sort(sharedLibraries);
	for (const auto& library: sharedLibraries) {
		auto content = readBytes(library);
		if (!content)
			return unexpected{BundleError::Read};
		entries.emplace_back(std::format("base/lib/{}/{}", g_abi, library.filename().string()), std::move(*content));
	}
	auto assets = collectGameAssets(iGameDirectory);
	if (!assets) {
		OWL_CORE_WARN("AndroidBundle: The game in '{}' cannot be read.", iGameDirectory.string())
		return unexpected{BundleError::Read};
	}
	for (auto& [name, content]: assets->files) entries.emplace_back("base/assets/" + name, std::move(content));
	entries.emplace_back(std::format("base/assets/{}", g_assetList), Bytes(assets->list.begin(), assets->list.end()));

	const auto jar = signJar(entries, iKey);
	if (!jar) {
		OWL_CORE_WARN("AndroidBundle: The JAR signature failed.")
		return unexpected{BundleError::Signing};
	}
	ZipBuilder zip;
	zip.add("META-INF/MANIFEST.MF", asBytes(jar->manifest), true);
	zip.add("META-INF/CERT.SF", asBytes(jar->signatureFile), true);
	zip.add("META-INF/CERT.RSA", jar->signatureBlock, true);
	for (const auto& [name, content]: entries) zip.add(name, content, !packaging::isCompressedFormat(name));
	const auto bundle = zip.finish();

	if (!writeBytes(iOutput, bundle)) {
		OWL_CORE_WARN("AndroidBundle: Cannot write '{}'.", iOutput.string())
		return unexpected{BundleError::Write};
	}
	OWL_CORE_INFO("AndroidBundle: {} written ({} libraries, {} game files, {:.1f} MiB).", iOutput.string(),
				  sharedLibraries.size(), assets->files.size(), static_cast<double>(bundle.size()) / (1024.0 * 1024.0))
	return {};
}

}// namespace owl::nest::android
