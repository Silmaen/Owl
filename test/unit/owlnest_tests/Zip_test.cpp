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

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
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
