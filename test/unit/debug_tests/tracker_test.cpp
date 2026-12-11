/**
 * @file tracker_test.cpp
 * @author Silmaen
 * @date 05/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "core/utils/StringUtils.h"
#include "testHelper.h"
#include <core/Log.h>

#include <debug/TrackerClient.h>
#include <math/matrices.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

using namespace owl::debug;

namespace {
/// Probe whether the engine's global `operator new` overrides intercept the allocations of this test executable. On
/// Windows with shared libraries the overrides live inside `OwlEngine.dll`: the executable's `new` bypasses them while
/// the engine's own threads still allocate through them, so only the probe's own chunk tells. With a sanitiser's
/// allocator or the tracker option off, nothing is recorded at all.
auto trackerIsObservingThisExecutable() -> bool {
	auto probe = owl::mkUniq<int>(0);
	return TrackerAPI::globals().index.contains(probe.get());
}
}// namespace

TEST(Tracker, base) {
	const auto& state = TrackerAPI::checkState();
	EXPECT_TRUE(state.allocationCalls <= TrackerAPI::globals().allocationCalls);
	if (!trackerIsObservingThisExecutable()) {
		// Tracker compiled in but not intercepting our `new` (Windows shared,
		// sanitiser custom allocator, tracker option off, …) — there's nothing
		// to assert about `allocs` then; the call sites above already validated
		// the API surface compiles and returns sane values.
		SUCCEED() << "Tracker not intercepting allocations on this build / platform";
		return;
	}
	// `trackerIsObservingThisExecutable` consumed the per-tick state via
	// `checkState`. Reset, do a fresh allocation that survives until after
	// `checkState`, and inspect what was recorded.
	TrackerAPI::checkState();
	auto probe = owl::mkShared<int>(42);
	const auto& probed = TrackerAPI::checkState();
	ASSERT_FALSE(probed.allocs.empty());
	const auto s = probed.allocs.back().toStr();
	ASSERT_FALSE(s.empty());
	static_cast<void>(probe);
}

TEST(Tracker, stacktrace) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	if (!trackerIsObservingThisExecutable()) {
		SUCCEED() << "Tracker not intercepting allocations on this build / platform";
		return;
	}
	// Each call is a snapshot: the figures match its chunks, a later allocation shows in the next one only.
	const auto initial = TrackerAPI::globals();
	const size_t initialAlloc = initial.allocs.size();
	EXPECT_EQ(initial.allocationCalls - initial.deallocationCalls, initialAlloc);
	auto mat = owl::mkUniq<owl::math::mat2>();
	// NOLINTNEXTLINE(misc-const-correctness): the snapshot index is keyed by `void*`.
	void* const location = mat.get();
	const auto held = TrackerAPI::globals();
	ASSERT_TRUE(held.index.contains(location));
	EXPECT_FALSE(initial.index.contains(location));
	EXPECT_FALSE(held.index.at(location)->toStr(false, true).empty());
	EXPECT_EQ(held.allocationCalls - held.deallocationCalls, held.allocs.size());
	mat.reset();
	const auto released = TrackerAPI::globals();
	EXPECT_FALSE(released.index.contains(location));
	EXPECT_EQ(released.allocationCalls - released.deallocationCalls, released.allocs.size());
}

TEST(MemorySize, formatting) {
	uint64_t st{488};
	EXPECT_STREQ(owl::core::utils::sizeToString(st).c_str(), "488 B");
	st += 1024;
	EXPECT_STREQ(owl::core::utils::sizeToString(st).c_str(), "1.48 KB");
	st *= 410;
	st += 1024ull * 1024ull;
	EXPECT_STREQ(owl::core::utils::sizeToString(st).c_str(), "1.59 MB");
	st *= 154;
	st += 77 * 1024ull * 1024ull * 1024ull;
	EXPECT_STREQ(owl::core::utils::sizeToString(st).c_str(), "77.24 GB");
	st += 1024ull * 1024ull * 1024ull * 1024ull;
	EXPECT_STREQ(owl::core::utils::sizeToString(st).c_str(), "1.08 TB");
}

TEST(Tracker, threadsAllocatingAtOnceKeepTheTotalsConsistent) {
	if (!trackerIsObservingThisExecutable())
		GTEST_SKIP() << "The tracker does not see the allocations of this executable.";
	const auto before = TrackerAPI::totals();
	std::vector<std::thread> threads;
	for (int thread = 0; thread < 8; ++thread)
		threads.emplace_back([] -> void {
			for (int round = 0; round < 2000; ++round) {
				// Written and read through a volatile: the compiler may not elide the allocation.
				const auto block = owl::mkUniq<std::array<char, 48>>();
				volatile char* bytes = block->data();
				bytes[0] = static_cast<char>(round);
				static_cast<void>(bytes[0]);
			}
		});
	for (auto& thread: threads) thread.join();
	const auto after = TrackerAPI::totals();
	EXPECT_GE(after.allocationCalls - before.allocationCalls, 16000U);
	EXPECT_GE(after.deallocationCalls - before.deallocationCalls, 16000U);
	EXPECT_GE(after.memoryPeek, after.allocatedMemory);
	const auto snapshot = TrackerAPI::globals();
	EXPECT_EQ(snapshot.allocs.size(), snapshot.index.size());
}

TEST(Tracker, totalsWithoutTheTrackerAreReadable) {
	const auto totals = TrackerAPI::totals();
	EXPECT_GE(totals.memoryPeek, totals.allocatedMemory);
}
