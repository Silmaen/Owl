/**
 * @file uuid_test.cpp
 * @author Silmaen
 * @date 03/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/UUID.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <thread>
#include <unordered_set>
#include <vector>

using namespace owl::core;

TEST(UUID, generate) {
	const UUID uuid{};
	EXPECT_NE(static_cast<uint64_t>(uuid), 0);
}

TEST(UUID, uint64_test) {
	constexpr uint64_t id = 666;
	const UUID uuid(id);
	EXPECT_EQ(id, static_cast<uint64_t>(uuid));
	EXPECT_EQ(std::hash<UUID>{}(uuid), std::hash<uint64_t>{}(id));
}

// Each thread draws from its own engine: no identifier is shared, whatever the threads.
TEST(UUID, uniqueAcrossThreads) {
	constexpr size_t perThread = 1000;
	std::array<std::vector<uint64_t>, 4> drawn;
	{
		std::vector<std::jthread> threads;
		for (auto& ids: drawn)
			threads.emplace_back([&ids]() -> void {
				for (size_t index = 0; index < perThread; ++index) ids.push_back(static_cast<uint64_t>(UUID{}));
			});
	}
	std::unordered_set<uint64_t> unique;
	for (const auto& ids: drawn) unique.insert(ids.begin(), ids.end());
	EXPECT_EQ(unique.size(), drawn.size() * perThread);
}
