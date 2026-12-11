/**
 * @file Profiler.cpp
 * @author Silmaen
 * @date 07/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "debug/Profiler.h"

#ifdef OWL_PROFILER_TRACY
#include "core/external/tracy.h"
#endif
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <mutex>
#include <thread>
#include <vector>

namespace owl::debug {

#ifdef OWL_PROFILER_TRACY
static_assert(sizeof(ProfileSourceLocation) == sizeof(___tracy_source_location_data));
static_assert(offsetof(ProfileSourceLocation, name) == offsetof(___tracy_source_location_data, name));
static_assert(offsetof(ProfileSourceLocation, function) == offsetof(___tracy_source_location_data, function));
static_assert(offsetof(ProfileSourceLocation, file) == offsetof(___tracy_source_location_data, file));
static_assert(offsetof(ProfileSourceLocation, line) == offsetof(___tracy_source_location_data, line));
static_assert(offsetof(ProfileSourceLocation, color) == offsetof(___tracy_source_location_data, color));
#endif

auto getProfilerBackend() noexcept -> ProfilerBackend {
#if defined(OWL_PROFILER_TRACY)
	return ProfilerBackend::Tracy;
#elif defined(OWL_PROFILER_CHROME)
	return ProfilerBackend::Chrome;
#else
	return ProfilerBackend::None;
#endif
}

ProfileZone::ProfileZone([[maybe_unused]] const ProfileSourceLocation* iLocation) noexcept {
#ifdef OWL_PROFILER_TRACY
	const auto ctx = ___tracy_emit_zone_begin(reinterpret_cast<const ___tracy_source_location_data*>(iLocation), 1);
	m_id = ctx.id;
	m_active = ctx.active;
#endif
}

ProfileZone::~ProfileZone() {
#ifdef OWL_PROFILER_TRACY
	if (m_active != 0)
		___tracy_emit_zone_end(TracyCZoneCtx{.id = m_id, .active = m_active});
#endif
}

void markProfilerFrame() noexcept {
#ifdef OWL_PROFILER_TRACY
	___tracy_emit_frame_mark(nullptr);
#endif
}

void setProfilerThreadName([[maybe_unused]] const char* iName) noexcept {
#ifdef OWL_PROFILER_TRACY
	___tracy_set_thread_name(iName);
#endif
}

auto isProfilerConnected() noexcept -> bool {
#ifdef OWL_PROFILER_TRACY
	return ___tracy_connected() != 0;
#else
	return false;
#endif
}

struct Profiler::ThreadBuffer {
	ThreadBuffer() { get().attach(*this); }
	~ThreadBuffer() { get().detach(*this); }
	ThreadBuffer(const ThreadBuffer&) = delete;
	ThreadBuffer(ThreadBuffer&&) = delete;
	auto operator=(const ThreadBuffer&) -> ThreadBuffer& = delete;
	auto operator=(ThreadBuffer&&) -> ThreadBuffer& = delete;

	// Taken by its thread at each result and by the end of the session only: never waited for in between.
	std::mutex mutex;
	// The results of the session.
	std::vector<ProfileResult> events;
	// Number of the thread in the session file.
	uint32_t thread = 0;
};

Profiler::Profiler() = default;

// Out of line: an inline accessor would give the executable and the engine library one instance each on Windows.
auto Profiler::get() -> Profiler& {
	static Profiler instance;
	return instance;
}

Profiler::~Profiler() {
	// At exit: a failed write of the last session has nowhere to go.
	try {
		endSession();
	} catch (...) { std::fputs("Profiler: The last session could not be written.\n", stderr); }
}

auto Profiler::localBuffer() -> ThreadBuffer& {
	thread_local ThreadBuffer s_buffer;
	return s_buffer;
}

void Profiler::attach(ThreadBuffer& ioBuffer) {
	const std::lock_guard<std::mutex> lock(m_profilerMutex);
	ioBuffer.thread = m_nextThread++;
	m_buffers.push_back(&ioBuffer);
}

void Profiler::detach(ThreadBuffer& ioBuffer) {
	const std::lock_guard<std::mutex> lock(m_profilerMutex);
	std::erase(m_buffers, &ioBuffer);
	const std::lock_guard<std::mutex> bufferLock(ioBuffer.mutex);
	if (m_currentSession)
		for (const auto& event: ioBuffer.events) m_finished.emplace_back(event, ioBuffer.thread);
	ioBuffer.events.clear();
}

void Profiler::beginSession(const std::string& iName, const std::string& iFilepath) {
	const std::lock_guard<std::mutex> lock(m_profilerMutex);
	if (m_currentSession) {

		if (core::Log::initiated()) {
			OWL_CORE_WARN("Profiler: Session '{}' begins while session '{}' is open, the open one ends.", iName,
						  m_currentSession->name)
		}
		internalEndSession();
	}
	m_outputStream.open(iFilepath);

	if (m_outputStream.is_open()) {
		m_currentSession = mkUniq<ProfileSession>(iName);
		writeHeader();
		m_recording = true;
	} else {
		if (core::Log::initiated()) {// Edge case: BeginSession() might be  before Log::Init()
			OWL_CORE_ERROR("Profiler: Could not open results file '{}'.", iFilepath)
		}
	}
}

void Profiler::endSession() {
	const std::lock_guard<std::mutex> lock(m_profilerMutex);
	internalEndSession();
}

void Profiler::writeProfile(const ProfileResult& iResult) {
	if (!m_recording.load(std::memory_order_relaxed))
		return;
	auto& buffer = localBuffer();
	const std::lock_guard<std::mutex> lock(buffer.mutex);
	buffer.events.push_back(iResult);
}

void Profiler::writeEvent(const ProfileResult& iResult, const uint32_t iThread) {
	m_outputStream << std::format(R"(,{{"cat":"function","dur":{},"name":"{}","ph":"X","pid":0,"tid":{},"ts":{:.3f}}})",
								  iResult.elapsedTime.count(), iResult.name, iThread, iResult.start.count());
}

void Profiler::writeHeader() {
	m_outputStream << R"({"otherData": {},"traceEvents":[{})";
	m_outputStream.flush();
}

void Profiler::writeFooter() {
	m_outputStream << "]}";
	m_outputStream.flush();
}

void Profiler::internalEndSession() {
	if (!m_currentSession)
		return;
	m_recording = false;
	for (auto* buffer: m_buffers) {
		const std::lock_guard<std::mutex> bufferLock(buffer->mutex);
		for (const auto& event: buffer->events) writeEvent(event, buffer->thread);
		buffer->events.clear();
	}
	for (const auto& [event, thread]: m_finished) writeEvent(event, thread);
	m_finished.clear();
	writeFooter();
	m_outputStream.close();
	m_currentSession.reset();
}

ProfileTimer::ProfileTimer(const char* iName) : m_name(iName), m_startTimePoint{std::chrono::steady_clock::now()} {}

ProfileTimer::~ProfileTimer() {
	if (!m_stopped)
		stop();
}

void ProfileTimer::stop() {
	const auto endTimePoint = std::chrono::steady_clock::now();
	const auto highResStart = FloatingPointMicroseconds{m_startTimePoint.time_since_epoch()};
	const auto elapsedTime =
			std::chrono::time_point_cast<std::chrono::microseconds>(endTimePoint).time_since_epoch() -
			std::chrono::time_point_cast<std::chrono::microseconds>(m_startTimePoint).time_since_epoch();

	Profiler::get().writeProfile({.name = m_name,
								  .start = highResStart,
								  .elapsedTime = elapsedTime,
								  .threadId = std::this_thread::get_id()});

	m_stopped = true;
}

}// namespace owl::debug
