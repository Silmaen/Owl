/**
 * @file SolverTaskPool.cpp
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "SolverTaskPool.h"

#include "core/external/taskflow.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace owl::physics {

SolverTaskPool::SolverTaskPool(const uint32_t iWorkerCount)
	: m_workerCount{std::max(iWorkerCount, 2U)}, mp_owned{mkUniq<tf::Executor>(m_workerCount)},
	  mp_executor{mp_owned.get()} {}

SolverTaskPool::SolverTaskPool(tf::Executor& ioExecutor, const uint32_t iWorkerCount)
	: m_workerCount{std::clamp(iWorkerCount, 2U, std::max(static_cast<uint32_t>(ioExecutor.num_workers()), 2U))},
	  mp_executor{&ioExecutor} {}

SolverTaskPool::~SolverTaskPool() = default;

void SolverTaskPool::runRanges(const size_t iCount, const size_t iMinRange, const RangeFn iBody, void* iContext) {
	const size_t rangeCount = std::clamp<size_t>(iCount / std::max<size_t>(iMinRange, 1), 1, m_workerCount);
	if (rangeCount == 1) {
		iBody(iContext, 0, iCount);
		return;
	}
	// A helper that starts late finds nothing left to take: it owns the state, not the caller's stack.
	struct State {
		std::atomic<size_t> next{0};
		std::atomic<size_t> done{0};
		size_t count = 0;
		size_t ranges = 0;
		RangeFn body = nullptr;
		void* context = nullptr;
	};
	auto state = mkShared<State>();
	state->count = iCount;
	state->ranges = rangeCount;
	state->body = iBody;
	state->context = iContext;
	const auto drain = [](State& ioState) -> void {
		for (size_t range = ioState.next.fetch_add(1, std::memory_order_relaxed); range < ioState.ranges;
			 range = ioState.next.fetch_add(1, std::memory_order_relaxed)) {
			ioState.body(ioState.context, range * ioState.count / ioState.ranges,
						 (range + 1) * ioState.count / ioState.ranges);
			if (ioState.done.fetch_add(1, std::memory_order_acq_rel) + 1 == ioState.ranges)
				ioState.done.notify_all();
		}
	};
	for (size_t helper = 0; helper + 1 < rangeCount; ++helper)
		mp_executor->silent_async([state, drain]() -> void { drain(*state); });
	drain(*state);
	for (size_t done = state->done.load(std::memory_order_acquire); done != rangeCount;
		 done = state->done.load(std::memory_order_acquire))
		state->done.wait(done, std::memory_order_acquire);
}

}// namespace owl::physics
