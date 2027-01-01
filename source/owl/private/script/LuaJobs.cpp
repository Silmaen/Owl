/**
 * @file LuaJobs.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaJobs.h"

#include "core/external/lua.h"
#include "core/task/Scheduler.h"
#include "core/task/SchedulerImpl.h"
#include "core/task/Task.h"
#include "script/LuaBindings.h"
#include "script/LuaEngine.h"
#include "script/ModuleNames.h"
#include "script/ScriptEngine.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <format>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace owl::script {

struct LuaJobs::Job {
	std::string module;
	PlainData arguments;
	// Closed by the worker as soon as the job ends.
	uniq<LuaEngine> engine;
	std::atomic<bool> cancelled{false};
	// Set last: the outcome below belongs to the worker until then, to the main thread after.
	std::atomic<bool> finished{false};
	Outcome outcome;
};

namespace {

using Job = LuaJobs::Job;

// A job has the quotas of a script, times these.
constexpr size_t g_MemoryFactor = 2;
constexpr uint64_t g_TimeFactor = 240;
constexpr size_t g_MaxRunning = 4;

auto jobQuotas() -> ScriptQuotas {
	const auto script = ScriptEngine::getDefaultQuotas();
	const auto time = std::min<uint64_t>(script.timePerCallMs * g_TimeFactor, std::numeric_limits<uint32_t>::max());
	return {.memoryBytes = script.memoryBytes * g_MemoryFactor, .timePerCallMs = static_cast<uint32_t>(time)};
}

// The module and those it requires, by file: read at once, for the job to read no file.
auto readModules(const std::string& iModule, const ModuleReader& iReader)
		-> std::map<std::string, std::vector<uint8_t>> {
	std::map<std::string, std::vector<uint8_t>> files;
	std::vector<std::string> names{iModule};
	while (!names.empty()) {
		const auto file = getModuleFile(names.back());
		names.pop_back();
		if (files.contains(file))
			continue;
		auto data = iReader(file);
		if (!data)
			continue;
		for (auto& name: findModuleNames({data->begin(), data->end()})) names.push_back(std::move(name));
		files.emplace(file, std::move(*data));
	}
	return files;
}

// Runs in the state of the job, in protected mode: the result is copied out before the state closes.
auto jobMain(lua_State* iState) -> int {
	auto& job = *static_cast<Job*>(lua_tolightuserdata(iState, 1));
	lua_getglobal(iState, "math");
	lua_getfield(iState, -1, "randomseed");
	// 53 bits: what a Lua number holds.
	lua_pushnumber(iState, static_cast<lua_Number>(job.arguments.hash >> 11U));
	lua_call(iState, 1, 0);
	lua_getglobal(iState, "require");
	lua_pushlstring(iState, job.module.data(), job.module.size());
	lua_call(iState, 1, 1);
	if (!lua_isfunction(iState, -1))
		luaL_error(iState, "the module '%s' returns a %s: a job module returns the function to run", job.module.c_str(),
				   luaL_typename(iState, -1));
	pushPlainData(iState, job.arguments);
	lua_call(iState, 1, 1);
	std::string error;
	auto result = readPlainData(iState, -1, error);
	if (!result)
		luaL_error(iState, "the result cannot be returned: %s", error.c_str());
	job.outcome.result = std::move(*result);
	return 0;
}

void runJob(Job& ioJob) {
	if (!ioJob.cancelled.load()) {
		OWL_PROFILE_SCOPE("Script job")

		auto& outcome = ioJob.outcome;
		try {
			registerJobBindings(ioJob.engine->getState());
			auto call = ioJob.engine->callNative(jobMain, &ioJob, std::format("job '{}'", ioJob.module));
			outcome.status = call.ok ? LuaJobs::Status::Done : LuaJobs::Status::Failed;
			outcome.error = std::move(call.message);
		} catch (const std::exception& exception) {
			outcome.status = LuaJobs::Status::Failed;
			outcome.error = exception.what();
		}
		if (outcome.status == LuaJobs::Status::Failed && !ioJob.cancelled.load()) {
			OWL_CORE_ERROR("Jobs: Job '{}' failed: {}.", ioJob.module, outcome.error)
		}
	}
	ioJob.engine.reset();
	ioJob.arguments = {};
	ioJob.finished.store(true);
}

// The jobs waiting for a worker, every script together: a few scheduler tasks run them one after the other.
class JobQueue final {
public:
	JobQueue() = default;

	JobQueue(const JobQueue&) = delete;

	JobQueue(JobQueue&&) = delete;

	auto operator=(const JobQueue&) -> JobQueue& = delete;

	auto operator=(JobQueue&&) -> JobQueue& = delete;

	~JobQueue() = delete;

	static auto instance() -> JobQueue& {
		// Never destroyed: a worker may still hold it while the static objects go.
		static auto* queue = new JobQueue();// NOLINT(cppcoreguidelines-owning-memory) intentional leak.
		return *queue;
	}

	void push(const shared<Job>& iJob, core::task::Scheduler& ioScheduler) {
		// A quarter of the workers: the loads and the parallel loops of the engine keep the others.
		const size_t limit = std::clamp<size_t>(ioScheduler.getWorkerCount() / 4, 1, g_MaxRunning);
		{
			const std::scoped_lock<std::mutex> lock{m_mutex};
			m_waiting.push_back(iJob);
			if (m_runners >= limit)
				return;
			++m_runners;
		}
		core::task::Task task{[runner = mkShared<Runner>(*this),
							   shutdown = ioScheduler.getImplementation().shutdown.get_token()]() -> void {
			while (const auto job = runner->next()) {
				const std::stop_callback onShutdown{shutdown, [&job]() -> void { job->cancelled.store(true); }};
				runJob(*job);
			}
		}};
		task.setPriority(core::task::Task::Priority::Low);
		ioScheduler.pushTask(std::move(task));
	}

	// Cancels a job, without waiting for it when it runs.
	void cancel(const shared<Job>& iJob) {
		iJob->cancelled.store(true);
		const std::scoped_lock<std::mutex> lock{m_mutex};
		std::erase(m_waiting, iJob);
	}

private:
	// The place of a task among the running ones, given back when it finds no job or is dropped before it starts.
	class Runner final {
	public:
		explicit Runner(JobQueue& ioQueue) : m_queue{ioQueue} {}

		Runner(const Runner&) = delete;

		Runner(Runner&&) = delete;

		auto operator=(const Runner&) -> Runner& = delete;

		auto operator=(Runner&&) -> Runner& = delete;

		~Runner() {
			const std::scoped_lock<std::mutex> lock{m_queue.m_mutex};
			if (!m_left)
				--m_queue.m_runners;
		}

		// The next job, null when none waits. Leaving is under the same lock: a job pushed then starts a new task.
		auto next() -> shared<Job> {
			const std::scoped_lock<std::mutex> lock{m_queue.m_mutex};
			if (m_queue.m_waiting.empty()) {
				m_left = true;
				--m_queue.m_runners;
				return nullptr;
			}
			auto job = std::move(m_queue.m_waiting.front());
			m_queue.m_waiting.pop_front();
			return job;
		}

	private:
		JobQueue& m_queue;
		bool m_left{false};
	};

	std::mutex m_mutex;
	std::deque<shared<Job>> m_waiting;
	size_t m_runners{0};
};

}// namespace

LuaJobs::~LuaJobs() {
	for (const auto& [id, job]: m_jobs) JobQueue::instance().cancel(job);
}

auto LuaJobs::start(const std::string& iModule, PlainData iArguments, const ModuleReader& iReader,
					core::task::Scheduler* ioScheduler) -> expected<uint64_t, std::string> {
	if (!isModuleName(iModule))
		return unexpected{std::format("'{}' is not a module name (words joined by dots: scripts.game.plan)", iModule)};
	if (m_jobs.size() >= maxJobs)
		return unexpected{std::format("{} jobs of this script wait for a `jobs.poll` or a `jobs.cancel`", maxJobs)};
	if (!iReader)
		return unexpected{std::string{"no module can be read by this script"}};
	auto modules = readModules(iModule, iReader);
	if (!modules.contains(getModuleFile(iModule)))
		return unexpected{std::format("no module '{}' (file '{}')", iModule, getModuleFile(iModule))};
	auto job = mkShared<Job>();
	job->module = iModule;
	job->arguments = std::move(iArguments);
	// Made here: its settings are those of the main thread.
	job->engine = mkUniq<LuaEngine>(jobQuotas());
	if (!job->engine->isValid())
		return unexpected{std::string{"the Lua state cannot be created"}};
	job->engine->setErrorContext([iModule]() -> std::string { return std::format("job '{}'", iModule); });
	job->engine->setCancelFlag(&job->cancelled);
	job->engine->setModuleReader(
			[files = std::move(modules)](const std::string& iPath) -> std::optional<std::vector<uint8_t>> {
				const auto found = files.find(iPath);
				return found != files.end() ? std::optional{found->second} : std::nullopt;
			});
	const auto id = m_nextId++;
	m_jobs.emplace(id, job);
	if (ioScheduler != nullptr)
		JobQueue::instance().push(job, *ioScheduler);
	else
		runJob(*job);
	return id;
}

auto LuaJobs::poll(const uint64_t iId) -> Outcome {
	const auto found = m_jobs.find(iId);
	if (found == m_jobs.end())
		return {};
	if (!found->second->finished.load())
		return {.status = Status::Running, .result = {}, .error = {}};
	// A job the end of its scheduler cancelled keeps the status Unknown.
	auto outcome = std::move(found->second->outcome);
	m_jobs.erase(found);
	return outcome;
}

auto LuaJobs::cancel(const uint64_t iId) -> bool {
	const auto found = m_jobs.find(iId);
	if (found == m_jobs.end())
		return false;
	JobQueue::instance().cancel(found->second);
	m_jobs.erase(found);
	return true;
}

}// namespace owl::script
