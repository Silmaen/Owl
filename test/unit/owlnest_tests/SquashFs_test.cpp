/**
 * @file SquashFs_test.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "packaging/SquashFs.h"
#include "packaging/SquashFsReader.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

using namespace owl;
using namespace owl::nest::packaging;

namespace {

void writeFile(const std::filesystem::path& iFile, const std::string_view iContent) {
	std::filesystem::create_directories(iFile.parent_path());
	std::ofstream{iFile, std::ios::binary} << iContent;
}

#ifndef OWL_PLATFORM_WINDOWS
// Whether a program is installed, as the shell sees it.
auto isInstalled(const std::string_view iProgram) -> bool {
	const auto command = std::format("command -v {} > /dev/null 2>&1", iProgram);
	// NOLINTNEXTLINE(bugprone-command-processor) The cases check the output against the tools of the machine.
	return std::system(command.c_str()) == 0;
}
#endif

auto readFile(const std::filesystem::path& iFile) -> std::string {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Incompressible bytes then a long run of zeros: stored and compressed blocks, a partial last block.
auto makeBigContent() -> std::string {
	std::string content;
	uint32_t state = 12345;
	for (size_t i = 0; i < 200000; ++i) {
		state = state * 1664525U + 1013904223U;
		content.push_back(static_cast<char>(state >> 24U));
	}
	content.append(100001, '\0');
	return content;
}

class SquashFsFixture : public ::testing::Test {
protected:
	void SetUp() override {
		m_root = std::filesystem::temp_directory_path() / "owl_squashfs";
		std::filesystem::remove_all(m_root);
		m_source = m_root / "src";
		writeFile(m_source / "hello.txt", "hello");
		writeFile(m_source / "empty.txt", "");
		writeFile(m_source / "big.bin", makeBigContent());
		writeFile(m_source / "bin" / "run.sh", "#!/bin/sh\necho run\n");
		writeFile(m_source / "sub" / "deep" / "file.txt", "deep");
		std::filesystem::create_directories(m_source / "emptydir");
		// Enough entries to span several directory headers and metadata blocks.
		for (int i = 0; i < 300; ++i)
			writeFile(m_source / "many" / std::format("file_{:03}.txt", i), std::to_string(i));
#ifndef OWL_PLATFORM_WINDOWS
		// A Windows account may not make links: the folder of a Windows export holds copies, never links.
		std::filesystem::create_symlink("hello.txt", m_source / "link");
#endif
	}

	void TearDown() override { std::filesystem::remove_all(m_root); }

	[[nodiscard]] auto writeImage(const std::filesystem::path& iImage, const std::string_view iPrefix = {}) const
			-> bool {
		SquashFsBuilder builder;
		builder.addFolder("", m_source);
		builder.addText("AppRun", "#!/bin/sh\necho app\n", true);
		std::ofstream out(iImage, std::ios::binary);
		out << iPrefix;
		return builder.write(out) && out.good();
	}

	std::filesystem::path m_root;
	std::filesystem::path m_source;
};

}// namespace

TEST_F(SquashFsFixture, AFolderRoundTripsThroughAnImage) {
	const auto image = m_root / "game.squashfs";
	ASSERT_TRUE(writeImage(image));
	EXPECT_EQ(std::filesystem::file_size(image) % 4096, 0u);

	const auto out = m_root / "out";
	std::string error;
	ASSERT_TRUE(extractSquashFs(image, 0, out, error)) << error;
	EXPECT_EQ(readFile(out / "hello.txt"), "hello");
	EXPECT_EQ(readFile(out / "empty.txt"), "");
	EXPECT_EQ(readFile(out / "big.bin"), makeBigContent());
	EXPECT_EQ(readFile(out / "bin" / "run.sh"), "#!/bin/sh\necho run\n");
	EXPECT_EQ(readFile(out / "sub" / "deep" / "file.txt"), "deep");
	EXPECT_EQ(readFile(out / "AppRun"), "#!/bin/sh\necho app\n");
	EXPECT_TRUE(std::filesystem::is_directory(out / "emptydir"));
	EXPECT_TRUE(std::filesystem::is_empty(out / "emptydir"));
	for (int i = 0; i < 300; ++i)
		EXPECT_EQ(readFile(out / "many" / std::format("file_{:03}.txt", i)), std::to_string(i));
#ifndef OWL_PLATFORM_WINDOWS
	EXPECT_TRUE(std::filesystem::is_symlink(out / "link"));
	EXPECT_EQ(std::filesystem::read_symlink(out / "link"), std::filesystem::path{"hello.txt"});
#endif
#ifndef OWL_PLATFORM_WINDOWS
	const auto exec = std::filesystem::perms::owner_exec;
	EXPECT_NE(std::filesystem::status(out / "bin" / "run.sh").permissions() & exec, std::filesystem::perms::none);
	EXPECT_NE(std::filesystem::status(out / "AppRun").permissions() & exec, std::filesystem::perms::none);
	EXPECT_EQ(std::filesystem::status(out / "hello.txt").permissions() & exec, std::filesystem::perms::none);
#endif
}

TEST_F(SquashFsFixture, AFolderListingOver64KiBRoundTrips) {
	// 2 000 names of 40 bytes: a listing of about 96 KiB, more than a basic directory inode describes.
	const auto folder = m_source / "crowd";
	for (int i = 0; i < 2000; ++i)
		writeFile(folder / std::format("a_rather_long_file_name_for_entry_{:04}.txt", i), std::to_string(i));
	const auto image = m_root / "crowd.squashfs";
	ASSERT_TRUE(writeImage(image));
	const auto out = m_root / "out";
	std::string error;
	ASSERT_TRUE(extractSquashFs(image, 0, out, error)) << error;
	EXPECT_EQ(readFile(out / "crowd" / "a_rather_long_file_name_for_entry_0000.txt"), "0");
	EXPECT_EQ(readFile(out / "crowd" / "a_rather_long_file_name_for_entry_1999.txt"), "1999");
}

TEST_F(SquashFsFixture, TheImageFollowsWhatTheStreamAlreadyHolds) {
	const auto image = m_root / "prefixed.bin";
	const std::string prefix(1000, 'P');
	ASSERT_TRUE(writeImage(image, prefix));
	const auto out = m_root / "out";
	std::string error;
	ASSERT_TRUE(extractSquashFs(image, prefix.size(), out, error)) << error;
	EXPECT_EQ(readFile(out / "hello.txt"), "hello");
	EXPECT_FALSE(extractSquashFs(image, 0, m_root / "wrong", error));
	EXPECT_FALSE(error.empty());
}

TEST_F(SquashFsFixture, TheImageIsReproducibleAndNamedByItsContent) {
	const auto first = m_root / "a.squashfs";
	const auto second = m_root / "b.squashfs";
	ASSERT_TRUE(writeImage(first));
	ASSERT_TRUE(writeImage(second));
	EXPECT_EQ(readFile(first), readFile(second));
	std::string error;
	const auto id = getSquashFsId(first, 0, error);
	EXPECT_FALSE(id.empty()) << error;
	EXPECT_EQ(id, getSquashFsId(second, 0, error));
	writeFile(m_source / "hello.txt", "hellp");
	const auto changed = m_root / "c.squashfs";
	ASSERT_TRUE(writeImage(changed));
	EXPECT_NE(id, getSquashFsId(changed, 0, error));
}

TEST_F(SquashFsFixture, ACorruptedImageIsRefused) {
	const auto image = m_root / "bad.squashfs";
	ASSERT_TRUE(writeImage(image));
	auto content = readFile(image);
	content[0] = 'X';
	writeFile(image, content);
	std::string error;
	EXPECT_FALSE(extractSquashFs(image, 0, m_root / "out", error));
	EXPECT_FALSE(error.empty());
	EXPECT_FALSE(extractSquashFs(m_root / "missing.squashfs", 0, m_root / "out2", error));
}

#ifndef OWL_PLATFORM_WINDOWS
TEST_F(SquashFsFixture, SevenZipReadsTheImage) {
	// 7-Zip is an independent SquashFS reader: it validates the format, not only this writer against its own reader.
	if (!isInstalled("7z"))
		GTEST_SKIP() << "7z is not installed.";
	const auto image = m_root / "game.squashfs";
	ASSERT_TRUE(writeImage(image));
	const auto out = m_root / "sevenzip";
	const auto command =
			std::format("7z x -y -o'{}' '{}' > '{}' 2>&1", out.string(), image.string(), (m_root / "7z.log").string());
	// NOLINTNEXTLINE(bugprone-command-processor) The test checks the image against 7-Zip.
	ASSERT_EQ(std::system(command.c_str()), 0) << readFile(m_root / "7z.log");
	EXPECT_EQ(readFile(out / "hello.txt"), "hello");
	EXPECT_EQ(readFile(out / "big.bin"), makeBigContent());
	EXPECT_EQ(readFile(out / "many" / "file_299.txt"), "299");
	EXPECT_EQ(readFile(out / "AppRun"), "#!/bin/sh\necho app\n");
}
#endif

TEST_F(SquashFsFixture, ALinkLeavingTheDestinationIsRefused) {
	for (const auto* target: {"../../outside", "/etc/passwd"}) {
		SquashFsBuilder builder;
		builder.addText("inside.txt", "inside", false);
		builder.addLink("escape", target);
		const auto image = m_root / "escape.squashfs";
		{
			std::ofstream out(image, std::ios::binary);
			ASSERT_TRUE(builder.write(out));
		}
		std::string error;
		EXPECT_FALSE(extractSquashFs(image, 0, m_root / "out", error)) << target;
		EXPECT_NE(error.find("outside"), std::string::npos) << error;
		std::filesystem::remove_all(m_root / "out");
	}
	std::error_code ec;
	std::filesystem::create_symlink("probe", m_root / "probe", ec);
	if (ec)
		GTEST_SKIP() << "Symbolic links unavailable: " << ec.message();
	SquashFsBuilder builder;
	builder.addText("sub/file.txt", "file", false);
	builder.addLink("sub/up", "../sub/file.txt");
	const auto image = m_root / "inside.squashfs";
	{
		std::ofstream out(image, std::ios::binary);
		ASSERT_TRUE(builder.write(out));
	}
	std::string error;
	EXPECT_TRUE(extractSquashFs(image, 0, m_root / "in", error)) << error;
}

TEST_F(SquashFsFixture, ATruncatedOrAlteredImageFailsCleanly) {
	const auto image = m_root / "game.squashfs";
	ASSERT_TRUE(writeImage(image));
	const auto content = readFile(image);
	const auto broken = m_root / "broken.squashfs";
	std::string error;
	writeFile(broken, content.substr(0, content.size() / 2));
	EXPECT_FALSE(extractSquashFs(broken, 0, m_root / "half", error));
	// Every altered byte of the tables either extracts or fails with a reason, under the destination only.
	for (size_t at = 96; at < content.size(); at += content.size() / 23 + 1) {
		auto altered = content;
		altered[at] = static_cast<char>(~altered[at]);
		writeFile(broken, altered);
		error.clear();
		const auto destination = m_root / "altered" / "out";
		if (!extractSquashFs(broken, 0, destination, error)) {
			EXPECT_FALSE(error.empty()) << at;
		}
		EXPECT_FALSE(std::filesystem::exists(m_root / "altered" / "outside")) << at;
		std::filesystem::remove_all(m_root / "altered");
	}
}
