/**
 * @file TarGz_test.cpp
 * @author Silmaen
 * @date 27/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "packaging/GameArchive.h"
#include "packaging/TarGz.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

using namespace owl;
using namespace owl::nest;

namespace {

void writeFile(const std::filesystem::path& iFile, const std::string_view iContent) {
	std::filesystem::create_directories(iFile.parent_path());
	std::ofstream{iFile, std::ios::binary} << iContent;
}

auto readFile(const std::filesystem::path& iFile) -> std::string {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A tar header block of a raw entry: the reader sees exactly the fields a hostile archive sets.
auto rawHeader(const std::string_view iName, const char iType, const uint64_t iSize, const std::string_view iLink = {})
		-> std::string {
	std::string header(512, '\0');
	header.replace(0, std::min<size_t>(iName.size(), 100), iName.substr(0, 100));
	std::array<char, 13> size{};
	std::snprintf(size.data(), size.size(), "%011llo", static_cast<unsigned long long>(iSize));
	header.replace(124, 11, size.data(), 11);
	header[156] = iType;
	header.replace(157, std::min<size_t>(iLink.size(), 100), iLink.substr(0, 100));
	header.replace(257, 5, "ustar");
	return header;
}

// The blocks of an entry with its content, padded to whole blocks.
auto rawEntry(const std::string_view iName, const char iType, const std::string_view iContent,
			  const std::string_view iLink = {}) -> std::string {
	auto entry = rawHeader(iName, iType, iContent.size(), iLink);
	entry += iContent;
	entry.append((512 - iContent.size() % 512) % 512, '\0');
	return entry;
}

void writeGz(const std::filesystem::path& iFile, const std::string& iTar) {
	std::filesystem::create_directories(iFile.parent_path());
	gzFile file = gzopen(iFile.string().c_str(), "wb");
	gzwrite(file, iTar.data(), static_cast<unsigned>(iTar.size()));
	gzclose(file);
}

const std::string g_trailer(1024, '\0');

class TarGzFixture : public ::testing::Test {
protected:
	void SetUp() override {
		m_root = std::filesystem::temp_directory_path() / "owl_targz";
		std::filesystem::remove_all(m_root);
		m_game = m_root / "My Game";
		writeFile(m_game / "My Game.owlpack", "PACKDATA");
		writeFile(m_game / "runner.yml", "Runner: {}");
		writeFile(m_game / "mods" / "demo.owlmod", "MODDATA");
		writeFile(m_game / "launch.sh", "#!/bin/sh\n");
		std::filesystem::permissions(m_game / "launch.sh", std::filesystem::perms::owner_exec,
									 std::filesystem::perm_options::add);
	}

	void TearDown() override { std::filesystem::remove_all(m_root); }

	std::filesystem::path m_root;
	std::filesystem::path m_game;
};

}// namespace

TEST_F(TarGzFixture, AFolderRoundTripsThroughTarGz) {
	const auto archive = m_root / "game.tar.gz";
	ASSERT_TRUE(packaging::writeTarGz(m_game, archive));
	ASSERT_TRUE(std::filesystem::exists(archive));
	EXPECT_GT(std::filesystem::file_size(archive), 0u);

	const auto out = m_root / "out";
	ASSERT_TRUE(packaging::extractTarGz(archive, out));
	// The archive holds a single top-level directory named after the folder.
	const auto top = out / "My Game";
	EXPECT_TRUE(std::filesystem::is_directory(top));
	EXPECT_EQ(readFile(top / "My Game.owlpack"), "PACKDATA");
	EXPECT_EQ(readFile(top / "runner.yml"), "Runner: {}");
	EXPECT_EQ(readFile(top / "mods" / "demo.owlmod"), "MODDATA");
	EXPECT_EQ(readFile(top / "launch.sh"), "#!/bin/sh\n");
#ifndef OWL_PLATFORM_WINDOWS
	const auto perms = std::filesystem::status(top / "launch.sh").permissions();
	EXPECT_NE(perms & std::filesystem::perms::owner_exec, std::filesystem::perms::none);
	EXPECT_EQ(std::filesystem::status(top / "runner.yml").permissions() & std::filesystem::perms::owner_exec,
			  std::filesystem::perms::none);
	// The archive is a standard tar.gz a player extracts with the system tools.
	const auto listing = m_root / "listing.txt";
	const auto command = std::format("tar tzf '{}' > '{}'", archive.string(), listing.string());
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the archive against GNU tar.
	ASSERT_EQ(std::system(command.c_str()), 0);
	EXPECT_NE(readFile(listing).find("My Game/launch.sh"), std::string::npos);
#endif
}

TEST_F(TarGzFixture, WriteFailsOnAMissingFolder) {
	EXPECT_FALSE(packaging::writeTarGz(m_root / "nowhere", m_root / "x.tar.gz"));
}

TEST_F(TarGzFixture, ALinuxExportIsArchivedBesideTheFolder) {
	using data::assets::pack::ExportTarget;
	const auto result = packaging::archiveExportedGame(ExportTarget::LinuxX64, m_game, m_root / "no_runner");
	ASSERT_EQ(result.files.size(), 1u);
	EXPECT_EQ(result.files.front(), std::filesystem::path{m_game} += ".tar.gz");
	EXPECT_TRUE(std::filesystem::exists(result.files.front()));
	// Without the AppImage runtime of the target the archive still comes, and the report says what is missing.
	ASSERT_EQ(result.warnings.size(), 1u);
	EXPECT_NE(result.warnings.front().find("AppImage"), std::string::npos);
	EXPECT_EQ(packaging::archiveExportedGame(ExportTarget::LinuxArm64, m_game, m_root / "no_runner").files.size(), 1u);
}

TEST_F(TarGzFixture, TargetsWithoutADistributableArchiveGiveNothing) {
	using data::assets::pack::ExportTarget;
	for (const auto target: {ExportTarget::Android, ExportTarget::Web}) {
		const auto result = packaging::archiveExportedGame(target, m_game, m_root);
		EXPECT_TRUE(result.files.empty());
		EXPECT_TRUE(result.warnings.empty());
	}
}

TEST_F(TarGzFixture, AnEntryLeavingTheDestinationIsRefused) {
	const auto archive = m_root / "hostile.tar.gz";
	for (const auto* name: {"../outside.txt", "/tmp/owl_outside.txt", "sub/../../outside.txt"}) {
		writeGz(archive, rawEntry(name, '0', "evil") + g_trailer);
		EXPECT_FALSE(packaging::extractTarGz(archive, m_root / "out")) << name;
	}
	writeGz(archive, rawEntry("link", '2', "", "../../etc") + g_trailer);
	EXPECT_FALSE(packaging::extractTarGz(archive, m_root / "out"));
	EXPECT_FALSE(std::filesystem::exists(m_root / "outside.txt"));
}

TEST_F(TarGzFixture, ASizeTheArchiveDoesNotHoldFails) {
	const auto archive = m_root / "hostile.tar.gz";
	// 8 GiB announced, a few bytes held: the read fails at the end of the stream, nothing that big is allocated.
	writeGz(archive, rawHeader("big.bin", '0', 077777777777ULL) + std::string(512, 'x'));
	EXPECT_FALSE(packaging::extractTarGz(archive, m_root / "out"));
	writeGz(archive, rawEntry("file.txt", '0', "content"));
	EXPECT_FALSE(packaging::extractTarGz(archive, m_root / "out"));
	EXPECT_FALSE(packaging::extractTarGz(m_root / "missing.tar.gz", m_root / "out"));
}

TEST_F(TarGzFixture, MalformedPaxRecordsAreIgnored) {
	const auto archive = m_root / "pax.tar.gz";
	for (const auto* records: {"abc path=x\n", "0 path=x\n", "99999 path=x\n", "3 path=x\n", " path=x\n"}) {
		writeGz(archive, rawEntry("pax", 'x', records) + rawEntry("plain.txt", '0', "plain") + g_trailer);
		std::filesystem::remove_all(m_root / "out");
		ASSERT_TRUE(packaging::extractTarGz(archive, m_root / "out")) << records;
		EXPECT_EQ(readFile(m_root / "out" / "plain.txt"), "plain") << records;
	}
	writeGz(archive, rawEntry("pax", 'x', "19 path=long/n.txt\n") + rawEntry("short", '0', "named") + g_trailer);
	std::filesystem::remove_all(m_root / "out");
	ASSERT_TRUE(packaging::extractTarGz(archive, m_root / "out"));
	EXPECT_EQ(readFile(m_root / "out" / "long" / "n.txt"), "named");
}
