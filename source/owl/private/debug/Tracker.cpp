/**
 * @file Tracker.cpp
 * @author Silmaen
 * @date 17/08/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "debug/Tracker.h"
#include "core/utils/StringUtils.h"
#include "owlpch.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <iterator>
#include <mutex>
#include <new>
#include <optional>
#include <unordered_map>
#include <utility>

#ifdef OWL_STACKTRACE
#include <cpptrace/cpptrace.hpp>
#endif
#ifdef OWL_TRACKER_ACTIVE
#ifdef OWL_PROFILER_TRACY
#include "core/external/tracy.h"
#define OWL_TRACKER_PROFILE_ALLOC(ptr, size) TracySecureAlloc(ptr, size);
#define OWL_TRACKER_PROFILE_FREE(ptr) TracySecureFree(ptr);
#else
#define OWL_TRACKER_PROFILE_ALLOC(ptr, size)
#define OWL_TRACKER_PROFILE_FREE(ptr)
#endif
#endif

// NOLINTBEGIN(misc-no-recursion)

#ifdef OWL_TRACKER_ACTIVE
#define OWL_DEALLOC_EXCEPT noexcept
#endif
namespace {
thread_local bool g_AntiLoop = false;

class AntiLoopScope {
public:
	AntiLoopScope() : m_previous{g_AntiLoop} { g_AntiLoop = true; }

	~AntiLoopScope() { g_AntiLoop = m_previous; }

	AntiLoopScope(const AntiLoopScope&) = delete;

	AntiLoopScope(AntiLoopScope&&) = delete;

	auto operator=(const AntiLoopScope&) -> AntiLoopScope& = delete;

	auto operator=(AntiLoopScope&&) -> AntiLoopScope& = delete;

private:
	bool m_previous;
};

// The `ScopeUntrack` / `ScopeTrack` nesting of each thread: a bit per level, the deepest one decides.
struct TrackStack {
	// One bit per open scope, 1 for tracking.
	uint64_t bits = 0;
	// Open scopes, at most 64 are told apart.
	uint32_t depth = 0;

	void push(const bool iTrack) {
		if (depth < 64)
			bits = iTrack ? bits | (uint64_t{1} << depth) : bits & ~(uint64_t{1} << depth);
		++depth;
	}

	void pop() {
		if (depth > 0)
			--depth;
	}

	[[nodiscard]] auto canTrack() const -> bool {
		if (depth == 0)
			return true;
		return ((bits >> (std::min(depth, 64U) - 1)) & 1U) != 0;
	}
};

thread_local TrackStack g_TrackStack;

}// namespace
#if defined(OWL_TRACKER_ACTIVE) && (!defined(__cpp_sized_deallocation) || __cpp_sized_deallocation == 0)

void operator delete(void* iMemory, size_t iSize) OWL_DEALLOC_EXCEPT;
#endif

// NOLINTBEGIN(*-no-malloc,cppcoreguidelines-owning-memory)
#ifdef OWL_TRACKER_ACTIVE
auto operator new(const size_t iSize) -> void* {
	void* mem = malloc(iSize == 0 ? 1 : iSize);
	if (mem == nullptr)
		throw std::bad_alloc{};
	owl::debug::TrackerAPI::allocate(mem, iSize);
	OWL_TRACKER_PROFILE_ALLOC(mem, iSize)
	return mem;
}

void operator delete(void* iMemory, size_t iSize) OWL_DEALLOC_EXCEPT {
	if (iMemory == nullptr)
		return;
	OWL_TRACKER_PROFILE_FREE(iMemory)
	owl::debug::TrackerAPI::deallocate(iMemory, iSize);
	free(iMemory);
}

void operator delete(void* iMemory) OWL_DEALLOC_EXCEPT {
	if (iMemory == nullptr)
		return;
	OWL_TRACKER_PROFILE_FREE(iMemory)
	owl::debug::TrackerAPI::deallocate(iMemory);
	free(iMemory);
}
#endif
// NOLINTEND(*-no-malloc,cppcoreguidelines-owning-memory)

namespace owl::debug {

namespace {
// Most live chunks share one lock only when their addresses fall in the same shard.
constexpr size_t g_ShardCount = 64;

// A live chunk and the period it was allocated in.
struct LiveChunk {
	AllocationInfo info;
	uint64_t period = 0;
};

struct Shard {
	std::mutex mutex;
	std::unordered_map<void*, LiveChunk> live;
};

// Never destroyed: a static destructor still allocating after it would find it gone.
auto shards() -> std::array<Shard, g_ShardCount>& {
	alignas(std::array<Shard, g_ShardCount>) static std::byte s_storage[sizeof(std::array<Shard, g_ShardCount>)];
	// NOLINTNEXTLINE(cppcoreguidelines-owning-memory): placed in static storage on purpose, never deleted
	static auto* s_shards = new (s_storage) std::array<Shard, g_ShardCount>{};
	return *s_shards;
}

auto shardOf(void* iLocation) -> Shard& {
	const auto address = reinterpret_cast<uintptr_t>(iLocation);
	return shards()[(address >> 4U) % g_ShardCount];
}

// The figures, updated without a lock.
struct Counters {
	std::atomic<size_t> allocated{0};
	std::atomic<size_t> calls{0};
	std::atomic<size_t> releases{0};
	std::atomic<size_t> peek{0};
	std::atomic<uint64_t> period{0};
	std::atomic<size_t> periodCalls{0};
	std::atomic<size_t> periodReleases{0};
};

auto counters() -> Counters& {
	static Counters s_counters;
	return s_counters;
}

void recordAllocation(void* iLocation, const size_t iSize) {
	const AntiLoopScope antiLoop;
	auto& figures = counters();
	const uint64_t period = figures.period.load(std::memory_order_relaxed);
	// Built before the lock: with stack traces it walks the stack.
	LiveChunk chunk{.info = AllocationInfo{iLocation, iSize}, .period = period};
	auto& shard = shardOf(iLocation);
	// The figures change under the shard's lock: `globals()`, holding every shard, sees them match the chunks.
	const std::lock_guard<std::mutex> lock{shard.mutex};
	// A live address handed out again was freed by a `delete` the tracker never saw (another module's): released now.
	if (const auto stale = shard.live.find(iLocation); stale != shard.live.end()) {
		figures.releases.fetch_add(1, std::memory_order_relaxed);
		figures.allocated.fetch_sub(stale->second.info.size, std::memory_order_relaxed);
		if (stale->second.period == period)
			figures.periodReleases.fetch_add(1, std::memory_order_relaxed);
		stale->second = chunk;
	} else
		shard.live.emplace(iLocation, chunk);
	figures.calls.fetch_add(1, std::memory_order_relaxed);
	figures.periodCalls.fetch_add(1, std::memory_order_relaxed);
	const size_t now = figures.allocated.fetch_add(iSize, std::memory_order_relaxed) + iSize;
	for (size_t peek = figures.peek.load(std::memory_order_relaxed);
		 now > peek && !figures.peek.compare_exchange_weak(peek, now, std::memory_order_relaxed);) {}
}

void recordRelease(void* iLocation) {
	const AntiLoopScope antiLoop;
	auto& figures = counters();
	auto& shard = shardOf(iLocation);
	const std::lock_guard<std::mutex> lock{shard.mutex};
	const auto found = shard.live.find(iLocation);
	// A chunk allocated before the tracker or by another module's `new`: nothing to count.
	if (found == shard.live.end())
		return;
	const size_t size = found->second.info.size;
	const uint64_t period = found->second.period;
	shard.live.erase(found);
	figures.releases.fetch_add(1, std::memory_order_relaxed);
	figures.allocated.fetch_sub(size, std::memory_order_relaxed);
	if (period == figures.period.load(std::memory_order_relaxed))
		figures.periodReleases.fetch_add(1, std::memory_order_relaxed);
}

// The live chunks, of one period or of all of them; the caller holds every shard.
void collectChunks(AllocationState& oState, const std::optional<uint64_t>& iPeriod) {
	for (auto& shard: shards()) {
		for (const auto& [location, chunk]: shard.live) {
			if (iPeriod.has_value() && chunk.period != *iPeriod)
				continue;
			oState.allocs.push_back(chunk.info);
			oState.index.insert_or_assign(location, std::prev(oState.allocs.end()));
		}
	}
}

}// namespace
#ifdef OWL_STACKTRACE
struct TraceInternal {
	// Stack trace of the allocation.
	cpptrace::stacktrace fullTrace;

	[[nodiscard]] auto getCallerInfo() const -> const cpptrace::stacktrace_frame& {
		for (const auto& frame: fullTrace) {
			if ((!frame.filename.ends_with(".cpp") && !frame.filename.ends_with(".h")) ||
				frame.filename.ends_with("Tracker.cpp") || frame.filename.ends_with("Core.h") ||
				frame.filename.contains("bits"))
				continue;
			return frame;
		}
		return fullTrace.frames.front();
	}
};
#endif

// =========================== TrackerAPI =================================
void TrackerAPI::allocate(void* iMemoryPtr, const size_t iSize) {
	if (g_AntiLoop || !g_TrackStack.canTrack())
		return;
	recordAllocation(iMemoryPtr, iSize);
}

void TrackerAPI::deallocate(void* iMemoryPtr, [[maybe_unused]] const size_t iSize) {
	if (g_AntiLoop || !g_TrackStack.canTrack())
		return;
	recordRelease(iMemoryPtr);
}

namespace {

// Every shard locked, in a fixed order: no allocation changes the figures meanwhile.
struct AllShards {
	AllShards() {
		for (auto& shard: shards()) shard.mutex.lock();
	}
	~AllShards() {
		for (auto& shard: shards()) shard.mutex.unlock();
	}
	AllShards(const AllShards&) = delete;
	AllShards(AllShards&&) = delete;
	auto operator=(const AllShards&) -> AllShards& = delete;
	auto operator=(AllShards&&) -> AllShards& = delete;
};

}// namespace

auto TrackerAPI::checkState() -> AllocationState {
	const AntiLoopScope antiLoop;
	auto& figures = counters();
	AllocationState state;
	const AllShards locked;
	const uint64_t ended = figures.period.fetch_add(1, std::memory_order_relaxed);
	state.allocationCalls = figures.periodCalls.exchange(0, std::memory_order_relaxed);
	state.deallocationCalls = figures.periodReleases.exchange(0, std::memory_order_relaxed);
	collectChunks(state, ended);
	for (const auto& chunk: state.allocs) state.allocatedMemory += chunk.size;
	state.memoryPeek = state.allocatedMemory;
	return state;
}

auto TrackerAPI::globals() -> AllocationState {
	const AntiLoopScope antiLoop;
	AllocationState state;
	const AllShards locked;
	const auto figures = totals();
	state.allocatedMemory = figures.allocatedMemory;
	state.allocationCalls = figures.allocationCalls;
	state.deallocationCalls = figures.deallocationCalls;
	state.memoryPeek = figures.memoryPeek;
	collectChunks(state, std::nullopt);
	return state;
}

auto TrackerAPI::totals() -> AllocationTotals {
	const auto& figures = counters();
	return {.allocatedMemory = figures.allocated.load(std::memory_order_relaxed),
			.allocationCalls = figures.calls.load(std::memory_order_relaxed),
			.deallocationCalls = figures.releases.load(std::memory_order_relaxed),
			.memoryPeek = figures.peek.load(std::memory_order_relaxed)};
}

// =========================== Allocation Info =================================
AllocationInfo::AllocationInfo(void* iLocation, const size_t iSize) : location{iLocation}, size{iSize} {
#ifdef OWL_STACKTRACE
	// cpptrace allocates under its own mutex: tracking those allocations would re-enter it and deadlock.
	const AntiLoopScope antiLoop;
	traceInternal = mkShared<TraceInternal>();
	traceInternal->fullTrace = cpptrace::generate_trace();
#endif
}

auto AllocationInfo::getLibName() const -> std::string {
#ifdef OWL_STACKTRACE
	if (traceInternal && !traceInternal->fullTrace.empty()) {
		auto last = traceInternal->getCallerInfo();
		if (last.symbol.contains("owl::"))
			return "owl";
		// special case for openAL: looked into the file path
		if (last.filename.contains("openal"))
			return "openal";
		if (last.symbol.contains("::"))
			// the first level of namespace is the library name
			return last.symbol.substr(0, last.symbol.find("::"));
		if (last.filename.contains("rapidyaml") || last.filename.contains("c4core"))
			return "YAML";
	}
	return "unknown";
#else
	return "";
#endif
}

auto AllocationInfo::toStr([[maybe_unused]] const bool iTracePrint, [[maybe_unused]] const bool iFullTrace) const
		-> std::string {
	std::string result = std::format("memory chunk at {} size ({})", location, core::utils::sizeToString(size));

#ifdef OWL_STACKTRACE
	if (!traceInternal || traceInternal->fullTrace.empty()) {
		result += std::format(" <empty Trace>");
	} else {
		auto last = traceInternal->getCallerInfo();
		result += std::format(" allocated {} ({}:{}:{})", last.symbol, last.filename, last.line.value_or(0),
							  last.column.value_or(0));
		if (iTracePrint) {
			result += std::format("\n *** {} StackTrace (most recent call first) *** \n",
								  iFullTrace ? "Full" : "Simplified");
			uint32_t frameId = 0;
			for (auto frame: traceInternal->fullTrace) {
				if (!iFullTrace && !frame.symbol.starts_with("owl::"))
					continue;
				result += std::format("#{} at {}:{}:{} symbol {}{} ({:#x})\n", frameId, frame.filename,
									  frame.line.value_or(0), frame.column.value_or(0),
									  frame.is_inline ? "(inline) " : "", frame.symbol, frame.raw_address);
				++frameId;
			}
		}
	}
#endif
	return result;
}

// =========================== Allocation state =================================
AllocationState::~AllocationState() = default;

void AllocationState::pushMemory(void* iLocation, size_t iSize) {
	allocationCalls++;
	allocatedMemory += iSize;
	memoryPeek = std::max(memoryPeek, allocatedMemory);
	if (!g_AntiLoop)
		std::fputs("Tracker: anti-loop guard tripped during pushMemory\n", stderr);
	allocs.emplace_back(iLocation, iSize);
	index.insert_or_assign(iLocation, std::prev(allocs.end()));
}

void AllocationState::freeMemory(void* iLocation, size_t iSize) {
	const auto it = index.find(iLocation);
	if (it == index.end())
		return;
	const auto listIt = it->second;
	if (iSize == 0)
		iSize = listIt->size;
	allocs.erase(listIt);
	index.erase(it);
	deallocationCalls++;
	allocatedMemory -= iSize;
}

void AllocationState::resetState() {
	allocs.clear();
	index.clear();
	allocatedMemory = 0;
	allocationCalls = 0;
	deallocationCalls = 0;
	memoryPeek = 0;
}

// =========================== scopes ==============================
ScopeUntrack::ScopeUntrack() { g_TrackStack.push(false); }

ScopeUntrack::~ScopeUntrack() { g_TrackStack.pop(); }

ScopeTrack::ScopeTrack() { g_TrackStack.push(true); }

ScopeTrack::~ScopeTrack() { g_TrackStack.pop(); }

}// namespace owl::debug

// NOLINTEND(misc-no-recursion)
