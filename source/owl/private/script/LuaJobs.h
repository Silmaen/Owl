/**
 * @file LuaJobs.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/expected.h"
#include "script/LuaPlainData.h"
#include "script/ScriptEngine.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::script {

/**
 * @brief
 *  The jobs a script started (`jobs.start`): each one runs a Lua module on a worker thread, in a Lua state of its own
 *  that shares nothing with the scene.
 *
 * The sources of the module and of those it requires are read by `start`, on the main thread: a running job touches
 * neither the packs nor the asset folders. A few jobs run at a time over the whole process, the others wait in the
 * order they were started. The object belongs to the Lua state of the script: its destruction cancels what still runs,
 * without waiting for it. Main thread only.
 */
class LuaJobs final {
public:
	/// What a job came to.
	enum struct Status : uint8_t {
		Unknown,///< No such job: never started, cancelled, or its outcome already taken.
		Running,///< Waiting for its turn or running.
		Done,///< Finished, with its result.
		Failed,///< Stopped by an error or a quota.
	};
	/// The state of a job, with its outcome once it ended.
	struct Outcome {
		/// The state.
		Status status{Status::Unknown};
		/// The value the job returned, for `Status::Done`.
		PlainData result;
		/// Why it failed, for `Status::Failed`.
		std::string error;
	};
	/// Most jobs of one script whose outcome was not taken.
	static constexpr size_t maxJobs = 64;

	LuaJobs() = default;

	LuaJobs(const LuaJobs&) = delete;

	LuaJobs(LuaJobs&&) = delete;

	auto operator=(const LuaJobs&) -> LuaJobs& = delete;

	auto operator=(LuaJobs&&) -> LuaJobs& = delete;

	~LuaJobs();

	/**
	 * @brief
	 *  Start a job.
	 * @param[in] iModule Name of the module, which returns the function to run.
	 * @param[in] iArguments The argument of the function.
	 * @param[in] iReader Reader of the module files, called before the function returns only.
	 * @param[in,out] ioScheduler Scheduler running the job; null to run it at once on the calling thread.
	 * @return The id of the job, or why it cannot start.
	 */
	auto start(const std::string& iModule, PlainData iArguments, const ModuleReader& iReader,
			   core::task::Scheduler* ioScheduler) -> expected<uint64_t, std::string>;

	/**
	 * @brief
	 *  The state of a job; the outcome of an ended job is given once, then the job is forgotten.
	 * @param[in] iId Id of the job.
	 * @return The state and the outcome.
	 */
	auto poll(uint64_t iId) -> Outcome;

	/**
	 * @brief
	 *  Stop a job and forget it.
	 * @param[in] iId Id of the job.
	 * @return False when there is no such job.
	 */
	auto cancel(uint64_t iId) -> bool;

	/// A job, shared with the worker running it.
	struct Job;

private:
	/// The jobs whose outcome was not taken, by id.
	std::map<uint64_t, shared<Job>> m_jobs;
	/// Id of the next job.
	uint64_t m_nextId{1};
};

}// namespace owl::script
