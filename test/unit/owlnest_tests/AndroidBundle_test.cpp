/**
 * @file AndroidBundle_test.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "GamePackager.h"
#include "Project.h"
#include "android/AndroidBundle.h"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace owl;
using namespace owl::nest;
using namespace owl::nest::android;

namespace {

using Bytes = std::vector<uint8_t>;

// One field of a protocol buffer message: a varint or the bytes of a length-delimited value.
struct Field {
	uint32_t number{0};
	uint64_t value{0};
	Bytes bytes{};// NOLINT(readability-redundant-member-init) lets designated initializers omit it

	[[nodiscard]] auto text() const -> std::string { return {bytes.begin(), bytes.end()}; }
};

auto parseMessage(const Bytes& iData) -> std::vector<Field> {
	std::vector<Field> fields;
	size_t position = 0;
	const auto varint = [&]() -> uint64_t {
		uint64_t value = 0;
		for (uint32_t shift = 0; position < iData.size(); shift += 7) {
			const auto byte = iData[position++];
			value |= static_cast<uint64_t>(byte & 0x7FU) << shift;
			if ((byte & 0x80U) == 0)
				break;
		}
		return value;
	};
	while (position < iData.size()) {
		const auto tag = varint();
		Field field;
		field.number = static_cast<uint32_t>(tag >> 3U);
		if ((tag & 7U) == 0) {
			field.value = varint();
		} else if ((tag & 7U) == 2) {
			const auto length = static_cast<size_t>(varint());
			field.bytes.assign(iData.begin() + static_cast<std::ptrdiff_t>(position),
							   iData.begin() + static_cast<std::ptrdiff_t>(position + length));
			position += length;
		} else {
			ADD_FAILURE() << "unexpected wire type " << (tag & 7U);
			break;
		}
		fields.push_back(std::move(field));
	}
	return fields;
}

auto fieldsOf(const std::vector<Field>& iFields, const uint32_t iNumber) -> std::vector<const Field*> {
	std::vector<const Field*> found;
	for (const auto& field: iFields)
		if (field.number == iNumber)
			found.push_back(&field);
	return found;
}

auto firstOf(const std::vector<Field>& iFields, const uint32_t iNumber) -> Field {
	const auto found = fieldsOf(iFields, iNumber);
	return found.empty() ? Field{} : *found.front();
}

#ifndef OWL_PLATFORM_WINDOWS
// Whether a program is installed, as the shell sees it.
auto isInstalled(const std::string_view iProgram) -> bool {
	const auto command = std::format("command -v {} > /dev/null 2>&1", iProgram);
	// NOLINTNEXTLINE(bugprone-command-processor) The cases check the output against the tools of the machine.
	return std::system(command.c_str()) == 0;
}

auto sha256Base64(const std::string_view iData) -> std::string {
	std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
	unsigned int length = 0;
	EVP_Digest(iData.data(), iData.size(), digest.data(), &length, EVP_sha256(), nullptr);
	std::string out(4 * ((length + 2) / 3) + 1, '\0');
	const auto size =
			EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), digest.data(), static_cast<int>(length));
	out.resize(static_cast<size_t>(size));
	return out;
}
#endif

auto readFile(const std::filesystem::path& iFile) -> std::string {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeFile(const std::filesystem::path& iFile, const std::string_view iContent) {
	std::filesystem::create_directories(iFile.parent_path());
	std::ofstream{iFile, std::ios::binary} << iContent;
}

auto u16(const std::string& iData, const size_t iOffset) -> uint32_t {
	return static_cast<uint8_t>(iData[iOffset]) | static_cast<uint32_t>(static_cast<uint8_t>(iData[iOffset + 1])) << 8U;
}

auto u32(const std::string& iData, const size_t iOffset) -> uint32_t {
	return u16(iData, iOffset) | u16(iData, iOffset + 2) << 16U;
}

// Names of the central directory of a zip, in order.
auto zipNames(const std::string& iZip) -> std::vector<std::string> {
	std::vector<std::string> names;
	const size_t end = iZip.size() - 22;
	size_t cursor = u32(iZip, end + 16);
	const auto count = u16(iZip, end + 10);
	for (uint32_t i = 0; i < count; ++i) {
		const auto nameLength = u16(iZip, cursor + 28);
		const auto extraLength = u16(iZip, cursor + 30);
		const auto commentLength = u16(iZip, cursor + 32);
		names.emplace_back(iZip.substr(cursor + 46, nameLength));
		cursor += 46 + nameLength + extraLength + commentLength;
	}
	return names;
}

auto makeManifest() -> ApkManifest {
	return {.package = "org.owlengine.test",
			.label = "Test Game",
			.versionName = "1.2.3",
			.versionCode = 10203,
			.minSdk = 33,
			.targetSdk = 36,
			.debuggable = false,
			.hasIcon = true};
}

class AndroidBundleFixture : public ::testing::Test {
protected:
	void SetUp() override {
		m_root = std::filesystem::temp_directory_path() / "owl_android_bundle";
		std::filesystem::remove_all(m_root);
		writeFile(m_root / "game" / "Test.owlpack", "PACK");
		writeFile(m_root / "game" / "runner.yml", "Runner: {}");
		writeFile(m_root / "game" / "export_report.yml", "Report: {}");
		// A name longer than 72 bytes once prefixed: the manifest of the JAR folds the line.
		writeFile(m_root / "game" / "textures" / "a_very_long_folder_name_to_fold_the_manifest_line" /
						  "a_very_long_file_name_too.png",
				  "PNG");
		writeFile(m_root / "runner" / "lib" / "arm64-v8a" / "libOwlGameRunner.so", "RUNNER");
		writeFile(m_root / "runner" / "lib" / "arm64-v8a" / "libc++_shared.so", "LIBCXX");
		writeFile(m_root / "icon.png", "\x89PNG fake");
		const auto key = SigningKey::loadOrCreateDebug(m_root / "keys" / "debug.p12");
		EXPECT_TRUE(key.has_value());
		m_bundle = m_root / "Test.aab";
		if (key.has_value()) {
			EXPECT_TRUE(
					writeBundle(m_root / "game", m_root / "runner", m_root / "icon.png", makeManifest(), *key, m_bundle)
							.has_value());
		}
	}

	void TearDown() override { std::filesystem::remove_all(m_root); }

	std::filesystem::path m_root;
	std::filesystem::path m_bundle;
};

}// namespace

TEST(AndroidBundle, TheConfigNamesTheTool) {
	const auto config = parseMessage(makeBundleConfig());
	const auto tool = parseMessage(firstOf(config, 1).bytes);
	EXPECT_FALSE(firstOf(tool, 2).text().empty());
}

TEST(AndroidBundle, TheManifestKeepsTheValuesOfTheApkManifest) {
	const auto node = parseMessage(makeProtoManifest(makeManifest()));
	const auto element = parseMessage(firstOf(node, 1).bytes);
	EXPECT_EQ(firstOf(element, 3).text(), "manifest");
	// The `android` prefix is declared once, on the root.
	const auto declaration = parseMessage(firstOf(element, 1).bytes);
	EXPECT_EQ(firstOf(declaration, 1).text(), "android");
	EXPECT_EQ(firstOf(declaration, 2).text(), "http://schemas.android.com/apk/res/android");

	std::map<std::string, std::vector<Field>> attributes;
	for (const auto* attribute: fieldsOf(element, 4)) {
		const auto fields = parseMessage(attribute->bytes);
		attributes[firstOf(fields, 2).text()] = fields;
	}
	EXPECT_EQ(firstOf(attributes["package"], 3).text(), "org.owlengine.test");
	EXPECT_EQ(firstOf(attributes["package"], 5).value, 0u);
	const auto& versionCode = attributes["versionCode"];
	EXPECT_EQ(firstOf(versionCode, 1).text(), "http://schemas.android.com/apk/res/android");
	EXPECT_EQ(firstOf(versionCode, 3).text(), "10203");
	EXPECT_EQ(firstOf(versionCode, 5).value, 0x0101021bu);
	// The typed value: a primitive holding the decimal integer.
	const auto item = parseMessage(firstOf(versionCode, 6).bytes);
	EXPECT_EQ(firstOf(parseMessage(firstOf(item, 7).bytes), 6).value, 10203u);

	std::vector<std::string> children;
	for (const auto* child: fieldsOf(element, 5))
		children.push_back(firstOf(parseMessage(firstOf(parseMessage(child->bytes), 1).bytes), 3).text());
	EXPECT_EQ(children, (std::vector<std::string>{"uses-sdk", "uses-feature", "uses-permission", "application"}));
}

TEST(AndroidBundle, TheResourcesHoldTheIconAsAFileReference) {
	const auto table = parseMessage(makeProtoResources("org.owlengine.test"));
	const auto package = parseMessage(firstOf(table, 2).bytes);
	EXPECT_EQ(firstOf(parseMessage(firstOf(package, 1).bytes), 1).value, 0x7fu);
	EXPECT_EQ(firstOf(package, 2).text(), "org.owlengine.test");
	const auto type = parseMessage(firstOf(package, 3).bytes);
	EXPECT_EQ(firstOf(type, 2).text(), "mipmap");
	const auto entry = parseMessage(firstOf(type, 3).bytes);
	EXPECT_EQ(firstOf(entry, 2).text(), "icon");
	const auto configValue = parseMessage(firstOf(entry, 6).bytes);
	const auto item = parseMessage(firstOf(parseMessage(firstOf(configValue, 2).bytes), 4).bytes);
	const auto file = parseMessage(firstOf(item, 5).bytes);
	EXPECT_EQ(firstOf(file, 1).text(), "res/mipmap/icon.png");
	EXPECT_EQ(firstOf(file, 2).value, 1u);
}

TEST_F(AndroidBundleFixture, TheBundleHoldsOneBaseModuleSignedAsAJar) {
	const auto content = readFile(m_bundle);
	ASSERT_GT(content.size(), 22u);
	EXPECT_EQ(u32(content, content.size() - 22), 0x06054b50u);
	const auto names = zipNames(content);
	ASSERT_GE(names.size(), 3u);
	// The signature files come first, as a JAR lists them.
	EXPECT_EQ(names[0], "META-INF/MANIFEST.MF");
	EXPECT_EQ(names[1], "META-INF/CERT.SF");
	EXPECT_EQ(names[2], "META-INF/CERT.RSA");
	for (const auto* expected:
		 {"BundleConfig.pb", "base/manifest/AndroidManifest.xml", "base/resources.pb", "base/res/mipmap/icon.png",
		  "base/lib/arm64-v8a/libOwlGameRunner.so", "base/lib/arm64-v8a/libc++_shared.so", "base/assets/Test.owlpack",
		  "base/assets/runner.yml", "base/assets/owl_assets.txt"})
		EXPECT_NE(std::ranges::find(names, expected), names.end()) << expected;
	EXPECT_EQ(std::ranges::find(names, "base/assets/export_report.yml"), names.end());
}

TEST_F(AndroidBundleFixture, AReleaseBundleIsSignedWithTheKeystoreOfTheSettings) {
	ASSERT_TRUE(SigningKey::loadOrCreateDebug(m_root / "keys" / "release.p12").has_value());
	Project project;
	project.name = "Test Game";
	ExportSigning signing;
	signing.androidKeystore = (m_root / "keys" / "release.p12").string();
	signing.androidPassword = "nope";
	const auto wrong = GamePackager::writeAndroidBundle(project, m_root / "game", m_root / "runner", signing);
	ASSERT_FALSE(wrong.has_value());
	EXPECT_EQ(wrong.error(), BundleError::Signing);
	signing.androidPassword = "android";
	const auto bundle = GamePackager::writeAndroidBundle(project, m_root / "game", m_root / "runner", signing);
	ASSERT_TRUE(bundle.has_value());
	EXPECT_EQ(bundle->filename().string(), "game.aab");
	EXPECT_TRUE(std::filesystem::is_regular_file(*bundle));
	EXPECT_FALSE(getErrorMessage(BundleError::NoRunner).empty());
}

TEST_F(AndroidBundleFixture, WithoutRunnerNoBundleIsWritten) {
	const auto key = SigningKey::loadOrCreateDebug(m_root / "keys" / "debug.p12");
	ASSERT_TRUE(key.has_value());
	const auto output = m_root / "none.aab";
	const auto noRunner = writeBundle(m_root / "game", m_root / "nowhere", {}, makeManifest(), *key, output);
	ASSERT_FALSE(noRunner.has_value());
	EXPECT_EQ(noRunner.error(), BundleError::NoRunner);
	const auto noGame = writeBundle(m_root / "nothing", m_root / "runner", {}, makeManifest(), *key, output);
	ASSERT_FALSE(noGame.has_value());
	EXPECT_EQ(noGame.error(), BundleError::NoGame);
	EXPECT_FALSE(std::filesystem::exists(output));
}

#ifndef OWL_PLATFORM_WINDOWS
TEST_F(AndroidBundleFixture, TheJarSignatureVerifiesWithOpenSsl) {
	if (!isInstalled("openssl") || !isInstalled("unzip"))
		GTEST_SKIP() << "openssl or unzip is not installed.";
	const auto out = m_root / "jar";
	std::filesystem::create_directories(out);
	const auto unzip = std::format("unzip -q -o '{}' 'META-INF/*' -d '{}'", m_bundle.string(), out.string());
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the bundle against the system tools.
	ASSERT_EQ(std::system(unzip.c_str()), 0);
	const auto sf = readFile(out / "META-INF" / "CERT.SF");
	const auto manifest = readFile(out / "META-INF" / "MANIFEST.MF");
	// The PKCS #7 block signs the signature file: OpenSSL, not this writer, checks it (the certificate is self-signed).
	const auto verify =
			std::format("openssl smime -verify -binary -inform DER -in '{}' -content '{}' -noverify -out /dev/null "
						"2> '{}'",
						(out / "META-INF" / "CERT.RSA").string(), (out / "META-INF" / "CERT.SF").string(),
						(out / "openssl.log").string());
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the bundle against the system tools.
	ASSERT_EQ(std::system(verify.c_str()), 0) << readFile(out / "openssl.log");

	// The signature file holds the digest of the whole manifest, then of each manifest section.
	EXPECT_NE(sf.find("SHA-256-Digest-Manifest: " + sha256Base64(manifest)), std::string::npos);
	auto unfold = [](std::string iText) -> std::string {
		for (size_t at = iText.find("\r\n "); at != std::string::npos; at = iText.find("\r\n ", at)) iText.erase(at, 3);
		return iText;
	};
	const auto folded = unfold(sf);
	size_t checked = 0;
	for (size_t start = manifest.find("\r\n\r\n") + 4; start < manifest.size();) {
		const auto end = manifest.find("\r\n\r\n", start) + 4;
		const auto section = manifest.substr(start, end - start);
		const auto flat = unfold(section);
		const auto name = flat.substr(6, flat.find("\r\n") - 6);
		const auto digest = std::format("Name: {}\r\nSHA-256-Digest: {}\r\n", name, sha256Base64(section));
		EXPECT_NE(folded.find(digest), std::string::npos) << name;
		++checked;
		start = end;
	}
	EXPECT_GE(checked, 9u);
	// The long name is folded in the manifest, none of its lines passes 72 bytes.
	EXPECT_NE(manifest.find("\r\n "), std::string::npos);
	size_t lineStart = 0;
	for (size_t at = manifest.find("\r\n"); at != std::string::npos;
		 lineStart = at + 2, at = manifest.find("\r\n", lineStart))
		EXPECT_LE(at - lineStart, 72u);
}
#endif

#ifndef OWL_PLATFORM_WINDOWS
TEST_F(AndroidBundleFixture, BundletoolAcceptsTheBundle) {
	// The Android build image carries bundletool and a JDK; elsewhere the case is skipped.
	const char* home = std::getenv("ANDROID_HOME");
	const auto jar = home != nullptr ? std::filesystem::path{home} / "bundletool.jar" : std::filesystem::path{};
	if (jar.empty() || !std::filesystem::is_regular_file(jar) || !isInstalled("java"))
		GTEST_SKIP() << "bundletool is not installed.";
	const auto log = (m_root / "bundletool.log").string();
	const auto validate =
			std::format("java -jar '{}' validate --bundle='{}' > '{}' 2>&1", jar.string(), m_bundle.string(), log);
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the bundle against bundletool.
	ASSERT_EQ(std::system(validate.c_str()), 0) << readFile(log);
	// Building the APKs of the bundle goes through the manifest, the resources and the module layout.
	const auto build = std::format("java -jar '{}' build-apks --bundle='{}' --output='{}' --mode=universal > '{}' 2>&1",
								   jar.string(), m_bundle.string(), (m_root / "out.apks").string(), log);
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the bundle against bundletool.
	ASSERT_EQ(std::system(build.c_str()), 0) << readFile(log);
	EXPECT_TRUE(std::filesystem::is_regular_file(m_root / "out.apks"));
}
#endif
