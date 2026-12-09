/**
 * @file packChecksum_test.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <data/assets/pack/PackFormat.h>
#include <data/assets/pack/PackReader.h>
#include <data/assets/pack/PackWriter.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <vector>

using namespace owl::data::assets::pack;

namespace {

auto bytesOf(const std::string& iText) -> std::vector<uint8_t> { return {iText.begin(), iText.end()}; }

// Flip one byte of a file.
void flipByte(const std::filesystem::path& iFile, const std::streamoff iOffset) {
	std::fstream file(iFile, std::ios::in | std::ios::out | std::ios::binary);
	file.seekg(iOffset);
	char byte = 0;
	file.read(&byte, 1);
	byte = static_cast<char>(byte ^ 0x5A);
	file.seekp(iOffset);
	file.write(&byte, 1);
}

}// namespace

TEST(PackChecksum, EntryDataHashIsStableAndSensitive) {
	const std::vector<uint8_t> data = bytesOf("payload");
	EXPECT_EQ(hashEntryData(data), hashEntryData(data));
	auto changed = data;
	changed[3] ^= 1U;
	EXPECT_NE(hashEntryData(data), hashEntryData(changed));
}

TEST(PackChecksum, CorruptedEntryIsRejectedOthersStillRead) {
	for (const auto flags: {PackFlags::Default, PackFlags::None}) {
		const auto file = std::filesystem::temp_directory_path() / "owl_pack_checksum.owlpack";
		PackWriter writer;
		writer.addData(bytesOf(std::string(512, 'a')), "first.bin", AssetType::Other);
		writer.addData(bytesOf(std::string(512, 'b')), "second.bin", AssetType::Other);
		ASSERT_TRUE(writer.write(file, flags));
		{
			PackReader reader;
			ASSERT_TRUE(reader.tryOpen(file).has_value());
			ASSERT_TRUE(reader.readEntry("first.bin").has_value());
		}
		// The first entry starts right after the header.
		flipByte(file, static_cast<std::streamoff>(sizeof(PackHeader) + 1));
		PackReader reader;
		ASSERT_TRUE(reader.tryOpen(file).has_value());
		EXPECT_FALSE(reader.readEntry("first.bin").has_value());
		const auto second = reader.readEntry("second.bin");
		ASSERT_TRUE(second.has_value());
		EXPECT_EQ(*second, bytesOf(std::string(512, 'b')));
		reader.close();
		std::filesystem::remove(file);
	}
}

TEST(PackChecksum, TocKeepsTheChecksum) {
	const std::vector<TocEntry> entries{{.pathHash = hashPath("a.bin"),
										 .path = "a.bin",
										 .dataOffset = 40,
										 .dataSize = 3,
										 .originalSize = 3,
										 .assetType = AssetType::Other,
										 .checksum = 0x0123456789abcdefULL}};
	const auto toc = deserializeToc(serializeToc(entries));
	ASSERT_EQ(toc.size(), 1U);
	EXPECT_EQ(toc[0].checksum, 0x0123456789abcdefULL);
	auto truncated = serializeToc(entries);
	truncated.resize(truncated.size() - 4);
	EXPECT_TRUE(deserializeToc(truncated).empty());
}
