/**
 * @file async_test.cpp
 * @author Silmaen
 * @date 25/12/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/task/Scheduler.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace owl::core;
using namespace owl::core::task;

namespace {

/// Poll a condition until it holds, with a wide deadline: a loaded machine may start a worker very late.
template<typename Pred>
void waitUntil(Pred&& iPred) {
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
	while (!iPred() && std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

}// namespace

TEST(core_task, SchedulerBasic) {
	Scheduler scheduler;
	Timestep ts;

	// non existing tasks.
	EXPECT_FALSE(scheduler.isTaskFinished(85));
	EXPECT_FALSE(scheduler.isTaskRunning(85));
	EXPECT_FALSE(scheduler.isTaskInQueue(85));

	// do a frame with empty queue
	ts.forceUpdate(std::chrono::milliseconds(100));
	scheduler.frame(ts);

	// add an empty task
	EXPECT_EQ(scheduler.pushTask(Task([&] -> void {})), 1);
	EXPECT_FALSE(scheduler.isTaskFinished(1));
	EXPECT_FALSE(scheduler.isTaskRunning(1));
	EXPECT_TRUE(scheduler.isTaskInQueue(1));

	// faking a new frame
	ts.forceUpdate(std::chrono::milliseconds(100));
	scheduler.frame(ts);

	EXPECT_FALSE(scheduler.isTaskFinished(1));
	EXPECT_TRUE(scheduler.isTaskRunning(1));
	EXPECT_FALSE(scheduler.isTaskInQueue(1));

	// faking a new frame
	// the worker may start late on a loaded machine: keep framing (empty queue) until the task is polled as done
	waitUntil([&]() -> bool {
		ts.forceUpdate(std::chrono::milliseconds(100));
		scheduler.frame(ts);
		return scheduler.isTaskFinished(1);
	});

	EXPECT_TRUE(scheduler.isTaskFinished(1));
	EXPECT_FALSE(scheduler.isTaskRunning(1));
	EXPECT_FALSE(scheduler.isTaskInQueue(1));
}

TEST(core_task, SchedulerTasks) {
	uint8_t counter = 0;
	{
		Scheduler scheduler;
		Timestep ts;
		std::atomic_bool workDone = false;

		EXPECT_FALSE(scheduler.hasPendingTasks());
		scheduler.pushTask(Task([&] -> void { workDone = true; }, [&] -> void { counter++; }));
		EXPECT_TRUE(scheduler.hasPendingTasks());
		ts.forceUpdate(std::chrono::milliseconds(100));
		scheduler.frame(ts);
		waitUntil([&]() -> bool { return workDone.load(); });
		// the termination callback only runs once a frame polls the finished future
		EXPECT_EQ(counter, 0);
		waitUntil([&]() -> bool {
			ts.forceUpdate(std::chrono::milliseconds(100));
			scheduler.frame(ts);
			return counter == 1;
		});
		EXPECT_EQ(counter, 1);
		EXPECT_FALSE(scheduler.hasPendingTasks());
		scheduler.pushTask(Task([&] -> void {}, [&] -> void { counter++; }));
		scheduler.pushTask(Task([&] -> void {}, [&] -> void { counter++; }));
		scheduler.pushTask(Task([&] -> void {}, [&] -> void { counter++; }));
		EXPECT_TRUE(scheduler.isTaskInQueue(4));
		scheduler.clearQueue();
		EXPECT_EQ(counter, 1);
		EXPECT_FALSE(scheduler.isTaskInQueue(4));
		// this task should be destroyed with the scheduler, with no possibility to run.
		EXPECT_EQ(scheduler.pushTask(Task([&] -> void { counter++; }, [&] -> void { counter++; })), 5);
	}
	EXPECT_EQ(counter, 1);
}


TEST(core_task, SchedulerTimers) {
	Scheduler scheduler;
	Timestep ts;
	std::atomic_uint32_t counter = 0;
	const auto t1 = scheduler.pushTimer({.exec = [&] -> void { ++counter; },
										 .frequency = std::chrono::milliseconds(300),
										 .async = false,
										 .iteration = 0});
	const auto t2 = scheduler.pushTimer({.exec = [&] -> void { ++counter; },
										 .frequency = std::chrono::milliseconds(200),
										 .async = true,
										 .iteration = 0});
	const auto t3 = scheduler.pushTimer({.exec = [&] -> void { ++counter; },
										 .frequency = std::chrono::milliseconds(100),
										 .async = false,
										 .iteration = 3});
	// all must run once at the beginning! -> task 2 not yet executed but a task should have been created
	scheduler.frame(ts);// t1, t2->async, t3(1)
	EXPECT_EQ(counter, 2);
	EXPECT_TRUE(scheduler.isTaskInQueue(1));

	ts.forceUpdate(std::chrono::milliseconds(101));
	scheduler.frame(ts);// a_t2, t3(2)
	waitUntil([&]() -> bool { return counter >= 4; });
	EXPECT_EQ(counter, 4);

	t1.lock()->setPaused(true);
	t1.lock()->togglePaused();
	t2.lock()->togglePaused();
	t2.lock()->setPaused(false);
	t3.lock()->pause();
	ts.forceUpdate(std::chrono::milliseconds(101));// total 202
	scheduler.frame(ts);// t2->async
	EXPECT_EQ(counter, 4);
	EXPECT_TRUE(scheduler.isTaskInQueue(2));

	ts.forceUpdate(std::chrono::milliseconds(101));// total 303
	scheduler.frame(ts);// t1, a_t2
	waitUntil([&]() -> bool { return counter >= 6; });
	EXPECT_EQ(counter, 6);

	t3.lock()->resume();
	ts.forceUpdate(std::chrono::milliseconds(101));// total 404
	scheduler.frame(ts);// t2->async, t3(3->X)
	EXPECT_EQ(counter, 7);


	scheduler.clearTimers();
	ts.forceUpdate(std::chrono::milliseconds(101));// total 505
	scheduler.frame(ts);// a_t2
	waitUntil([&]() -> bool { return counter >= 8; });
	EXPECT_EQ(counter, 8);
}

TEST(core_task, SchedulerConcurrency) {
	Scheduler scheduler;
	Timestep const ts;
	const auto hwThreads = std::thread::hardware_concurrency();
	if (hwThreads < 6) {
		GTEST_SKIP() << "Test requires hardware_concurrency() >= 6, got " << hwThreads;
	}
	std::atomic_uint32_t started = 0;
	std::atomic_uint32_t running = 0;
	std::atomic_uint32_t maxConcurrent = 0;
	std::atomic_uint32_t completed = 0;

	// Submit hwThreads tasks that all run simultaneously.  A start-barrier lets every worker reach the
	// measurement window before any of them exits — otherwise on CPU-restricted runners (sanitizer
	// containers, cgroups) the workers wake up serially and `maxConcurrent` reflects scheduler latency
	// rather than the pool's true parallelism.
	for (unsigned i = 0; i < hwThreads; ++i) {
		scheduler.pushTask(Task(
				[&, hwThreads] -> void {
					++started;
					const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
					while (started.load() < hwThreads && std::chrono::steady_clock::now() < deadline) {
						std::this_thread::yield();
					}
					++running;
					const auto cur = running.load();
					auto prev = maxConcurrent.load();
					while (cur > prev && !maxConcurrent.compare_exchange_weak(prev, cur)) {}
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
					--running;
				},
				[&] -> void { ++completed; }));
	}
	scheduler.waitEmptyQueue();
	EXPECT_EQ(completed, hwThreads);
	// More than 5 tasks run at once on this machine.
	EXPECT_GT(maxConcurrent, 5u);
}

TEST(core_task, SchedulerStress) {
	Scheduler scheduler;
	constexpr size_t taskCount = 100;
	std::atomic_uint32_t counter = 0;

	for (size_t i = 0; i < taskCount; ++i) {
		scheduler.pushTask(Task([&] -> void { ++counter; }));
	}
	scheduler.waitEmptyQueue();
	EXPECT_EQ(counter, taskCount);
}

TEST(SchedulerParallelFor, coversEveryItemOnce) {
	Scheduler scheduler;
	for (const size_t count: {size_t{0}, size_t{1}, size_t{7}, size_t{1000}, size_t{100001}}) {
		std::vector<std::atomic<uint8_t>> hits(count);
		scheduler.parallelFor(count, 16, [&hits](const size_t iBegin, const size_t iEnd) -> void {
			for (size_t i = iBegin; i < iEnd; ++i) hits[i].fetch_add(1);
		});
		for (size_t i = 0; i < count; ++i) ASSERT_EQ(hits[i].load(), 1) << count << " at " << i;
	}
}

TEST(SchedulerParallelFor, smallCountRunsOnTheCaller) {
	Scheduler scheduler;
	const auto caller = std::this_thread::get_id();
	size_t chunks = 0;
	scheduler.parallelFor(10, 100, [&](const size_t iBegin, const size_t iEnd) -> void {
		++chunks;
		EXPECT_EQ(std::this_thread::get_id(), caller);
		EXPECT_EQ(iBegin, 0u);
		EXPECT_EQ(iEnd, 10u);
	});
	EXPECT_EQ(chunks, 1u);
}

TEST(core_task, AFailedActionRunsTheFailureNotTheTermination) {
	Scheduler scheduler;
	bool ended = false;
	std::string error;
	scheduler.pushTask(Task([] [[noreturn]] -> void { throw std::runtime_error("broken"); },
							[&] -> void { ended = true; },
							[&](const std::exception_ptr& iError) -> void {
								try {
									std::rethrow_exception(iError);
								} catch (const std::runtime_error& failure) { error = failure.what(); }
							}));
	scheduler.waitEmptyQueue();
	EXPECT_FALSE(ended);
	EXPECT_EQ(error, "broken");
	EXPECT_TRUE(scheduler.isTaskFinished(1));
	// Without a failure callback, the failure is logged and the termination still does not run.
	scheduler.pushTask(Task([] [[noreturn]] -> void { throw 42; }, [&] -> void { ended = true; }));
	scheduler.waitEmptyQueue();
	EXPECT_FALSE(ended);
}

TEST(core_task, ANewTaskHasTheNormalPriorityAndNoError) {
	Task task([] -> void {});
	EXPECT_EQ(task.getPriority(), Task::Priority::Normal);
	EXPECT_EQ(task.getError(), nullptr);
	EXPECT_EQ(task.getState(), Task::State::Waiting);
	task.setPriority(Task::Priority::Low);
	EXPECT_EQ(task.getPriority(), Task::Priority::Low);
}

TEST(core_task, AWaitingTaskIsCancelled) {
	Scheduler scheduler;
	bool ran = false;
	const auto id = scheduler.pushTask(Task([&] -> void { ran = true; }, [&] -> void { ran = true; }));
	EXPECT_TRUE(scheduler.cancelTask(id));
	EXPECT_FALSE(scheduler.cancelTask(id));
	EXPECT_FALSE(scheduler.isTaskInQueue(id));
	scheduler.waitEmptyQueue();
	EXPECT_FALSE(ran);
	EXPECT_FALSE(scheduler.cancelTask(999));
}

TEST(core_task, ARunningTaskStopsWhenCancelled) {
	Scheduler scheduler;
	std::atomic<bool> started{false};
	bool ended = false;
	const auto id = scheduler.pushTask(Task(
			[&](const std::stop_token& iStop) -> void {
				started = true;
				while (!iStop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
			},
			[&] -> void { ended = true; }));
	Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(16));
	scheduler.frame(ts);
	waitUntil([&] -> bool { return started.load(); });
	EXPECT_TRUE(scheduler.isTaskRunning(id));
	EXPECT_TRUE(scheduler.cancelTask(id));
	scheduler.waitRunning();
	EXPECT_FALSE(ended);
	EXPECT_TRUE(scheduler.isTaskFinished(id));
}

TEST(core_task, AHighPriorityTaskStartsFirst) {
	Scheduler scheduler;
	const auto slots = std::max(std::thread::hardware_concurrency(), 1u);
	// Every slot taken by a task waiting for its release.
	std::vector<owl::uniq<std::atomic<bool>>> releases;
	for (uint32_t index = 0; index < slots; ++index) {
		auto& release = releases.emplace_back(owl::mkUniq<std::atomic<bool>>(false));
		scheduler.pushTask(Task([flag = release.get()] -> void { flag->wait(false); }));
	}
	Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(16));
	scheduler.frame(ts);
	const auto low = scheduler.pushTask(std::move(Task([] -> void {}).setPriority(Task::Priority::Low)));
	const auto normal = scheduler.pushTask(Task([] -> void {}));
	const auto high = scheduler.pushTask(std::move(Task([] -> void {}).setPriority(Task::Priority::High)));
	scheduler.frame(ts);
	EXPECT_TRUE(scheduler.isTaskInQueue(high));
	// One slot frees: the high priority task takes it.
	releases.front()->store(true);
	releases.front()->notify_all();
	waitUntil([&] -> bool {
		scheduler.frame(ts);
		return !scheduler.isTaskInQueue(high);
	});
	EXPECT_TRUE(scheduler.isTaskInQueue(normal));
	EXPECT_TRUE(scheduler.isTaskInQueue(low));
	for (const auto& release: releases) {
		release->store(true);
		release->notify_all();
	}
	scheduler.waitEmptyQueue();
	EXPECT_TRUE(scheduler.isTaskFinished(low));
}
