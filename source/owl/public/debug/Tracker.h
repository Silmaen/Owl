/**
 * @file Tracker.h
 * @author Silmaen
 * @date 17/08/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstddef>
#include <format>
#include <list>
#include <string>
#include <unordered_map>

#ifndef OWL_TRACKER_VERBOSITY
/// Verbosity of the allocation report (0: summary only).
#define OWL_TRACKER_VERBOSITY 0
#endif

// Opt-in in every build type (OWL_ENABLE_MEMORY_TRACKER): it doubles the live allocation set and skews Debug timings.
#if defined(OWL_MEMORY_TRACKER) && !defined(OWL_COVERAGE)
#if OWL_TRACKER_VERBOSITY < 1
#undef OWL_TRACKER_VERBOSITY
#define OWL_TRACKER_VERBOSITY 1
#endif
#endif

#ifdef OWL_STACKTRACE
#if OWL_TRACKER_VERBOSITY < 3
#undef OWL_TRACKER_VERBOSITY
#define OWL_TRACKER_VERBOSITY 3
#endif
#endif

#if defined(OWL_MEMORY_TRACKER)
#define OWL_TRACKER_ACTIVE 1
#endif

/**
 * @namespace owl
 * @brief
 *  Base namespace for the project.
 */

/**
 * @brief
 *  namespace for debug functions.
 */
namespace owl::debug {
/**
 * @brief
 *  Verys simple structure to handle an integer describing a memory amount.
 */
struct MemorySize {
	/// The memory size.
	std::size_t size = 0;

	/**
	 * @brief
	 *  Pretty printer of the memory amount.
	 * @return String representing the memory with units.
	 */
	[[nodiscard]] auto str() const -> std::string {
		if (size < 1024)
			return std::format("{} bytes", size);
		float fsize = static_cast<float>(size) / 1024.0f;
		if (fsize < 1024.0f)
			return std::format("{:.3} kB", fsize);
		fsize /= 1024.0f;
		if (fsize < 1024.0f)
			return std::format("{:.3} MB", fsize);
		fsize /= 1024.0f;
		if (fsize < 1024.0f)
			return std::format("{:.3} GB", fsize);
		fsize /= 1024.0f;
		return std::format("{:.3} TB", fsize);
	}
};

#ifdef OWL_STACKTRACE
struct TraceInternal;
#endif
/**
 * @brief
 *  Information about memory chunk.
 */
struct OWL_API AllocationInfo {
	/**
	 * @brief
	 *  Constructor
	 * @param iLocation Pointer to the data in memory.
	 * @param iSize Size of the dat in memory.
	 */
	AllocationInfo(void* iLocation, size_t iSize);
	/// Location in memory.
	void* location = nullptr;
	/// Size of the memory chunk.
	std::size_t size{0};
#ifdef OWL_STACKTRACE
	shared<TraceInternal> traceInternal = nullptr;
#endif
	/**
	 * @brief
	 *  Express this allocation line as a string.
	 * @param[in] iTracePrint If the simplified trace should be print.
	 * @param[in] iFullTrace If we print the full stack trace instead of simplified one.
	 * @return String of the allocation.
	 */
	[[nodiscard]] OWL_API auto toStr(bool iTracePrint = true, bool iFullTrace = false) const -> std::string;

	/**
	 * @brief
	 *  Name of the library that made the allocation, read from its call stack.
	 * @return `owl`, a dependency name, or an empty string without stack trace.
	 */
	[[nodiscard]] OWL_API auto getLibName() const -> std::string;
};
/**
 * @brief
 *  Result structure of allocation state.
 */
struct OWL_API AllocationState {
	~AllocationState();

	AllocationState() = default;

	AllocationState(const AllocationState&) = default;

	AllocationState(AllocationState&&) = default;

	auto operator=(const AllocationState&) -> AllocationState& = default;

	auto operator=(AllocationState&&) -> AllocationState& = default;
	/// Amount of allocated memory.
	std::size_t allocatedMemory{0};
	/// Amount of memory allocation calls.
	size_t allocationCalls{0};
	/// Amount of de-allocation calls.
	size_t deallocationCalls{0};
	/// Max seen amount of memory.
	std::size_t memoryPeek{0};
	/// list of allocated chunks of memory (kept in insertion order for `back()` / iteration).
	std::list<AllocationInfo> allocs;
	/**
	 * @brief
	 *  O(1) `location → list iterator` index. Without it, `freeMemory` would be an O(N) linear
	 *  scan of `allocs`, turning bursts of allocations (YAML parse, scene deserialization)
	 *  into an O(N²) stall.
	 */
	std::unordered_map<void*, std::list<AllocationInfo>::iterator> index;

	/**
	 * @brief
	 *  Reset the database.
	 */
	void resetState();

	/**
	 * @brief
	 *  Add a chunk of memory to the database.
	 * @param[in] iLocation Pointer to the allocated memory.
	 * @param[in] iSize Amount of allocated memory.
	 */
	void pushMemory(void* iLocation, size_t iSize);

	/**
	 * @brief
	 *  Free the chunk of memory at the given location.
	 * @param[in] iLocation Memory location.
	 * @param[in] iSize Amount of memory.
	 */
	void freeMemory(void* iLocation, size_t iSize);
};

/**
 * @brief
 *  Figures of the memory tracker, without the chunks.
 */
struct OWL_API AllocationTotals {
	/// Bytes allocated now.
	std::size_t allocatedMemory = 0;
	/// Allocation calls.
	std::size_t allocationCalls = 0;
	/// De-allocation calls.
	std::size_t deallocationCalls = 0;
	/// Most bytes allocated at once.
	std::size_t memoryPeek = 0;
};

/**
 * @brief
 *  Simple API to manipulate the memory tracker.
 *
 * Each `new` and `delete` updates atomic figures and one of 64 shards of the live chunks, chosen by address, under
 * that shard's lock only: threads allocating at once rarely wait for each other.
 */
class OWL_API TrackerAPI {
public:
	/**
	 * @brief
	 *  Function called at each allocation.
	 * @param[in] iMemoryPtr Memory pointer where allocation is done.
	 * @param[in] iSize The Allocated size.
	 */
	static void allocate(void* iMemoryPtr, size_t iSize);

	/**
	 * @brief
	 *  Function called each de-allocation.
	 * @param[in] iMemoryPtr Memory pointer to deallocate.
	 * @param[in] iSize De-allocation size.
	 */
	static void deallocate(void* iMemoryPtr, size_t iSize = 0);

	/**
	 * @brief
	 *  Start a new period and give the one that ends: its calls, the bytes still held of what it allocated and those
	 *  chunks.
	 * @return A copy of the period's state, consistent while other threads allocate.
	 */
	static auto checkState() -> AllocationState;

	/**
	 * @brief
	 *  The memory state since the start of the program, every chunk still allocated included.
	 * @return A copy, consistent while other threads allocate; it walks every live chunk, `totals()` does not.
	 */
	static auto globals() -> AllocationState;

	/**
	 * @brief
	 *  The figures since the start of the program, without the chunks: read without a lock, cheap every frame.
	 * @return The figures.
	 */
	static auto totals() -> AllocationTotals;
};

// ---------- Scope utilities --------------------
/**
 * @brief
 *  Simple class that disable memory tracking during its lifetime.
 */
class OWL_API ScopeUntrack {
public:
	/**
	 * @brief
	 *  Constructor.
	 */
	ScopeUntrack();

	~ScopeUntrack();

	ScopeUntrack(const ScopeUntrack&) = delete;

	ScopeUntrack(ScopeUntrack&&) = delete;

	auto operator=(const ScopeUntrack&) -> ScopeUntrack& = delete;

	auto operator=(ScopeUntrack&&) -> ScopeUntrack& = delete;
};
/**
 * @brief
 *  Simple class that disable memory tracking during its lifetime.
*/
class OWL_API ScopeTrack {
public:
	/**
	 * @brief
	 *  Constructor.
	 */
	ScopeTrack();

	~ScopeTrack();

	ScopeTrack(const ScopeTrack&) = delete;

	ScopeTrack(ScopeTrack&&) = delete;

	auto operator=(const ScopeTrack&) -> ScopeTrack& = delete;

	auto operator=(ScopeTrack&&) -> ScopeTrack& = delete;
};

}// namespace owl::debug

/// Stop tracking allocations until the end of the scope.
#define OWL_SCOPE_UNTRACK const owl::debug::ScopeUntrack scopeUntrack;
/// Track allocations until the end of the scope, even inside an untracked one.
#define OWL_SCOPE_FORCE_TRACK const owl::debug::ScopeTrack scopeTrack;
