/**
 * @file GameProtocol_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "network/GameProtocol.h"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::network;

TEST(GameProtocol, APlayerRoundTrips) {
	const PlayerInfo player{.id = 7,
							.name = "Ada",
							.ready = true,
							.inputType = InputType::Gamepad,
							.profile = {.cpuThreads = 12, .frameMs = 4.5f},
							.connected = false};
	ByteWriter writer;
	protocol::writePlayer(writer, player);
	ByteReader reader{writer.getBytes()};
	const auto read = protocol::readPlayer(reader);
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(read->id, 7U);
	EXPECT_EQ(read->name, "Ada");
	EXPECT_TRUE(read->ready);
	EXPECT_EQ(read->inputType, InputType::Gamepad);
	EXPECT_EQ(read->profile.cpuThreads, 12U);
	EXPECT_FLOAT_EQ(read->profile.frameMs, 4.5f);
	EXPECT_FALSE(read->connected);
}

TEST(GameProtocol, ATruncatedPlayerIsRefused) {
	ByteWriter writer;
	PlayerInfo bob;
	bob.id = 1;
	bob.name = "Bob";
	protocol::writePlayer(writer, bob);
	const auto bytes = writer.getBytes();
	for (size_t size = 0; size < bytes.size(); ++size) {
		ByteReader reader{bytes.subspan(0, size)};
		EXPECT_FALSE(protocol::readPlayer(reader).has_value()) << size;
	}
}

TEST(GameProtocol, AnUnknownInputTypeReadsAsKeyboard) {
	ByteWriter writer;
	PlayerInfo bob;
	bob.id = 1;
	bob.name = "Bob";
	protocol::writePlayer(writer, bob);
	std::vector<uint8_t> bytes{writer.getBytes().begin(), writer.getBytes().end()};
	// id (4), name length (4) and its 3 bytes, ready (1), then the input type.
	bytes[4 + 4 + 3 + 1] = 0xEE;
	ByteReader reader{bytes};
	const auto read = protocol::readPlayer(reader);
	ASSERT_TRUE(read.has_value());
	EXPECT_EQ(read->inputType, InputType::KeyboardMouse);
}

TEST(GameProtocol, ANameIsCutAtACharacterBoundary) {
	EXPECT_EQ(protocol::capPlayerName("short"), "short");
	EXPECT_EQ(protocol::capPlayerName(std::string(100, 'x')).size(), protocol::g_MaxNameBytes);
	std::string accents;
	for (int index = 0; index < 40; ++index) accents += "\xC3\xA9";// é
	const auto cut = protocol::capPlayerName(accents);
	EXPECT_LE(cut.size(), protocol::g_MaxNameBytes);
	EXPECT_EQ(cut.size() % 2, 0U);
}

TEST(GameProtocol, ValuesRoundTrip) {
	const std::vector<script::CallValue> values{script::CallValue{}, script::CallValue{true},
												script::CallValue{int64_t{-5}}, script::CallValue{2.5},
												script::CallValue{std::string{"text"}}};
	ByteWriter writer;
	for (const auto& value: values) protocol::writeValue(writer, value);
	ByteReader reader{writer.getBytes()};
	for (const auto& value: values) {
		const auto read = protocol::readValue(reader);
		ASSERT_TRUE(read.has_value());
		EXPECT_EQ(*read, value);
	}
	EXPECT_FALSE(protocol::readValue(reader).has_value());
}

TEST(GameProtocol, AVectorRoundTrips) {
	ByteWriter writer;
	protocol::writeVec3(writer, {1.f, -2.f, 3.5f});
	ByteReader reader{writer.getBytes()};
	const auto read = protocol::readVec3(reader);
	ASSERT_TRUE(read.has_value());
	EXPECT_FLOAT_EQ(read->y(), -2.f);
	EXPECT_FALSE(protocol::readVec3(reader).has_value());
}

TEST(GameProtocol, RandomBytesNeverReadPastTheEnd) {
	std::mt19937 random{1234};// NOLINT(bugprone-random-generator-seed): a fixed seed keeps the test reproducible
	std::uniform_int_distribution<int> byte{0, 255};
	std::uniform_int_distribution<int> length{0, 64};
	for (int round = 0; round < 2000; ++round) {
		std::vector<uint8_t> bytes(static_cast<size_t>(length(random)));
		for (auto& value: bytes) value = static_cast<uint8_t>(byte(random));
		ByteReader players{bytes};
		std::ignore = protocol::readPlayer(players);
		ByteReader values{bytes};
		while (protocol::readValue(values).has_value()) {}
		ByteReader vectors{bytes};
		std::ignore = protocol::readVec3(vectors);
	}
	SUCCEED();
}
