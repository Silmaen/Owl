/**
 * @file AndroidApk.cpp
 * @author Silmaen
 * @date 23/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "AndroidApk.h"

#include "AndroidCommon.h"

#include <core/Log.h>
#include <data/assets/pack/ExportReport.h>

#include <openssl/evp.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace owl::nest::android {

namespace {

using namespace detail;

// A chunk header (`ResChunk_header`); the size is patched by `closeChunk`.
auto openChunk(Bytes& ioOut, const uint32_t iType, const uint32_t iHeaderSize) -> size_t {
	const auto start = ioOut.size();
	putU16(ioOut, iType);
	putU16(ioOut, iHeaderSize);
	putU32(ioOut, 0);
	return start;
}

void closeChunk(Bytes& ioOut, const size_t iStart) {
	setU32(ioOut, iStart + 4, static_cast<uint32_t>(ioOut.size() - iStart));
}

void putLength8(Bytes& ioOut, const size_t iLength) {
	if (iLength > 0x7f)
		putU8(ioOut, static_cast<uint8_t>(0x80u | (iLength >> 8u)));
	putU8(ioOut, static_cast<uint8_t>(iLength & 0xffu));
}

auto utf16Length(const std::string_view iText) -> size_t {
	size_t length = 0;
	for (const char c: iText) {
		const auto byte = static_cast<uint8_t>(c);
		if ((byte & 0xc0u) != 0x80u)
			length += (byte >= 0xf0u) ? 2 : 1;
	}
	return length;
}

// A UTF-8 string pool (`ResStringPool`).
void putStringPool(Bytes& ioOut, const std::vector<std::string>& iStrings) {
	const auto start = openChunk(ioOut, 0x0001, 28);
	putU32(ioOut, static_cast<uint32_t>(iStrings.size()));
	putU32(ioOut, 0);
	putU32(ioOut, 0x100);
	putU32(ioOut, static_cast<uint32_t>(28 + 4 * iStrings.size()));
	putU32(ioOut, 0);
	Bytes data;
	for (const auto& text: iStrings) {
		putU32(ioOut, static_cast<uint32_t>(data.size()));
		putLength8(data, utf16Length(text));
		putLength8(data, text.size());
		data.insert(data.end(), text.begin(), text.end());
		putU8(data, 0);
	}
	while (data.size() % 4 != 0) putU8(data, 0);
	ioOut.insert(ioOut.end(), data.begin(), data.end());
	closeChunk(ioOut, start);
}

// The strings of a binary XML: the names of the `android:` attributes first, in the order of the resource map.
class XmlStrings {
public:
	void collect(const XmlDocument& iDocument) {
		for (const auto& element: iDocument)
			for (const auto& attribute: element.attributes)
				if (attribute.resource != 0 && !m_index.contains(attribute.name)) {
					m_index[attribute.name] = static_cast<uint32_t>(m_strings.size());
					m_strings.push_back(attribute.name);
					m_resources.push_back(attribute.resource);
				}
	}

	void collectOthers(const XmlDocument& iDocument) {
		for (const auto& element: iDocument) {
			add(element.name);
			for (const auto& attribute: element.attributes) {
				add(attribute.name);
				if (attribute.type == g_typeString)
					add(attribute.text);
			}
		}
	}

	auto add(const std::string& iText) -> uint32_t {
		if (const auto found = m_index.find(iText); found != m_index.end())
			return found->second;
		m_index[iText] = static_cast<uint32_t>(m_strings.size());
		m_strings.push_back(iText);
		return m_index[iText];
	}

	[[nodiscard]] auto at(const std::string& iText) const -> uint32_t { return m_index.at(iText); }

	[[nodiscard]] auto getStrings() const -> const std::vector<std::string>& { return m_strings; }

	[[nodiscard]] auto getResources() const -> const std::vector<uint32_t>& { return m_resources; }

private:
	std::vector<std::string> m_strings;
	std::vector<uint32_t> m_resources;
	std::map<std::string, uint32_t, std::less<>> m_index;
};

void putStartElement(Bytes& ioOut, const XmlElement& iElement, const XmlStrings& iStrings, const uint32_t iUri) {
	auto attributes = iElement.attributes;
	// Android looks the attributes up by resource id: sorted as aapt2 sorts them, the ones without id last.
	std::ranges::stable_sort(attributes, [](const XmlAttribute& iLeft, const XmlAttribute& iRight) -> bool {
		const auto left = iLeft.resource == 0 ? g_none : iLeft.resource;
		const auto right = iRight.resource == 0 ? g_none : iRight.resource;
		return left < right;
	});
	const auto start = openChunk(ioOut, 0x0102, 16);
	putU32(ioOut, 1);
	putU32(ioOut, g_none);
	putU32(ioOut, g_none);
	putU32(ioOut, iStrings.at(iElement.name));
	putU16(ioOut, 20);
	putU16(ioOut, 20);
	putU16(ioOut, static_cast<uint32_t>(attributes.size()));
	putU16(ioOut, 0);
	putU16(ioOut, 0);
	putU16(ioOut, 0);
	for (const auto& attribute: attributes) {
		const bool isText = attribute.type == g_typeString;
		putU32(ioOut, attribute.resource != 0 ? iUri : g_none);
		putU32(ioOut, iStrings.at(attribute.name));
		putU32(ioOut, isText ? iStrings.at(attribute.text) : g_none);
		putU16(ioOut, 8);
		putU8(ioOut, 0);
		putU8(ioOut, attribute.type);
		putU32(ioOut, isText ? iStrings.at(attribute.text) : attribute.data);
	}
	closeChunk(ioOut, start);
}

void putEndElement(Bytes& ioOut, const std::string& iName, const XmlStrings& iStrings) {
	const auto end = openChunk(ioOut, 0x0103, 16);
	putU32(ioOut, 1);
	putU32(ioOut, g_none);
	putU32(ioOut, g_none);
	putU32(ioOut, iStrings.at(iName));
	closeChunk(ioOut, end);
}

void putElements(Bytes& ioOut, const XmlDocument& iDocument, const XmlStrings& iStrings, const uint32_t iUri) {
	std::vector<std::string> open;
	for (const auto& element: iDocument) {
		while (open.size() > element.depth) {
			putEndElement(ioOut, open.back(), iStrings);
			open.pop_back();
		}
		putStartElement(ioOut, element, iStrings, iUri);
		open.push_back(element.name);
	}
	for (const auto& name: std::views::reverse(open)) putEndElement(ioOut, name, iStrings);
}

void putNamespace(Bytes& ioOut, const uint32_t iType, const uint32_t iPrefix, const uint32_t iUri) {
	const auto start = openChunk(ioOut, iType, 16);
	putU32(ioOut, 1);
	putU32(ioOut, g_none);
	putU32(ioOut, iPrefix);
	putU32(ioOut, iUri);
	closeChunk(ioOut, start);
}

}// namespace

auto detail::manifestTree(const ApkManifest& iManifest) -> XmlDocument {
	std::vector<XmlAttribute> application{
			text("label", 0x01010001, iManifest.label), flag("hasCode", 0x0101000c, false),
			flag("debuggable", 0x0101000f, iManifest.debuggable), flag("extractNativeLibs", 0x010104ea, true)};
	if (iManifest.hasIcon)
		application.push_back(value("icon", 0x01010002, g_typeReference, g_iconResource));
	return {{.name = "manifest",
			 .depth = 0,
			 .attributes = {value("versionCode", 0x0101021b, g_typeIntDec, iManifest.versionCode),
							text("versionName", 0x0101021c, iManifest.versionName),
							text("package", 0, iManifest.package)}},
			{.name = "uses-sdk",
			 .depth = 1,
			 .attributes = {value("minSdkVersion", 0x0101020c, g_typeIntDec, iManifest.minSdk),
							value("targetSdkVersion", 0x01010270, g_typeIntDec, iManifest.targetSdk)}},
			{.name = "uses-feature",
			 .depth = 1,
			 .attributes = {text("name", 0x01010003, "android.hardware.vulkan.version"),
							flag("required", 0x0101028e, true),
							value("version", 0x01010519, g_typeIntHex, g_vulkan13)}},
			{.name = "uses-permission",
			 .depth = 1,
			 .attributes = {text("name", 0x01010003, "android.permission.INTERNET")}},
			{.name = "application", .depth = 1, .attributes = std::move(application)},
			{.name = "activity",
			 .depth = 2,
			 .attributes = {value("theme", 0x01010000, g_typeReference, g_fullscreenTheme),
							text("name", 0x01010003, "android.app.NativeActivity"), flag("exported", 0x01010010, true),
							value("screenOrientation", 0x0101001e, g_typeIntDec, g_sensorLandscape),
							value("configChanges", 0x0101001f, g_typeIntHex, g_configChanges)}},
			{.name = "meta-data",
			 .depth = 3,
			 .attributes = {text("name", 0x01010003, "android.app.lib_name"),
							text("value", 0x01010024, "OwlGameRunner")}},
			{.name = "intent-filter", .depth = 3, .attributes = {}},
			{.name = "action", .depth = 4, .attributes = {text("name", 0x01010003, "android.intent.action.MAIN")}},
			{.name = "category",
			 .depth = 4,
			 .attributes = {text("name", 0x01010003, "android.intent.category.LAUNCHER")}}};
}

namespace {

// Feeds a file to a digest, chunk by chunk.
auto digestFile(EVP_MD_CTX* ioContext, const std::filesystem::path& iFile) -> bool {
	std::ifstream in(iFile, std::ios::binary);
	if (!in) {
		OWL_CORE_WARN("AndroidApk: Cannot open '{}'.", iFile.string())
		return false;
	}
	Bytes chunk(size_t{1} << 20u);
	while (in) {
		in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
		EVP_DigestUpdate(ioContext, chunk.data(), static_cast<size_t>(in.gcount()));
	}
	if (in.bad()) {
		OWL_CORE_WARN("AndroidApk: Cannot read '{}'.", iFile.string())
		return false;
	}
	return true;
}

// A SHA-256 context freed with its scope.
struct Sha256 {
	Sha256(const Sha256&) = delete;
	Sha256(Sha256&&) = delete;
	auto operator=(const Sha256&) -> Sha256& = delete;
	auto operator=(Sha256&&) -> Sha256& = delete;
	Sha256() : context{EVP_MD_CTX_new()} { EVP_DigestInit_ex(context, EVP_sha256(), nullptr); }
	~Sha256() { EVP_MD_CTX_free(context); }

	[[nodiscard]] auto finish() const -> Bytes {
		Bytes digest(EVP_MAX_MD_SIZE);
		unsigned int length = 0;
		EVP_DigestFinal_ex(context, digest.data(), &length);
		digest.resize(length);
		return digest;
	}

	EVP_MD_CTX* context;
};

}// namespace

auto detail::sha256Of(const packaging::ZipContent& iContent) -> std::optional<Bytes> {
	const Sha256 digest;
	if (const auto* bytes = std::get_if<Bytes>(&iContent))
		EVP_DigestUpdate(digest.context, bytes->data(), bytes->size());
	else if (!digestFile(digest.context, std::get<std::filesystem::path>(iContent)))
		return std::nullopt;
	return digest.finish();
}

auto detail::collectGameAssets(const std::filesystem::path& iGameDirectory) -> std::optional<GameAssets> {
	std::vector<std::filesystem::path> paths;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iGameDirectory))
		if (entry.is_regular_file() && entry.path().filename() != data::assets::pack::g_exportReportFile)
			paths.push_back(relative(entry.path(), iGameDirectory));
	std::ranges::sort(paths);
	GameAssets assets;
	const Sha256 identity;
	std::string listing;
	for (const auto& path: paths) {
		const auto name = path.generic_string();
		EVP_DigestUpdate(identity.context, name.data(), name.size());
		if (!digestFile(identity.context, iGameDirectory / path))
			return std::nullopt;
		listing += name + "\n";
		assets.files.emplace_back(name, iGameDirectory / path);
	}
	std::string hex;
	for (const auto byte: identity.finish()) hex += std::format("{:02x}", byte);
	assets.list = std::format("{}\n{}", hex, listing);
	return assets;
}

auto getErrorMessage(const ApkError iError) -> std::string_view {
	switch (iError) {
		case ApkError::NoGame:
			return "no exported game";
		case ApkError::NoRunner:
			return "no Android runner (download or import it)";
		case ApkError::Signing:
			return "the APK could not be signed";
		case ApkError::Write:
			return "the APK could not be written";
		case ApkError::Read:
			return "a file of the game or of the runner could not be read";
		case ApkError::TooLarge:
			return "the game does not fit an APK (4 GiB, 65 535 files): export an App Bundle";
	}
	return "unknown error";
}

auto makeBinaryManifest(const ApkManifest& iManifest) -> std::vector<uint8_t> {
	const auto tree = manifestTree(iManifest);
	XmlStrings strings;
	strings.collect(tree);
	const auto prefix = strings.add("android");
	const auto uri = strings.add(std::string{g_androidUri});
	strings.collectOthers(tree);
	Bytes xml;
	const auto start = openChunk(xml, 0x0003, 8);
	putStringPool(xml, strings.getStrings());
	const auto map = openChunk(xml, 0x0180, 8);
	for (const auto resource: strings.getResources()) putU32(xml, resource);
	closeChunk(xml, map);
	putNamespace(xml, 0x0100, prefix, uri);
	putElements(xml, tree, strings, uri);
	putNamespace(xml, 0x0101, prefix, uri);
	closeChunk(xml, start);
	return xml;
}

auto makeIconResources(const std::string_view iPackage) -> std::vector<uint8_t> {
	Bytes table;
	const auto start = openChunk(table, 0x0002, 12);
	putU32(table, 1);
	putStringPool(table, {"res/mipmap/icon.png"});
	const auto package = openChunk(table, 0x0200, 288);
	putU32(table, 0x7f);
	for (size_t i = 0; i < 128; ++i) putU16(table, i < iPackage.size() ? static_cast<uint8_t>(iPackage[i]) : 0);
	const auto typeStringsField = table.size();
	putU32(table, 0);
	putU32(table, 0);
	const auto keyStringsField = table.size();
	putU32(table, 0);
	putU32(table, 0);
	putU32(table, 0);
	setU32(table, typeStringsField, static_cast<uint32_t>(table.size() - package));
	putStringPool(table, {"mipmap"});
	setU32(table, keyStringsField, static_cast<uint32_t>(table.size() - package));
	putStringPool(table, {"icon"});
	const auto spec = openChunk(table, 0x0202, 16);
	putU8(table, 1);
	putU8(table, 0);
	putU16(table, 0);
	putU32(table, 1);
	putU32(table, 0);
	closeChunk(table, spec);
	// ResTable_type with the default configuration (`ResTable_config` of 64 bytes, every field 0).
	constexpr uint32_t configSize = 64;
	constexpr uint32_t typeHeader = 20 + configSize;
	const auto type = openChunk(table, 0x0201, typeHeader);
	putU8(table, 1);
	putU8(table, 0);
	putU16(table, 0);
	putU32(table, 1);
	putU32(table, typeHeader + 4);
	putU32(table, configSize);
	table.insert(table.end(), configSize - 4, 0);
	putU32(table, 0);
	putU16(table, 8);
	putU16(table, 0);
	putU32(table, 0);
	putU16(table, 8);
	putU8(table, 0);
	putU8(table, g_typeString);
	putU32(table, 0);
	closeChunk(table, type);
	closeChunk(table, package);
	closeChunk(table, start);
	return table;
}

auto getVersionCode(const std::string_view iVersion) -> uint32_t {
	std::array<uint32_t, 3> parts{};
	size_t part = 0;
	const auto* cursor = iVersion.data();
	const auto* end = iVersion.data() + iVersion.size();
	while (cursor < end && part < parts.size()) {
		const auto [next, error] = std::from_chars(cursor, end, parts[part]);
		if (error != std::errc{})
			break;
		++part;
		cursor = next < end && *next == '.' ? next + 1 : end;
	}
	return std::max(1u, parts[0] * 10000 + std::min(parts[1], 99u) * 100 + std::min(parts[2], 99u));
}

auto writeApk(const std::filesystem::path& iGameDirectory, const std::filesystem::path& iRunnerDirectory,
			  const std::filesystem::path& iIcon, const ApkManifest& iManifest, const SigningKey& iKey,
			  const std::filesystem::path& iOutput) -> expected<void, ApkError> {
	if (!is_directory(iGameDirectory)) {
		OWL_CORE_WARN("AndroidApk: No exported game in '{}'.", iGameDirectory.string())
		return unexpected{ApkError::NoGame};
	}
	const auto libraries = iRunnerDirectory / "lib" / std::string{g_abi};
	if (!is_regular_file(libraries / std::string{g_runnerLibrary})) {
		OWL_CORE_WARN("AndroidApk: No {} in '{}'.", g_runnerLibrary, libraries.string())
		return unexpected{ApkError::NoRunner};
	}
	auto manifest = iManifest;
	manifest.hasIcon = !iIcon.empty() && is_regular_file(iIcon);
	std::vector<ZipEntry> entries;
	entries.push_back({.name = "AndroidManifest.xml", .content = makeBinaryManifest(manifest), .compress = true});
	if (manifest.hasIcon) {
		entries.push_back({.name = "res/mipmap/icon.png", .content = iIcon, .compress = false});
		entries.push_back(
				{.name = "resources.arsc", .content = makeIconResources(manifest.package), .compress = false});
	}
	std::vector<std::filesystem::path> sharedLibraries;
	for (const auto& entry: std::filesystem::directory_iterator(libraries))
		if (entry.is_regular_file() && entry.path().extension() == ".so")
			sharedLibraries.push_back(entry.path());
	std::ranges::sort(sharedLibraries);
	for (const auto& library: sharedLibraries)
		entries.push_back({.name = std::format("lib/{}/{}", g_abi, library.filename().string()),
						   .content = library,
						   .compress = true});
	const auto assets = collectGameAssets(iGameDirectory);
	if (!assets) {
		OWL_CORE_WARN("AndroidApk: The game in '{}' cannot be read.", iGameDirectory.string())
		return unexpected{ApkError::Read};
	}
	for (const auto& [name, file]: assets->files)
		entries.push_back(
				{.name = "assets/" + name, .content = file, .compress = !packaging::isCompressedFormat(name)});
	entries.push_back({.name = std::format("assets/{}", g_assetList),
					   .content = Bytes(assets->list.begin(), assets->list.end()),
					   .compress = true});

	ZipWriter zip{iOutput, false};
	const auto toApkError = [](const packaging::ZipError iError) -> ApkError {
		switch (iError) {
			case packaging::ZipError::Read:
				return ApkError::Read;
			case packaging::ZipError::Write:
				return ApkError::Write;
			case packaging::ZipError::TooLarge:
				return ApkError::TooLarge;
			case packaging::ZipError::Block:
				return ApkError::Signing;
		}
		return ApkError::Write;
	};
	for (const auto& entry: entries)
		if (const auto added = zip.add(entry); !added)
			return unexpected{toApkError(added.error())};
	const auto written = zip.finish([&iKey](const packaging::ZipSections& iSections) -> std::optional<Bytes> {
		auto block = makeSigningBlock(iSections, iKey);
		if (!block)
			return std::nullopt;
		return std::move(*block);
	});
	if (!written) {
		OWL_CORE_WARN("AndroidApk: Cannot write '{}'.", iOutput.string())
		return unexpected{toApkError(written.error())};
	}
	OWL_CORE_INFO("AndroidApk: {} written ({} libraries, {} game files, {:.1f} MiB).", iOutput.string(),
				  sharedLibraries.size(), assets->files.size(), static_cast<double>(zip.getSize()) / (1024.0 * 1024.0))
	return {};
}

}// namespace owl::nest::android
