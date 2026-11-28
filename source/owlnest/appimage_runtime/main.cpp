/**
 * @file main.cpp
 * @author Silmaen
 * @date 28/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

// Runtime of an Owl AppImage (an ELF followed by a SquashFS image): unpacks it once per game version, runs `AppRun`, no FUSE.

#include "packaging/SquashFsReader.h"

#include <elf.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

// Written in an unpacked folder once complete: a folder without it is an interrupted unpacking.
constexpr std::string_view g_doneMark = ".owl-unpacked";
constexpr int g_exitFailure = 127;

void say(const std::string& iMessage) { std::fputs((iMessage + "\n").c_str(), stderr); }

// Where the image starts: the end of the section header table, the end of this executable, as every AppImage runtime.
auto getImageOffset(const fs::path& iSelf, uint64_t& oOffset) -> bool {
	std::ifstream in(iSelf, std::ios::binary);
	Elf64_Ehdr header{};
	in.read(reinterpret_cast<char*>(&header), sizeof(header));
	if (!in || std::memcmp(header.e_ident, ELFMAG, SELFMAG) != 0 || header.e_ident[EI_CLASS] != ELFCLASS64)
		return false;
	oOffset = header.e_shoff + static_cast<uint64_t>(header.e_shentsize) * header.e_shnum;
	return true;
}

auto getCacheRoot() -> fs::path {
	if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache != nullptr && *cache != '\0')
		return fs::path{cache} / "owl-appimage";
	if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
		return fs::path{home} / ".cache" / "owl-appimage";
	std::error_code ec;
	return fs::temp_directory_path(ec) / "owl-appimage";
}

// The folder holding the unpacked game, made when missing.
auto prepareAppDir(const fs::path& iSelf, const uint64_t iOffset, fs::path& oAppDir) -> bool {
	std::string error;
	const auto id = owl::nest::packaging::getSquashFsId(iSelf, iOffset, error);
	if (id.empty()) {
		say("AppImage: " + error + ".");
		return false;
	}
	const auto root = getCacheRoot();
	oAppDir = root / id;
	std::error_code ec;
	if (fs::exists(oAppDir / g_doneMark, ec))
		return true;
	const auto staging = root / (".unpacking-" + std::to_string(getpid()));
	fs::remove_all(staging, ec);
	fs::create_directories(root, ec);
	if (!owl::nest::packaging::extractSquashFs(iSelf, iOffset, staging, error)) {
		say("AppImage: cannot unpack the game: " + error + ".");
		fs::remove_all(staging, ec);
		return false;
	}
	{ const std::ofstream marker(staging / g_doneMark); }
	fs::rename(staging, oAppDir, ec);
	if (ec) {
		// Another instance unpacked the same version first.
		fs::remove_all(staging, ec);
		return fs::exists(oAppDir / g_doneMark, ec);
	}
	return true;
}

// Unpacks the game when needed and runs it; exits only when it could not.
auto run(const int iArgc, char** iArgv) -> int {
	std::error_code ec;
	const auto self = fs::read_symlink("/proc/self/exe", ec);
	uint64_t offset = 0;
	if (ec || !getImageOffset(self, offset)) {
		say("AppImage: cannot read this executable.");
		return g_exitFailure;
	}
	std::vector<char*> arguments;
	bool extractOnly = false;
	for (int i = 0; i < iArgc; ++i) {
		const std::string_view argument{iArgv[i]};
		if (i > 0 && argument == "--appimage-offset") {
			std::println("{}", offset);
			return 0;
		}
		if (i > 0 && argument == "--appimage-version") {
			std::println("OwlAppImageRuntime 1");
			return 0;
		}
		if (i > 0 && argument == "--appimage-extract") {
			extractOnly = true;
			continue;
		}
		if (i > 0 && argument == "--appimage-extract-and-run")
			continue;
		arguments.push_back(iArgv[i]);
	}
	if (extractOnly) {
		std::string error;
		if (!owl::nest::packaging::extractSquashFs(self, offset, "squashfs-root", error)) {
			say("AppImage: cannot unpack the game: " + error + ".");
			return g_exitFailure;
		}
		return 0;
	}
	fs::path appDir;
	if (!prepareAppDir(self, offset, appDir))
		return g_exitFailure;
	const auto appRun = (appDir / "AppRun").string();
	setenv("APPIMAGE", self.c_str(), 1);
	setenv("APPDIR", appDir.c_str(), 1);
	setenv("ARGV0", iArgv[0], 1);
	setenv("OWD", fs::current_path(ec).c_str(), 1);
	arguments[0] = const_cast<char*>(appRun.c_str());
	arguments.push_back(nullptr);
	execv(appRun.c_str(), arguments.data());
	say("AppImage: cannot start '" + appRun + "'.");
	return g_exitFailure;
}

}// namespace

auto main(const int iArgc, char** iArgv) -> int {
	try {
		return run(iArgc, iArgv);
	} catch (...) { std::fputs("AppImage: unexpected error.\n", stderr); }
	return g_exitFailure;
}
