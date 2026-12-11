/**
 * @file SolverTaskPool.h
 * @author Silmaen
 * @date 05/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace tf {
class Executor;
}// namespace tf

namespace owl::physics {

/**
 * @brief
 *  Taskflow executor of one physics world: Jolt's jobs during a step, the pose copies between steps.
 *
 * The executor is the one of the scene's `core::task::Scheduler` when it has one, else its own. A long Scheduler job
 * holding every worker never stalls a step: the stepping thread runs the work no worker took. Jolt's results do not
 * depend on the worker count.
 */
class SolverTaskPool final {
public:
	SolverTaskPool(const SolverTaskPool&) = delete;

	SolverTaskPool(SolverTaskPool&&) = delete;

	auto operator=(const SolverTaskPool&) -> SolverTaskPool& = delete;

	auto operator=(SolverTaskPool&&) -> SolverTaskPool& = delete;

	/**
	 * @brief
	 *  Start worker threads of its own.
	 * @param[in] iWorkerCount Number of worker threads, at least 2.
	 */
	explicit SolverTaskPool(uint32_t iWorkerCount);

	/**
	 * @brief
	 *  Share an executor that outlives the pool (the one of the task scheduler).
	 * @param[in,out] ioExecutor The executor.
	 * @param[in] iWorkerCount Number of workers to use, at least 2 and at most those of the executor.
	 */
	SolverTaskPool(tf::Executor& ioExecutor, uint32_t iWorkerCount);

	~SolverTaskPool();

	/**
	 * @brief
	 *  Whether the executor is the task scheduler's.
	 * @return True when borrowed.
	 */
	[[nodiscard]] auto isShared() const -> bool { return mp_owned == nullptr; }

	/**
	 * @brief
	 *  Number of worker threads.
	 * @return The worker count.
	 */
	[[nodiscard]] auto getWorkerCount() const -> uint32_t { return m_workerCount; }

	/**
	 * @brief
	 *  The executor running the tasks.
	 * @return The executor.
	 */
	[[nodiscard]] auto getExecutor() const -> tf::Executor& { return *mp_executor; }

	/**
	 * @brief
	 *  Run a function over `[0, iCount)` split into at most `workerCount` ranges, taken by the workers and by the
	 *  calling thread, which runs every range no worker started; return when every range has run. Call it between
	 *  steps.
	 * @tparam Fn Callable taking the range bounds `(begin, end)`.
	 * @param[in] iCount Number of items.
	 * @param[in] iMinRange Minimum number of items per range.
	 * @param[in] iBody The function run on each range.
	 */
	template<typename Fn>
	void parallelFor(const size_t iCount, const size_t iMinRange, Fn&& iBody) {
		using Body = std::remove_reference_t<Fn>;
		runRanges(
				iCount, iMinRange,
				[](void* iContext, const size_t iBegin, const size_t iEnd) -> void {
					(*static_cast<Body*>(iContext))(iBegin, iEnd);
				},
				const_cast<void*>(static_cast<const void*>(&iBody)));
	}

private:
	/// Type-erased range function of `parallelFor`.
	using RangeFn = void (*)(void* iContext, size_t iBegin, size_t iEnd);

	/**
	 * @brief
	 *  Non-template body of `parallelFor`.
	 * @param[in] iCount Number of items.
	 * @param[in] iMinRange Minimum number of items per range.
	 * @param[in] iBody The range function.
	 * @param[in] iContext The context passed back to the range function.
	 */
	void runRanges(size_t iCount, size_t iMinRange, RangeFn iBody, void* iContext);

	/// Number of worker threads.
	uint32_t m_workerCount;
	/// The executor of its own, null when shared.
	uniq<tf::Executor> mp_owned;
	/// Taskflow executor running the ranges.
	tf::Executor* mp_executor;
};

}// namespace owl::physics
