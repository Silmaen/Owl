/**
 * @file Zip_test.cpp
 * @author Silmaen
 * @date 11/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "packaging/GameArchive.h"
#include "packaging/Zip.h"

#include <core/expected.h>

#include <zlib.h>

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

using namespace owl;
using namespace owl::nest;

namespace {

void writeFile(const std::filesystem::path& iFile, const std::string_view iContent) {
	std::filesystem::create_directories(iFile.parent_path());
	std::ofstream{iFile, std::ios::binary} << iContent;
}

auto readBytes(const std::filesystem::path& iFile) -> packaging::Bytes {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

auto u16(const packaging::Bytes& iData, const size_t iAt) -> uint32_t {
	return static_cast<uint32_t>(iData[iAt]) | (static_cast<uint32_t>(iData[iAt + 1]) << 8U);
}

auto u32(const packaging::Bytes& iData, const size_t iAt) -> uint32_t {
	return u16(iData, iAt) | (u16(iData, iAt + 2) << 16U);
}

auto inflateRaw(const uint8_t* iData, const size_t iPacked, const size_t iSize) -> std::string {
	std::string out(iSize, '\0');
	z_stream stream{};
	inflateInit2(&stream, -15);
	stream.next_in = const_cast<Bytef*>(iData);// zlib's input is not const.
	stream.avail_in = static_cast<uInt>(iPacked);
	stream.next_out = reinterpret_cast<Bytef*>(out.data());
	stream.avail_out = static_cast<uInt>(out.size());
	const int status = inflate(&stream, Z_FINISH);
	inflateEnd(&stream);
	return status == Z_STREAM_END ? out : std::string{};
}

// Every entry of a zip, read through its central directory: name to content.
auto readZip(const packaging::Bytes& iZip) -> std::map<std::string, std::string> {
	std::map<std::string, std::string> entries;
	if (iZip.size() < 22 || u32(iZip, iZip.size() - 22) != 0x06054b50)
		return entries;
	const uint32_t count = u16(iZip, iZip.size() - 12);
	size_t at = u32(iZip, iZip.size() - 6);
	for (uint32_t index = 0; index < count && u32(iZip, at) == 0x02014b50; ++index) {
		const uint32_t packed = u32(iZip, at + 20);
		const uint32_t size = u32(iZip, at + 24);
		const uint32_t nameLength = u16(iZip, at + 28);
		const uint32_t local = u32(iZip, at + 42);
		const std::string name{reinterpret_cast<const char*>(&iZip[at + 46]), nameLength};
		const size_t data = local + 30 + u16(iZip, local + 26) + u16(iZip, local + 28);
		const bool stored = u16(iZip, at + 10) == 0;
		entries[name] = stored ? std::string{reinterpret_cast<const char*>(&iZip[data]), size}
							   : inflateRaw(&iZip[data], packed, size);
		at += 46 + nameLength + u16(iZip, at + 30) + u16(iZip, at + 32);
	}
	return entries;
}

class ZipFixture : public ::testing::Test {
protected:
	void SetUp() override {
		m_root = std::filesystem::temp_directory_path() / "owl_zip";
		std::filesystem::remove_all(m_root);
		m_game = m_root / "My Game";
		writeFile(m_game / "My Game.owlpack", "PACKDATA");
		writeFile(m_game / "runner.yml", "Runner: {}");
		writeFile(m_game / "mods" / "demo.owlmod", std::string(4096, 'm'));
	}

	void TearDown() override { std::filesystem::remove_all(m_root); }

	std::filesystem::path m_root;
	std::filesystem::path m_game;
};

}// namespace

TEST_F(ZipFixture, AFolderIsZippedUnderItsOwnName) {
	const auto archive = m_root / "game.zip";
	ASSERT_TRUE(packaging::writeZip(m_game, archive));
	const auto entries = readZip(readBytes(archive));
	ASSERT_EQ(entries.size(), 3u);
	EXPECT_EQ(entries.at("My Game/My Game.owlpack"), "PACKDATA");
	EXPECT_EQ(entries.at("My Game/runner.yml"), "Runner: {}");
	EXPECT_EQ(entries.at("My Game/mods/demo.owlmod"), std::string(4096, 'm'));
}

TEST_F(ZipFixture, TheSameFolderGivesTheSameZip) {
	ASSERT_TRUE(packaging::writeZip(m_game, m_root / "first.zip"));
	ASSERT_TRUE(packaging::writeZip(m_game, m_root / "second.zip"));
	EXPECT_EQ(readBytes(m_root / "first.zip"), readBytes(m_root / "second.zip"));
}

TEST_F(ZipFixture, AMissingFolderIsRefused) {
	EXPECT_FALSE(packaging::writeZip(m_root / "missing", m_root / "missing.zip"));
	EXPECT_FALSE(std::filesystem::exists(m_root / "missing.zip"));
}

TEST_F(ZipFixture, AWindowsExportIsZippedBesideTheGame) {
	const auto result =
			packaging::archiveExportedGame(data::assets::pack::ExportTarget::WindowsX64, m_game, m_root / "runner");
	ASSERT_EQ(result.files.size(), 1u);
	EXPECT_EQ(result.files.front(), m_root / "My Game.zip");
	EXPECT_TRUE(result.warnings.empty());
	EXPECT_EQ(readZip(readBytes(m_root / "My Game.zip")).size(), 3u);
}

TEST_F(ZipFixture, CompressedFormatsAreStored) {
	EXPECT_TRUE(packaging::isCompressedFormat("My Game.owlpack"));
	EXPECT_TRUE(packaging::isCompressedFormat("textures/Hero.PNG"));
	EXPECT_TRUE(packaging::isCompressedFormat("music/theme.ogg"));
	EXPECT_FALSE(packaging::isCompressedFormat("runner.yml"));
	EXPECT_FALSE(packaging::isCompressedFormat("libOwlEngine.so"));
	const auto archive = m_root / "game.zip";
	ASSERT_TRUE(packaging::writeZip(m_game, archive));
	const auto zip = readBytes(archive);
	// The local header of the pack, the first entry by name, says stored (method 0), its size unchanged.
	ASSERT_GT(zip.size(), 30u);
	EXPECT_EQ(u16(zip, 8), 0u);
	EXPECT_EQ(u32(zip, 18), 8u);
}

TEST_F(ZipFixture, ALargeFileIsStreamedInChunks) {
	std::string content;
	uint32_t state = 7;
	for (size_t i = 0; i < 3'000'000; ++i) {
		state = state * 1664525U + 1013904223U;
		content.push_back(static_cast<char>('a' + (state >> 28U)));
	}
	writeFile(m_game / "big.txt", content);
	const auto archive = m_root / "game.zip";
	ASSERT_TRUE(packaging::writeZip(m_game, archive));
	EXPECT_EQ(readZip(readBytes(archive)).at("My Game/big.txt"), content);
}

TEST_F(ZipFixture, ManyEntriesGetZip64Records) {
	const auto archive = m_root / "many.zip";
	constexpr uint64_t count = packaging::g_zipEntryLimit + 10;
	{
		packaging::ZipWriter zip{archive};
		for (uint64_t i = 0; i < count; ++i)
			ASSERT_TRUE(zip.add({.name = std::format("f{}", i), .content = packaging::Bytes{1, 2}, .compress = false}));
		ASSERT_TRUE(zip.finish());
	}
	const auto zip = readBytes(archive);
	const size_t end = zip.size() - 22;
	ASSERT_EQ(u32(zip, end), 0x06054b50u);
	EXPECT_EQ(u16(zip, end + 10), 0xffffu);
	// The locator before the end record points at the zip64 end record, which holds the real count.
	ASSERT_EQ(u32(zip, end - 20), 0x07064b50u);
	const size_t zip64End = u32(zip, end - 12);
	ASSERT_EQ(u32(zip, zip64End), 0x06064b50u);
	EXPECT_EQ(u32(zip, zip64End + 32), count);
#ifndef OWL_PLATFORM_WINDOWS
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the archive against 7-Zip.
	if (std::system("command -v 7z > /dev/null 2>&1") == 0) {
		const auto command = std::format("7z t '{}' > '{}' 2>&1", archive.string(), (m_root / "7z.log").string());
		// NOLINTNEXTLINE(bugprone-command-processor) The test checks the archive against 7-Zip.
		EXPECT_EQ(std::system(command.c_str()), 0);
	}
#endif
}

TEST_F(ZipFixture, WithoutZip64TooManyEntriesFailAndWriteNothing) {
	const auto archive = m_root / "small.zip";
	{
		packaging::ZipWriter zip{archive, false};
		owl::expected<void, packaging::ZipError> added;
		for (size_t i = 0; i <= packaging::g_zipEntryLimit && added; ++i)
			added = zip.add({.name = std::format("f{}", i), .content = packaging::Bytes{1}, .compress = false});
		ASSERT_FALSE(added);
		EXPECT_EQ(added.error(), packaging::ZipError::TooLarge);
		EXPECT_FALSE(zip.finish());
	}
	EXPECT_FALSE(std::filesystem::exists(archive));
	EXPECT_EQ(std::distance(std::filesystem::directory_iterator{m_root}, std::filesystem::directory_iterator{}), 1);
}

TEST_F(ZipFixture, AMissingFileFailsTheArchive) {
	packaging::ZipWriter zip{m_root / "missing.zip"};
	const auto added = zip.add({.name = "gone", .content = m_root / "gone.bin", .compress = true});
	ASSERT_FALSE(added);
	EXPECT_EQ(added.error(), packaging::ZipError::Read);
	EXPECT_FALSE(zip.isGood());
}
