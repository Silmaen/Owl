/**
 * @file Chunk_test.cpp
 * @author Silmaen
 * @date 03/06/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <data/voxel/BlockRunLength.h>
#include <data/voxel/Chunk.h>

#include <cstdint>
#include <string>

using namespace owl;
using namespace owl::data::voxel;

namespace {
class ChunkFixture : public testing::Test {
protected:
	static void SetUpTestSuite() { core::Log::init(core::Log::Level::Off); }
};
}// namespace

TEST_F(ChunkFixture, DefaultIsAirAndClean) {
	const Chunk chunk;
	EXPECT_FALSE(chunk.isDirty());
	EXPECT_TRUE(chunk.isEmpty());
	EXPECT_EQ(chunk.getBlock(0, 0, 0), g_AirBlock);
	EXPECT_EQ(chunk.getBlock(15, 15, 15), g_AirBlock);
	EXPECT_EQ(chunk.getBlocks().size(), g_ChunkVolume);
}

TEST_F(ChunkFixture, SetBlockStoresAndDirties) {
	Chunk chunk;
	chunk.setBlock(1, 2, 3, 5);
	EXPECT_EQ(chunk.getBlock(1, 2, 3), 5u);
	EXPECT_TRUE(chunk.isDirty());
	EXPECT_FALSE(chunk.isEmpty());
}

TEST_F(ChunkFixture, SetSameValueDoesNotDirty) {
	Chunk chunk;
	chunk.setBlock(0, 0, 0, g_AirBlock);
	EXPECT_FALSE(chunk.isDirty());
}

TEST_F(ChunkFixture, OutOfRangeIgnored) {
	Chunk chunk;
	chunk.setBlock(-1, 0, 0, 7);
	chunk.setBlock(16, 0, 0, 7);
	chunk.setBlock(0, 0, 16, 7);
	EXPECT_FALSE(chunk.isDirty());
	EXPECT_EQ(chunk.getBlock(-1, 0, 0), g_AirBlock);
	EXPECT_EQ(chunk.getBlock(0, 16, 0), g_AirBlock);
}

TEST_F(ChunkFixture, FillThenClean) {
	Chunk chunk;
	chunk.fill(4);
	EXPECT_TRUE(chunk.isDirty());
	EXPECT_FALSE(chunk.isEmpty());
	EXPECT_EQ(chunk.getBlock(7, 7, 7), 4u);
	chunk.markClean();
	EXPECT_FALSE(chunk.isDirty());
}

TEST_F(ChunkFixture, CoordIsStored) {
	const Chunk chunk{math::vec3i{2, -3, 4}};
	EXPECT_EQ(chunk.getCoord().x(), 2);
	EXPECT_EQ(chunk.getCoord().y(), -3);
	EXPECT_EQ(chunk.getCoord().z(), 4);
}

TEST_F(ChunkFixture, LocalIndexLayout) {
	EXPECT_EQ(localIndex(0, 0, 0), 0u);
	EXPECT_EQ(localIndex(1, 0, 0), 1u);
	EXPECT_EQ(localIndex(0, 0, 1), g_ChunkSize);
	EXPECT_EQ(localIndex(0, 1, 0), g_ChunkSize * g_ChunkSize);
}

TEST_F(ChunkFixture, EncodeDecodeRoundTrip) {
	Chunk chunk;
	for (int32_t i = 0; i < static_cast<int32_t>(g_ChunkSize); ++i) chunk.setBlock(i, 0, 0, static_cast<BlockId>(i));
	chunk.setBlock(5, 5, 5, 99);
	const std::string encoded = chunk.encode();
	Chunk restored;
	ASSERT_TRUE(restored.decode(encoded));
	EXPECT_FALSE(restored.isDirty());
	for (int32_t i = 0; i < static_cast<int32_t>(g_ChunkSize); ++i)
		EXPECT_EQ(restored.getBlock(i, 0, 0), static_cast<BlockId>(i));
	EXPECT_EQ(restored.getBlock(5, 5, 5), 99u);
	EXPECT_EQ(restored.getBlocks(), chunk.getBlocks());
}

TEST_F(ChunkFixture, EncodeEmptyChunkIsSingleRun) {
	const Chunk chunk;
	EXPECT_EQ(chunk.encode(), std::to_string(g_ChunkVolume) + "x0");
}

TEST_F(ChunkFixture, DecodeRejectsShortRun) {
	Chunk chunk;
	EXPECT_FALSE(chunk.decode("10x1"));
}

TEST_F(ChunkFixture, MetaDefaultsToZero) {
	const Chunk chunk;
	EXPECT_EQ(chunk.getMeta(0, 0, 0), g_DefaultMeta);
	EXPECT_EQ(chunk.getMetadata().size(), g_ChunkVolume);
}

TEST_F(ChunkFixture, SetBlockStoresMetaAndDirties) {
	Chunk chunk;
	const PackedMeta meta = packMeta({.orientation = BlockOrientation::AxisX, .state = 7});
	chunk.setBlock(1, 2, 3, 5, meta);
	EXPECT_EQ(chunk.getBlock(1, 2, 3), 5u);
	EXPECT_EQ(chunk.getMeta(1, 2, 3), meta);
	EXPECT_TRUE(chunk.isDirty());
}

TEST_F(ChunkFixture, SetMetaOnlyDirtiesOnChange) {
	Chunk chunk;
	chunk.setBlock(0, 0, 0, 4);
	chunk.markClean();
	chunk.setMeta(0, 0, 0, packMeta({.orientation = BlockOrientation::Yaw180, .state = 0}));
	EXPECT_TRUE(chunk.isDirty());
	EXPECT_EQ(unpackMeta(chunk.getMeta(0, 0, 0)).orientation, BlockOrientation::Yaw180);
	chunk.markClean();
	chunk.setMeta(0, 0, 0, packMeta({.orientation = BlockOrientation::Yaw180, .state = 0}));
	EXPECT_FALSE(chunk.isDirty());
}

TEST_F(ChunkFixture, FillResetsMeta) {
	Chunk chunk;
	chunk.setBlock(2, 2, 2, 9, packMeta({.orientation = BlockOrientation::AxisZ, .state = 3}));
	chunk.fill(1);
	EXPECT_EQ(chunk.getMeta(2, 2, 2), g_DefaultMeta);
}

TEST_F(ChunkFixture, EncodeDecodeCarriesMeta) {
	Chunk chunk;
	const PackedMeta a = packMeta({.orientation = BlockOrientation::AxisX, .state = 12});
	const PackedMeta b = packMeta({.orientation = BlockOrientation::YawCw90, .state = 0});
	chunk.setBlock(0, 0, 0, 3, a);
	chunk.setBlock(1, 0, 0, 3, b);
	chunk.setBlock(2, 0, 0, 3, g_DefaultMeta);
	const std::string encoded = chunk.encode();
	Chunk restored;
	ASSERT_TRUE(restored.decode(encoded));
	EXPECT_EQ(restored.getMeta(0, 0, 0), a);
	EXPECT_EQ(restored.getMeta(1, 0, 0), b);
	EXPECT_EQ(restored.getMeta(2, 0, 0), g_DefaultMeta);
	EXPECT_EQ(restored.getMetadata(), chunk.getMetadata());
}

TEST_F(ChunkFixture, LegacyEncodingDecodesToDefaultMeta) {
	// An id-only run string (no ":meta" suffix) decodes, with default metadata everywhere.
	Chunk chunk;
	const std::string legacy = std::to_string(g_ChunkVolume - 1) + "x0 1x5";
	ASSERT_TRUE(chunk.decode(legacy));
	EXPECT_EQ(chunk.getBlock(g_ChunkSize - 1, g_ChunkSize - 1, g_ChunkSize - 1), 5u);
	EXPECT_EQ(chunk.getMeta(g_ChunkSize - 1, g_ChunkSize - 1, g_ChunkSize - 1), g_DefaultMeta);
}

TEST_F(ChunkFixture, EncodeOmitsMetaSuffixWhenDefault) {
	// All-default metadata must produce byte-identical output to the id-only form.
	Chunk chunk;
	chunk.setBlock(0, 0, 0, 7);
	EXPECT_EQ(chunk.encode().find(':'), std::string::npos);
}

TEST_F(ChunkFixture, IsEmptyTracksEveryWrite) {
	Chunk chunk;
	chunk.setBlock(1, 1, 1, 3);
	chunk.setBlock(2, 1, 1, 3);
	EXPECT_FALSE(chunk.isEmpty());
	chunk.setBlock(1, 1, 1, 4);
	chunk.setBlock(1, 1, 1, g_AirBlock);
	EXPECT_FALSE(chunk.isEmpty());
	chunk.setBlock(2, 1, 1, g_AirBlock);
	EXPECT_TRUE(chunk.isEmpty());
	chunk.fill(2);
	EXPECT_FALSE(chunk.isEmpty());
	chunk.fill(g_AirBlock);
	EXPECT_TRUE(chunk.isEmpty());
	Chunk source;
	source.setBlock(5, 5, 5, 9);
	Chunk decoded;
	ASSERT_TRUE(decoded.decode(source.encode()));
	EXPECT_FALSE(decoded.isEmpty());
	ASSERT_TRUE(decoded.decode(Chunk{}.encode()));
	EXPECT_TRUE(decoded.isEmpty());
}

TEST_F(ChunkFixture, RevisionChangesOnlyWithContent) {
	Chunk chunk;
	const uint64_t initial = chunk.getRevision();
	EXPECT_NE(initial, 0u);
	EXPECT_EQ(chunk.getRevision(), initial);
	chunk.setBlock(1, 2, 3, g_AirBlock);
	EXPECT_EQ(chunk.getRevision(), initial);
	chunk.setBlock(1, 2, 3, 5);
	const uint64_t written = chunk.getRevision();
	EXPECT_NE(written, initial);
	chunk.setMeta(1, 2, 3, 2);
	const uint64_t meta = chunk.getRevision();
	EXPECT_NE(meta, written);
	chunk.markDirty();
	EXPECT_NE(chunk.getRevision(), meta);
	chunk.markClean();
	const uint64_t cleaned = chunk.getRevision();
	EXPECT_EQ(chunk.getRevision(), cleaned);
	chunk.fill(1);
	EXPECT_NE(chunk.getRevision(), cleaned);
}

TEST_F(ChunkFixture, RevisionsAreUniqueAndCopiesKeepThem) {
	const Chunk first;
	const Chunk second;
	EXPECT_NE(first.getRevision(), second.getRevision());
	const Chunk copy{first};
	EXPECT_EQ(copy.getRevision(), first.getRevision());
	Chunk edited{first};
	edited.setBlock(0, 0, 0, 1);
	EXPECT_NE(edited.getRevision(), first.getRevision());
	EXPECT_NE(edited.getRevision(), second.getRevision());
}

TEST_F(ChunkFixture, AUniformChunkStoresNoGrid) {
	Chunk chunk;
	EXPECT_TRUE(chunk.isUniform());
	EXPECT_LT(chunk.getStorageSize(), 16u);
	chunk.fill(3);
	EXPECT_TRUE(chunk.isUniform());
	EXPECT_EQ(chunk.getBlock(7, 7, 7), 3);
	chunk.setBlock(1, 2, 3, 5);
	EXPECT_FALSE(chunk.isUniform());
	EXPECT_LE(chunk.getStorageSize(), g_ChunkVolume + 64u);
	chunk.setBlock(1, 2, 3, 3);
	Chunk restored;
	ASSERT_TRUE(restored.decode(chunk.encode()));
	EXPECT_TRUE(restored.isUniform());
	EXPECT_EQ(restored.getBlock(1, 2, 3), 3);
}

TEST_F(ChunkFixture, ManyDistinctCellsWidenThePaletteAndKeepEveryValue) {
	Chunk chunk;
	for (uint32_t i = 0; i < 600; ++i)
		chunk.setBlock(static_cast<int32_t>(i % 16), static_cast<int32_t>(i / 256), static_cast<int32_t>((i / 16) % 16),
					   static_cast<BlockId>(i + 1), static_cast<PackedMeta>(i));
	for (uint32_t i = 0; i < 600; ++i) {
		const auto x = static_cast<int32_t>(i % 16);
		const auto y = static_cast<int32_t>(i / 256);
		const auto z = static_cast<int32_t>((i / 16) % 16);
		ASSERT_EQ(chunk.getBlock(x, y, z), static_cast<BlockId>(i + 1));
		ASSERT_EQ(chunk.getMeta(x, y, z), static_cast<PackedMeta>(i));
	}
	EXPECT_GT(chunk.getStorageSize(), 2u * g_ChunkVolume);
	// Overwriting cells many times reuses the palette instead of growing it without end.
	for (uint32_t round = 0; round < 200; ++round)
		for (int32_t x = 0; x < 16; ++x)
			chunk.setBlock(x, 15, 15, static_cast<BlockId>(1000 + round * 16 + static_cast<uint32_t>(x)));
	EXPECT_EQ(chunk.getBlock(3, 15, 15), static_cast<BlockId>(1000 + 199 * 16 + 3));
	EXPECT_EQ(chunk.getBlock(5, 0, 0), static_cast<BlockId>(6));
	const Chunk copy = chunk;
	EXPECT_EQ(copy.getBlocks(), chunk.getBlocks());
	EXPECT_EQ(copy.getMetadata(), chunk.getMetadata());
}

TEST(Chunk, EncodeMatchesTheRunsOfTheFullGrids) {
	Chunk chunk;
	for (int32_t i = 0; i < 40; ++i)
		chunk.setBlock(i % 32, i / 32, 3, static_cast<BlockId>(1 + i % 7), static_cast<PackedMeta>(i % 3 == 0 ? 5 : 0));
	EXPECT_EQ(chunk.encode(), encodeBlockRuns(chunk.getBlocks(), chunk.getMetadata()));
	for (int32_t i = 0; i < 300; ++i) chunk.setBlock(i % 32, 10, i / 32, static_cast<BlockId>(100 + i));
	EXPECT_EQ(chunk.encode(), encodeBlockRuns(chunk.getBlocks(), chunk.getMetadata()));
}
