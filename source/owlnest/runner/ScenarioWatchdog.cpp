/**
 * @file ScenarioWatchdog.cpp
 * @author Silmaen
 * @date 19/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "ScenarioWatchdog.h"

#include "core/Log.h"
#include "debug/LogSink.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <string_view>
#include <system_error>
#include <thread>

#ifdef OWL_PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace owl::nest::runner {

namespace {

constexpr int g_StallExitCode = 7;

auto phaseName(const ScenarioWatchdog::Phase iPhase) -> std::string_view {
	switch (iPhase) {
		case ScenarioWatchdog::Phase::Starting:
			return "starting (scene load, before the first frame)";
		case ScenarioWatchdog::Phase::Playing:
			return "playing";
		case ScenarioWatchdog::Phase::ShuttingDown:
			return "shutting down (verdict printed above)";
		case ScenarioWatchdog::Phase::Exiting:
			return "destroying the static objects after main (verdict printed above)";
	}
	return "unknown";
}

std::atomic<ScenarioWatchdog*> g_instance{nullptr};

// On Windows `_Exit` detaches the DLLs once the other threads are killed, and can wait on a lock one of them held.
[[noreturn]] void exitNow(const int iCode) {
#ifdef OWL_PLATFORM_WINDOWS
	TerminateProcess(GetCurrentProcess(), static_cast<UINT>(iCode));
#endif
	std::_Exit(iCode);
}

}// namespace

ScenarioWatchdog::ScenarioWatchdog(const clock::duration iLimit, const clock::duration iShutdownLimit,
								   const size_t iStepCount, const clock::time_point iStart)
	: m_limit{iLimit}, m_shutdownLimit{iShutdownLimit}, m_stepCount{iStepCount}, m_lastProgress{iStart} {}

void ScenarioWatchdog::onFrame(const size_t iStep) noexcept {
	m_step.store(iStep, std::memory_order_relaxed);
	m_frame.fetch_add(1, std::memory_order_relaxed);
	m_phase.store(Phase::Playing, std::memory_order_relaxed);
	m_progress.fetch_add(1, std::memory_order_release);
}

void ScenarioWatchdog::onShutdown(const int iVerdict) noexcept {
	m_verdict.store(iVerdict, std::memory_order_relaxed);
	m_phase.store(Phase::ShuttingDown, std::memory_order_relaxed);
	m_progress.fetch_add(1, std::memory_order_release);
}

void ScenarioWatchdog::onExit() noexcept {
	m_phase.store(Phase::Exiting, std::memory_order_relaxed);
	m_progress.fetch_add(1, std::memory_order_release);
}

auto ScenarioWatchdog::getStallExitCode() const noexcept -> int {
	const auto phase = m_phase.load(std::memory_order_relaxed);
	if (phase == Phase::ShuttingDown || phase == Phase::Exiting)
		return m_verdict.load(std::memory_order_relaxed);
	return g_StallExitCode;
}

auto ScenarioWatchdog::check(const clock::time_point iNow, const std::string_view iLastLog)
		-> std::optional<std::string> {
	if (const uint64_t progress = m_progress.load(std::memory_order_acquire); progress != m_seenProgress) {
		m_seenProgress = progress;
		m_lastProgress = iNow;
		return std::nullopt;
	}
	const auto phase = m_phase.load(std::memory_order_relaxed);
	const bool afterVerdict = phase == Phase::ShuttingDown || phase == Phase::Exiting;
	const auto stalled = iNow - m_lastProgress;
	if (stalled <= (afterVerdict ? m_shutdownLimit : m_limit))
		return std::nullopt;
	const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(stalled).count();
	std::string message =
			std::format("Scenario watchdog: no progress for {} s, stuck while {}", seconds, phaseName(phase));
	if (phase == Phase::Playing)
		message += std::format(", frame {}, step {}/{}", m_frame.load(std::memory_order_relaxed),
							   std::min(m_step.load(std::memory_order_relaxed) + 1, m_stepCount), m_stepCount);
	if (phase == Phase::ShuttingDown && !iLastLog.empty())
		message += std::format(", last log '{}'", iLastLog);
	if (afterVerdict)
		message += std::format(", exiting with the verdict {}", m_verdict.load(std::memory_order_relaxed));
	message += ".";
	return message;
}

auto ScenarioWatchdog::limitFor(const char* iScale) -> clock::duration {
	constexpr auto baseLimit = std::chrono::seconds{120};
	if (iScale == nullptr)
		return baseLimit;
	uint32_t factor = 1;
	const std::string_view text{iScale};
	if (const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), factor);
		error != std::errc{} || factor == 0)
		return baseLimit;
	return baseLimit * factor;
}

auto ScenarioWatchdog::shutdownLimitFor(const char* iScale) -> clock::duration {
	constexpr auto baseLimit = std::chrono::seconds{15};
	return baseLimit * (limitFor(iScale) / limitFor(nullptr));
}

void ScenarioWatchdog::start(const size_t iStepCount) {
	if (g_instance.load() != nullptr)
		return;
	const char* scale = std::getenv("OWL_SCRIPT_TIME_SCALE");
	// NOLINTNEXTLINE(cppcoreguidelines-owning-memory) never destroyed: it watches the process exit too.
	auto* watchdog = new ScenarioWatchdog(limitFor(scale), shutdownLimitFor(scale), iStepCount, clock::now());
	g_instance.store(watchdog);
	// Runs before the static objects of the engine are destroyed (they were built before): the log is not read after.
	std::atexit([]() -> void {
		auto* instance = g_instance.load();
		if (instance == nullptr)
			return;
		instance->onExit();
#ifdef OWL_PLATFORM_WINDOWS
		// Verdict out, engine down: nothing is left to destroy.
		std::fflush(nullptr);
		exitNow(instance->getStallExitCode());
#endif
	});
	std::thread([watchdog]() -> void {
		const auto tick = std::min<clock::duration>(watchdog->m_shutdownLimit / 4, std::chrono::seconds{1});
		while (true) {
			std::this_thread::sleep_for(tick);
			const auto now = clock::now();
			auto stall = watchdog->check(now);
			if (stall.has_value() && watchdog->m_phase.load(std::memory_order_relaxed) == Phase::ShuttingDown) {
				if (const auto entries = core::Log::getLogBuffer().getEntries(); !entries.empty())
					stall = watchdog->check(now, entries.back().message);
			}
			if (stall.has_value()) {
				// Not std::println: on MinGW its console path lives in libstdc++exp, which nothing links.
				std::fputs(std::format("{}\n", *stall).c_str(), stderr);
				std::fflush(stderr);
				exitNow(watchdog->getStallExitCode());
			}
		}
	}).detach();
}

auto ScenarioWatchdog::get() -> ScenarioWatchdog* { return g_instance.load(); }

}// namespace owl::nest::runner
