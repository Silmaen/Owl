/**
 * @file AppImage_test.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "packaging/AppImage.h"
#include "packaging/GameArchive.h"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#if defined(OWL_APPIMAGE_RUNTIME) && !defined(OWL_PLATFORM_WINDOWS)

using namespace owl;
using namespace owl::nest::packaging;

namespace {

void writeFile(const std::filesystem::path& iFile, const std::string_view iContent) {
	std::filesystem::create_directories(iFile.parent_path());
	std::ofstream{iFile, std::ios::binary} << iContent;
}

auto readFile(const std::filesystem::path& iFile) -> std::string {
	std::ifstream in(iFile, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

auto run(const std::string& iCommand) -> int {
	// NOLINTNEXTLINE(bugprone-command-processor) The test runs the AppImage it wrote.
	return std::system(iCommand.c_str());
}

// An AppImage the kernel starts. Under qemu-user (the cross-compiled tests) binfmt_misc matches the whole ELF
// identification of the emulated architecture, padding included, where an AppImage keeps its `AI\x02`: a real machine
// ignores it, the emulation refuses it, so the emulated runs start a copy without the marker.
auto launchable(const std::filesystem::path& iImage) -> std::filesystem::path {
	const auto* emulated = std::getenv("QEMU_LD_PREFIX");
	if (emulated == nullptr || *emulated == '\0')
		return iImage;
	auto copy = iImage;
	copy += ".unmarked";
	std::filesystem::copy_file(iImage, copy, std::filesystem::copy_options::overwrite_existing);
	{
		std::fstream file(copy, std::ios::in | std::ios::out | std::ios::binary);
		file.seekp(8);
		file.write("\0\0\0", 3);
	}
	std::filesystem::permissions(copy, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
	return copy;
}

class AppImageFixture : public ::testing::Test {
protected:
	void SetUp() override {
		m_root = std::filesystem::temp_directory_path() / "owl_appimage";
		std::filesystem::remove_all(m_root);
		if (!std::filesystem::is_regular_file(OWL_APPIMAGE_RUNTIME))
			GTEST_SKIP() << "The AppImage runtime is not built.";
		m_game = m_root / "My Game";
		writeFile(m_game / "launch.sh",
				  "#!/bin/sh\n"
				  "HERE=\"$(cd \"$(dirname \"$0\")\" && pwd)\"\n"
				  "{ echo \"args: $*\"; echo \"here: $HERE\"; cat \"$HERE/data.txt\"; } > \"$OWL_TEST_OUT\"\n");
		writeFile(m_game / "data.txt", "payload\n");
		writeFile(m_game / "gfx" / "icon.png", "\x89PNG fake icon");
		writeFile(m_game / "runner.yml", "RunnerConfig:\n  GameName: My Game\n  Icon: gfx/icon.png\n");
		writeFile(m_game / "game_info.yml", "GameInfo:\n  Name: My Game\n  Description: A test game\n");
		m_runner = m_root / "runner";
		std::filesystem::create_directories(m_runner);
		std::filesystem::copy_file(OWL_APPIMAGE_RUNTIME, m_runner / g_appImageRuntimeName);
	}

	void TearDown() override { std::filesystem::remove_all(m_root); }

	// The AppImage of the test game.
	[[nodiscard]] auto makeImage() const -> std::filesystem::path {
		const AppImageSettings settings{.name = "My Game",
										.description = "A test game",
										.architecture = "x86_64",
										.icon = m_game / "gfx" / "icon.png",
										.runtime = m_runner / g_appImageRuntimeName};
		const auto image = m_root / "My_Game.AppImage";
		EXPECT_TRUE(writeAppImage(m_game, settings, image));
		return image;
	}

	// Starts an AppImage with a private home, cache and output file.
	[[nodiscard]] auto start(const std::filesystem::path& iImage, const std::string& iArguments) const -> int {
		std::filesystem::create_directories(m_root / "cache");
		return run(std::format("HOME='{}' XDG_CACHE_HOME='{}' OWL_TEST_OUT='{}' '{}' {}", m_root.string(),
							   (m_root / "cache").string(), (m_root / "out.txt").string(), launchable(iImage).string(),
							   iArguments));
	}

	std::filesystem::path m_root;
	std::filesystem::path m_game;
	std::filesystem::path m_runner;
};

}// namespace

TEST_F(AppImageFixture, TheImageIsAType2AppImageOnTheRuntime) {
	const auto image = makeImage();
	const auto content = readFile(image);
	const auto runtimeSize = std::filesystem::file_size(OWL_APPIMAGE_RUNTIME);
	ASSERT_GT(content.size(), runtimeSize);
	EXPECT_EQ(content.substr(0, 4), "\x7f"
									"ELF");
	EXPECT_EQ(content.substr(8, 3), std::string("AI\x02", 3));
	EXPECT_EQ(content.substr(runtimeSize, 4), "hsqs");
	EXPECT_NE(std::filesystem::status(image).permissions() & std::filesystem::perms::owner_exec,
			  std::filesystem::perms::none);
	// The offset the runtime reports is where the SquashFS image starts, as the AppImage tools expect.
	ASSERT_EQ(run(std::format("'{}' --appimage-offset > '{}'", launchable(image).string(),
							  (m_root / "offset.txt").string())),
			  0);
	EXPECT_EQ(std::stoull(readFile(m_root / "offset.txt")), runtimeSize);
}

TEST_F(AppImageFixture, TheGameStartsFromTheImageWithItsArguments) {
	const auto image = makeImage();
	ASSERT_EQ(start(image, "one two"), 0);
	const auto out = readFile(m_root / "out.txt");
	EXPECT_NE(out.find("args: one two"), std::string::npos) << out;
	EXPECT_NE(out.find("payload"), std::string::npos) << out;
	EXPECT_NE(out.find((m_root / "cache" / "owl-appimage").string()), std::string::npos) << out;
	// A second start finds the game already unpacked.
	ASSERT_EQ(start(image, "three"), 0);
	EXPECT_NE(readFile(m_root / "out.txt").find("args: three"), std::string::npos);
	size_t unpacked = 0;
	for (const auto& entry: std::filesystem::directory_iterator(m_root / "cache" / "owl-appimage")) {
		EXPECT_TRUE(std::filesystem::exists(entry.path() / ".owl-unpacked"));
		++unpacked;
	}
	EXPECT_EQ(unpacked, 1u);
}

TEST_F(AppImageFixture, ExtractUnpacksTheGameNextToTheCaller) {
	const auto image = makeImage();
	std::filesystem::create_directories(m_root / "work");
	ASSERT_EQ(run(std::format("cd '{}' && '{}' --appimage-extract", (m_root / "work").string(),
							  launchable(image).string())),
			  0);
	const auto root = m_root / "work" / "squashfs-root";
	EXPECT_TRUE(std::filesystem::is_regular_file(root / "AppRun"));
	EXPECT_EQ(readFile(root / "game" / "data.txt"), "payload\n");
	const auto desktop = readFile(root / "My_Game.desktop");
	EXPECT_NE(desktop.find("Name=My Game"), std::string::npos);
	EXPECT_NE(desktop.find("Comment=A test game"), std::string::npos);
	EXPECT_NE(desktop.find("Icon=My_Game"), std::string::npos);
	EXPECT_TRUE(std::filesystem::is_symlink(root / ".DirIcon"));
	EXPECT_TRUE(std::filesystem::is_regular_file(root / "My_Game.png"));
}

TEST_F(AppImageFixture, TheExportStepWritesTheArchiveAndTheAppImage) {
	using data::assets::pack::ExportTarget;
	const auto result = archiveExportedGame(ExportTarget::LinuxArm64, m_game, m_runner);
	EXPECT_TRUE(result.warnings.empty());
	ASSERT_EQ(result.files.size(), 2u);
	EXPECT_EQ(result.files[0].filename().string(), "My Game.tar.gz");
	EXPECT_EQ(result.files[1].filename().string(), "My Game-aarch64.AppImage");
	EXPECT_TRUE(std::filesystem::is_regular_file(result.files[1]));
}

TEST_F(AppImageFixture, ARunnerWithoutRuntimeIsRefused) {
	std::filesystem::remove(m_runner / g_appImageRuntimeName);
	const AppImageSettings settings{.name = "My Game",
									.description = {},
									.architecture = "x86_64",
									.icon = {},
									.runtime = m_runner / "nothing"};
	EXPECT_FALSE(writeAppImage(m_game, settings, m_root / "x.AppImage"));
	writeFile(m_runner / "notelf", "just text");
	const AppImageSettings notElf{.name = "My Game",
								  .description = {},
								  .architecture = "x86_64",
								  .icon = {},
								  .runtime = m_runner / "notelf"};
	EXPECT_FALSE(writeAppImage(m_game, notElf, m_root / "y.AppImage"));
}

#endif
