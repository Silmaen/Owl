/**
 * @file TarGz.cpp
 * @author Silmaen
 * @date 27/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "TarGz.h"

#include "FileMode.h"

#include <core/Core.h>
#include <core/Log.h>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace owl::nest::packaging {

namespace {

constexpr size_t g_tarBlock = 512;

// Octal value of a tar header field.
auto octal(const std::string_view iField) -> uint64_t {
	uint64_t value = 0;
	for (const char c: iField) {
		if (c < '0' || c > '7')
			break;
		value = value * 8 + static_cast<uint64_t>(c - '0');
	}
	return value;
}

// A `key=value` record of a PAX extended header (`<length> path=<name>\n`); empty on a malformed record.
auto paxValue(const std::string& iRecords, const std::string_view iKey) -> std::string {
	size_t pos = 0;
	while (pos < iRecords.size()) {
		const auto space = iRecords.find(' ', pos);
		if (space == std::string::npos || space == pos)
			break;
		size_t length = 0;
		const char* digits = iRecords.data() + pos;
		if (const auto [end, error] = std::from_chars(digits, iRecords.data() + space, length);
			error != std::errc{} || end != iRecords.data() + space)
			break;
		// The record holds its length, a space, `key=value` and a newline.
		if (length < space - pos + 2 || length > iRecords.size() - pos)
			break;
		const auto record = iRecords.substr(space + 1, length - (space - pos) - 2);
		if (record.starts_with(iKey) && record.size() > iKey.size() && record[iKey.size()] == '=')
			return record.substr(iKey.size() + 1);
		pos += length;
	}
	return {};
}

// A path of the archive that stays inside the destination.
auto safePath(const std::string& iName) -> bool {
	const std::filesystem::path path{iName};
	if (path.is_absolute() || path.has_root_name() || path.has_root_directory())
		return false;
	return std::ranges::none_of(path, [](const auto& iPart) -> bool { return iPart == ".."; });
}

// A text field of a tar header, up to its first NUL.
auto field(const std::string_view iHeader, const size_t iOffset, const size_t iLength) -> std::string {
	const auto text = iHeader.substr(iOffset, iLength);
	return std::string{text.substr(0, text.find('\0'))};
}

auto readExactly(gzFile iFile, char* oData, const size_t iSize) -> bool {
	return gzread(iFile, oData, static_cast<unsigned>(iSize)) == static_cast<int>(iSize);
}

// The content of an entry, grown as it is read: a size the archive does not hold fails at its end, unallocated.
auto readContent(gzFile iFile, const uint64_t iSize, std::string& oContent) -> bool {
	constexpr uint64_t chunk = uint64_t{1} << 20U;
	oContent.clear();
	while (oContent.size() < iSize) {
		const auto count = static_cast<size_t>(std::min(chunk, iSize - oContent.size()));
		const auto at = oContent.size();
		oContent.resize(at + count);
		if (!readExactly(iFile, oContent.data() + at, count))
			return false;
	}
	return true;
}

// Write a right-justified, NUL-terminated octal number into a header field.
void writeOctal(char* oField, const size_t iWidth, const uint64_t iValue) {
	std::snprintf(oField, iWidth, "%0*llo", static_cast<int>(iWidth - 1), static_cast<unsigned long long>(iValue));
}

// The `name` (and `prefix`) fields of a ustar header for a relative path; false when it does not fit (> 255).
auto splitName(const std::string& iName, std::array<char, g_tarBlock>& oHeader) -> bool {
	if (iName.size() <= 100) {
		std::ranges::copy(iName, oHeader.data());
		return true;
	}
	if (iName.size() > 255)
		return false;
	// Split on a '/' so the tail fits in `name` (100) and the head in `prefix` (155).
	for (size_t split = iName.size() - 100; split < iName.size(); ++split) {
		if (iName[split] != '/')
			continue;
		const std::string prefix = iName.substr(0, split);
		const std::string base = iName.substr(split + 1);
		if (prefix.size() <= 155 && base.size() <= 100) {
			std::ranges::copy(base, oHeader.data());
			std::ranges::copy(prefix, oHeader.data() + 345);
			return true;
		}
	}
	return false;
}

// A 512-byte ustar header with its checksum; the modification time is fixed so the archive is reproducible.
auto makeHeader(const std::string& iName, const char iType, const uint64_t iSize, const bool iExecutable)
		-> std::array<char, g_tarBlock> {
	std::array<char, g_tarBlock> header{};
	splitName(iName, header);
	writeOctal(header.data() + 100, 8, iExecutable ? 0755u : 0644u);
	writeOctal(header.data() + 108, 8, 0);
	writeOctal(header.data() + 116, 8, 0);
	writeOctal(header.data() + 124, 12, iSize);
	writeOctal(header.data() + 136, 12, 0);
	header[156] = iType;
	std::ranges::copy(std::string_view{"ustar"}, header.data() + 257);
	header[263] = '0';
	header[264] = '0';
	std::ranges::fill_n(header.data() + 148, 8, ' ');
	uint32_t sum = 0;
	for (const char c: header) sum += static_cast<uint8_t>(c);
	std::snprintf(header.data() + 148, 7, "%06o", sum);
	header[155] = ' ';
	return header;
}

auto writeBlock(gzFile iFile, const char* iData, const size_t iSize) -> bool {
	return gzwrite(iFile, iData, static_cast<unsigned>(iSize)) == static_cast<int>(iSize);
}

// Append a file's bytes then pad the last block with zeros.
auto writeFileContent(gzFile iFile, const std::filesystem::path& iPath, const uint64_t iSize) -> bool {
	std::ifstream in(iPath, std::ios::binary);
	if (!in)
		return false;
	std::vector<char> buffer(size_t{1} << 16u);
	uint64_t written = 0;
	while (written < iSize &&
		   (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0)) {
		const auto got = static_cast<size_t>(in.gcount());
		if (!writeBlock(iFile, buffer.data(), got))
			return false;
		written += got;
	}
	if (written != iSize)
		return false;
	if (const auto padding = (g_tarBlock - iSize % g_tarBlock) % g_tarBlock; padding > 0) {
		const std::array<char, g_tarBlock> zeros{};
		return writeBlock(iFile, zeros.data(), padding);
	}
	return true;
}

// Write one entry of an archive under `iTarget`: a directory, a symbolic link or a regular file.
auto extractEntry(const char iType, const std::filesystem::path& iTarget, const std::string& iLink,
				  const std::string& iContent, const std::string_view iHeader, const std::string& iArchive) -> bool {
	std::error_code ec;
	if (iType == '5') {
		std::filesystem::create_directories(iTarget, ec);
		return true;
	}
	std::filesystem::create_directories(iTarget.parent_path(), ec);
	std::filesystem::remove(iTarget, ec);
	if (iType == '2') {
		if (!safePath(iLink)) {
			OWL_CORE_WARN("Packaging: Unsafe link '{}' in '{}'.", iLink, iArchive)
			return false;
		}
		std::filesystem::create_symlink(iLink, iTarget, ec);
		if (ec) {
			// A Windows account without the symbolic link privilege: the link becomes a copy of its target.
			std::filesystem::copy_file(iTarget.parent_path() / iLink, iTarget, ec);
		}
		return true;
	}
	if (iType != '0' && iType != '\0')
		return true;
	std::ofstream out(iTarget, std::ios::binary);
	out.write(iContent.data(), static_cast<std::streamsize>(iContent.size()));
	const bool ok = out.good();
	if (const auto mode = octal(iHeader.substr(100, 8)); ok && (mode & 0111u) != 0)
		std::filesystem::permissions(iTarget,
									 std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
											 std::filesystem::perms::others_exec,
									 std::filesystem::perm_options::add, ec);
	return ok;
}

// The path of the entry: the extended header's, else the prefix and name fields.
auto entryName(const std::string_view iHeader, const std::string& iLongName) -> std::string {
	if (!iLongName.empty())
		return iLongName;
	const auto prefix = field(iHeader, 345, 155);
	const auto base = field(iHeader, 0, 100);
	return prefix.empty() ? base : std::format("{}/{}", prefix, base);
}

}// namespace

auto writeTarGz(const std::filesystem::path& iSourceDir, const std::filesystem::path& iOutputFile) -> bool {
	std::error_code ec;
	if (!std::filesystem::is_directory(iSourceDir, ec)) {
		OWL_CORE_WARN("Packaging: '{}' is not a folder to archive.", iSourceDir.string())
		return false;
	}
	std::vector<std::filesystem::path> entries;
	for (const auto& entry: std::filesystem::recursive_directory_iterator(iSourceDir, ec))
		entries.push_back(entry.path());
	std::ranges::sort(entries);
	// Level 6: four times faster than 9 on a game folder, for an archive 0.5 % bigger.
	gzFile file = gzopen(iOutputFile.string().c_str(), "wb6");
	if (file == nullptr) {
		OWL_CORE_WARN("Packaging: Cannot write the archive '{}'.", iOutputFile.string())
		return false;
	}
	const auto base = iSourceDir.parent_path();
	const auto topHeader = makeHeader(iSourceDir.filename().generic_string() + "/", '5', 0, true);
	bool ok = writeBlock(file, topHeader.data(), g_tarBlock);
	for (const auto& path: entries) {
		if (!ok)
			break;
		const auto relative = std::filesystem::relative(path, base, ec).generic_string();
		const auto status = std::filesystem::symlink_status(path, ec);
		if (std::filesystem::is_directory(status)) {
			const auto header = makeHeader(relative + "/", '5', 0, true);
			ok = writeBlock(file, header.data(), g_tarBlock);
			continue;
		}
		if (!std::filesystem::is_regular_file(status)) {
			OWL_CORE_WARN("Packaging: Skipping '{}', not a regular file.", relative)
			continue;
		}
		const auto size = static_cast<uint64_t>(std::filesystem::file_size(path, ec));
		const bool executable = isExecutableFile(path);
		const auto header = makeHeader(relative, '0', size, executable);
		ok = writeBlock(file, header.data(), g_tarBlock) && writeFileContent(file, path, size);
		if (!ok)
			OWL_CORE_WARN("Packaging: Cannot archive '{}'.", relative)
	}
	if (ok) {
		const std::array<char, 2 * g_tarBlock> trailer{};
		ok = writeBlock(file, trailer.data(), trailer.size());
	}
	if (gzclose(file) != Z_OK && ok) {
		OWL_CORE_WARN("Packaging: Cannot finish the archive '{}'.", iOutputFile.string())
		ok = false;
	}
	return ok;
}

auto extractTarGz(const std::filesystem::path& iArchive, const std::filesystem::path& iDestination) -> bool {
	gzFile file = gzopen(iArchive.string().c_str(), "rb");
	if (file == nullptr) {
		OWL_CORE_WARN("Packaging: Cannot open the archive '{}'.", iArchive.string())
		return false;
	}
	std::array<char, g_tarBlock> header{};
	std::string longName;
	std::string longLink;
	bool ok = true;
	while (ok) {
		if (!readExactly(file, header.data(), g_tarBlock)) {
			OWL_CORE_WARN("Packaging: '{}' ends without its trailer.", iArchive.string())
			ok = false;
			break;
		}
		if (header[0] == '\0')
			break;
		const std::string_view view{header.data(), g_tarBlock};
		const auto size = octal(view.substr(124, 12));
		const char type = header[156];
		std::string content;
		ok = readContent(file, size, content);
		const auto padding = (g_tarBlock - size % g_tarBlock) % g_tarBlock;
		std::array<char, g_tarBlock> skip{};
		if (ok && padding > 0)
			ok = readExactly(file, skip.data(), padding);
		if (!ok) {
			OWL_CORE_WARN("Packaging: '{}' is truncated.", iArchive.string())
			break;
		}
		if (type == 'x') {
			longName = paxValue(content, "path");
			longLink = paxValue(content, "linkpath");
			continue;
		}
		if (type == 'L' || type == 'K') {
			(type == 'L' ? longName : longLink) = content.substr(0, content.find('\0'));
			continue;
		}
		if (type == 'g')
			continue;
		const std::string name = entryName(view, longName);
		const auto link = longLink.empty() ? field(view, 157, 100) : longLink;
		longName.clear();
		longLink.clear();
		if (name.empty() || !safePath(name)) {
			OWL_CORE_WARN("Packaging: Unsafe path '{}' in '{}'.", name, iArchive.string())
			ok = false;
			break;
		}
		ok = extractEntry(type, iDestination / name, link, content, view, iArchive.string());
	}
	gzclose(file);
	return ok;
}

}// namespace owl::nest::packaging
