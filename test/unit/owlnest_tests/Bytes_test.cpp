/**
 * @file Bytes_test.cpp
 * @author Silmaen
 * @date 12/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "packaging/Bytes.h"

#include <cstdint>
#include <filesystem>

using namespace owl::nest::packaging;

TEST(PackagingBytes, LittleEndianValuesRoundTrip) {
	Bytes data;
	putU16(data, 0xBEEF);
	putU32(data, 0x01234567);
	putU64(data, 0x0123456789ABCDEFULL);
	ASSERT_EQ(data.size(), 14u);
	EXPECT_EQ(data.front(), 0xEF);
	EXPECT_EQ(readU16(data, 0), 0xBEEFu);
	EXPECT_EQ(readU32(data, 2), 0x01234567u);
	EXPECT_EQ(readLe(data.data() + 6, 8), 0x0123456789ABCDEFULL);
	setU32(data, 2, 0xCAFEBABE);
	EXPECT_EQ(readU32(data, 2), 0xCAFEBABEu);
	EXPECT_EQ(readU16(data, 0), 0xBEEFu);
}

TEST(PackagingBytes, AFileIsWrittenAndReadBack) {
	const auto root = std::filesystem::temp_directory_path() / "owl_bytes";
	std::filesystem::remove_all(root);
	const auto file = root / "sub" / "data.bin";
	const Bytes content{0, 1, 2, 255};
	ASSERT_TRUE(writeBytes(file, content));
	EXPECT_EQ(readBytes(file).value_or(Bytes{}), content);
	ASSERT_TRUE(writeBytes(file, Bytes{7}));
	EXPECT_EQ(readBytes(file).value_or(Bytes{}), Bytes{7});
	EXPECT_FALSE(readBytes(root / "missing.bin").has_value());
	// A folder in place of the file: the write fails and the folder stays.
	std::filesystem::create_directories(root / "folder");
	EXPECT_FALSE(writeBytes(root / "folder", content));
	EXPECT_TRUE(std::filesystem::is_directory(root / "folder"));
	std::filesystem::remove_all(root);
}
