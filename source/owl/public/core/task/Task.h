/**
 * @file Task.h
 * @author Silmaen
 * @date 01/12/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once
#include "core/Core.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <stop_token>

namespace owl::core::task {

class Scheduler;
struct SchedulerImpl;

/**
 * @brief
 *  Class defining a simple task for multithreading.
 *
 * The action runs on a worker thread; the termination, or the failure callback when the action throws, runs on the
 * main thread at the scheduler's next frame. A cancelled task runs neither.
 */
class OWL_API Task final {
public:
	/// Action run on the worker thread.
	using Action = std::function<void()>;
	/// Action run on the worker thread that checks whether the task was cancelled.
	using CancellableAction = std::function<void(const std::stop_token&)>;
	/// Called on the main thread with the exception the action threw.
	using Failure = std::function<void(const std::exception_ptr&)>;

	/**
	 * @brief
	 *  Default constructor.
	 * @param[in] iExec The action to execute on the worker thread.
	 * @param[in] iEnds Callback executed on the main thread once the worker finishes (default: no-op).
	 * @param[in] iFailed Callback executed on the main thread when the action throws (default: an error log).
	 */
	explicit Task(Action iExec, Action iEnds = []() -> void {}, Failure iFailed = {});

	/**
	 * @brief
	 *  Constructor of a task whose action watches its cancellation.
	 * @param[in] iExec The action to execute on the worker thread, given the stop token of the task.
	 * @param[in] iEnds Callback executed on the main thread once the worker finishes (default: no-op).
	 * @param[in] iFailed Callback executed on the main thread when the action throws (default: an error log).
	 */
	explicit Task(CancellableAction iExec, Action iEnds = []() -> void {}, Failure iFailed = {});

	~Task();

	/**
	 * @brief
	 *  Default move constructor.
	 */
	Task(Task&&) noexcept;

	Task(const Task&) = delete;

	auto operator=(const Task&) -> Task& = delete;

	auto operator=(Task&&) -> Task& = delete;

	/**
	 * @brief
	 *  The task state.
	 */
	enum struct State : uint8_t {
		Waiting,///< Task created, not yet running.
		Running,///< Task is running on the worker thread.
		Terminated,///< Task has finished (and termination callback has run).
		Failed,///< The action threw: the failure callback ran, not the termination.
		Cancelled,///< The task was cancelled: neither callback ran.
	};

	/**
	 * @brief
	 *  The order the scheduler starts the waiting tasks in.
	 */
	enum struct Priority : uint8_t {
		High,///< Started before the others (what the player waits for).
		Normal,///< The default.
		Low,///< Started when nothing else waits (prefetch, previews).
	};

	/**
	 * @brief
	 *  Access to the task's state.
	 * @return The task's state.
	 */
	[[nodiscard]] auto getState() const noexcept -> const State& { return m_state; }

	/**
	 * @brief
	 *  Set the priority of the task, before it is pushed.
	 * @param[in] iPriority The priority.
	 * @return This task.
	 */
	auto setPriority(const Priority iPriority) noexcept -> Task& {
		m_priority = iPriority;
		return *this;
	}

	/**
	 * @brief
	 *  The priority of the task.
	 * @return The priority.
	 */
	[[nodiscard]] auto getPriority() const noexcept -> Priority { return m_priority; }

	/**
	 * @brief
	 *  The exception the action threw.
	 * @return The exception, null unless the task failed.
	 */
	[[nodiscard]] auto getError() const noexcept -> const std::exception_ptr& { return m_error; }

	/**
	 * @brief
	 *  Check if process is still running. If terminated, execute its corresponding termination program.
	 */
	void poll();

private:
	/// The Task state.
	State m_state = State::Waiting;
	/// The order of the start.
	Priority m_priority = Priority::Normal;
	/// The end of the action, with the exception it threw (null when it returned).
	std::future<std::exception_ptr> m_future;
	/// What to run.
	CancellableAction m_action;
	/// What to do when terminated.
	Action m_termination;
	/// What to do when the action threw.
	Failure m_failure;
	/// The exception the action threw.
	std::exception_ptr m_error;
	/// The cancellation request of the task.
	std::stop_source m_stop;
	/// The task ID given by the scheduler.
	size_t m_taskId = 0;

	friend class Scheduler;
	friend struct SchedulerImpl;
};

}// namespace owl::core::task
