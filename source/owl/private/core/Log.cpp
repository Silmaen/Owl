/**
 * @file Log.cpp
 * @author Silmaen
 * @date 04/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/external/spdlog.h"
#include "debug/LogSink.h"
#include "platform/UserDirectory.h"
#ifdef OWL_PLATFORM_ANDROID
#include "platform/AndroidApp.h"
#endif

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
OWL_DIAG_DISABLE_CLANG("-Wundefined-func-template")
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#ifdef OWL_PLATFORM_ANDROID
#include <spdlog/sinks/android_sink.h>
#endif
OWL_DIAG_POP

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace owl::core {

namespace {
// NOLINTNEXTLINE(bugprone-throwing-static-initialization)
debug::LogBuffer g_logBuffer;

// Warnings and above flush at once (a flush per line cost a disk write); an Android log is read after a crash: all.
#ifdef OWL_PLATFORM_ANDROID
constexpr auto g_flushLevel = spdlog::level::trace;
#else
constexpr auto g_flushLevel = spdlog::level::warn;
#endif
std::atomic_bool g_flushEveryLine{false};

auto flushLevel() -> spdlog::level::level_enum {
	return g_flushEveryLine.load() ? spdlog::level::trace : g_flushLevel;
}

auto fromLevel(const Log::Level& iLevel) -> spdlog::level::level_enum {
	switch (iLevel) {
		case Log::Level::Error:
			return spdlog::level::err;
		case Log::Level::Warning:
			return spdlog::level::warn;
		case Log::Level::Info:
			return spdlog::level::info;
		case Log::Level::Debug:
			return spdlog::level::debug;
		case Log::Level::Trace:
			return spdlog::level::trace;
		case Log::Level::Off:
			return spdlog::level::off;
		case Log::Level::Critical:
			return spdlog::level::critical;
	}
	return spdlog::level::off;
}

auto toLevel(const spdlog::level::level_enum iLevel) -> Log::Level {
	switch (iLevel) {
		case spdlog::level::trace:
			return Log::Level::Trace;
		case spdlog::level::debug:
			return Log::Level::Debug;
		case spdlog::level::info:
			return Log::Level::Info;
		case spdlog::level::warn:
			return Log::Level::Warning;
		case spdlog::level::err:
			return Log::Level::Error;
		case spdlog::level::critical:
			return Log::Level::Critical;
		case spdlog::level::off:
		case spdlog::level::n_levels:
			return Log::Level::Off;
	}
	return Log::Level::Off;
}

class EditorLogSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
	explicit EditorLogSink(debug::LogBuffer& ioBuffer) : m_buffer{ioBuffer} {}

protected:
	void sink_it_(const spdlog::details::log_msg& iMsg) override {
		debug::LogEntry entry;
		entry.level = toLevel(iMsg.level);
		entry.loggerName = std::string(iMsg.logger_name.data(), iMsg.logger_name.size());
		entry.message = std::string(iMsg.payload.data(), iMsg.payload.size());
		entry.timestamp = iMsg.time;
		m_buffer.push(std::move(entry));
	}

	void flush_() override {}

private:
	debug::LogBuffer& m_buffer;
};
shared<spdlog::logger> g_CoreLogger;
shared<spdlog::logger> g_ClientLogger;
}// namespace
Log::Level Log::s_verbosity = Level::Info;
uint64_t Log::s_frameCounter = 0;
uint64_t Log::s_frequency = g_DefaultFrequency;

auto Log::parseLevel(const std::string_view iName) -> std::optional<Level> {
	std::string name{iName};
	std::ranges::transform(name, name.begin(),
						   [](const unsigned char iChar) -> char { return static_cast<char>(std::tolower(iChar)); });
	if (name == "trace")
		return Level::Trace;
	if (name == "debug")
		return Level::Debug;
	if (name == "info")
		return Level::Info;
	if (name == "warning" || name == "warn")
		return Level::Warning;
	if (name == "error")
		return Level::Error;
	if (name == "critical")
		return Level::Critical;
	if (name == "off")
		return Level::Off;
	return std::nullopt;
}

auto Log::getDefaultLevel() -> Level {
	if (const char* forced = std::getenv("OWL_LOG_VERBOSITY"); forced != nullptr) {
		if (const auto level = parseLevel(forced); level.has_value())
			return *level;
		// std::println to a FILE* does not link against the MinGW libc++ (std::__open_terminal).
		std::fputs(std::format("Log: Unknown OWL_LOG_VERBOSITY '{}', the default level applies.\n", forced).c_str(),
				   stderr);
	}
#if defined(OWL_DEBUG_BUILD) || defined(OWL_PLATFORM_ANDROID)
	return Level::Debug;
#else
	return Level::Info;
#endif
}

void Log::init(const Level& iLevel, const uint64_t iFrequency) {
	OWL_SCOPE_UNTRACK
	if (g_CoreLogger != nullptr) {
		OWL_CORE_DEBUG("Log: Logger already initialized.")
		return;
	}
	std::vector<spdlog::sink_ptr> logSinks;
	logSinks.emplace_back(mkShared<spdlog::sinks::stdout_color_sink_mt>());
#ifdef OWL_PLATFORM_ANDROID
	// An Android application has no console: logcat shows the log, under the tag "Owl".
	logSinks.emplace_back(mkShared<spdlog::sinks::android_sink_mt>("Owl"));
#endif
	const auto logFile = platform::getUserDirectory() / "logs" / "Owl.log";
#ifdef OWL_PLATFORM_ANDROID
	const auto previousLog = logFile.parent_path() / "Owl.previous.log";
	std::error_code renamed;
	std::filesystem::rename(logFile, previousLog, renamed);
#endif
#ifdef SPDLOG_WCHAR_FILENAMES
	logSinks.emplace_back(mkShared<spdlog::sinks::basic_file_sink_mt>(logFile.wstring(), true));
#else
	logSinks.emplace_back(mkShared<spdlog::sinks::basic_file_sink_mt>(logFile.string(), true));
#endif

#ifdef OWL_PLATFORM_ANDROID
	platform::android::startSharedLogExport(logFile, previousLog);
#endif

	logSinks.emplace_back(mkShared<EditorLogSink>(g_logBuffer));

	logSinks[0]->set_pattern("%^[%T] %n: %v%$");
	logSinks[1]->set_pattern("[%T] [%l] %n: %v");

	g_CoreLogger = mkShared<spdlog::logger>("OWL", begin(logSinks), end(logSinks));
	register_logger(g_CoreLogger);

	g_ClientLogger = mkShared<spdlog::logger>("APP", begin(logSinks), end(logSinks));
	register_logger(g_ClientLogger);
	setVerbosityLevel(iLevel);
	s_frameCounter = 0;
	s_frequency = iFrequency;
}

void Log::setVerbosityLevel(const Level& iLevel) {
	s_verbosity = iLevel;
	if (g_CoreLogger) {
		g_CoreLogger->set_level(fromLevel(s_verbosity));
		g_CoreLogger->flush_on(flushLevel());
	}
	if (g_ClientLogger) {
		g_ClientLogger->set_level(fromLevel(s_verbosity));
		g_ClientLogger->flush_on(flushLevel());
	}
}

void Log::setFlushEveryLine(const bool iEveryLine) {
	g_flushEveryLine.store(iEveryLine);
	setVerbosityLevel(s_verbosity);
}

void Log::invalidate() {
	OWL_SCOPE_UNTRACK
	spdlog::drop_all();
	g_CoreLogger.reset();
	g_ClientLogger.reset();
}

auto Log::initiated() -> bool { return g_CoreLogger != nullptr; }

void Log::newFrame() { ++s_frameCounter; }

void Log::logCore(const Level& iLevel, const std::string_view& iMsg) {
	if (g_CoreLogger == nullptr)
		return;
	g_CoreLogger->log(fromLevel(iLevel), iMsg);
}

void Log::logClient(const Level& iLevel, const std::string_view& iMsg) {
	if (g_ClientLogger == nullptr)
		return;
	g_ClientLogger->log(fromLevel(iLevel), iMsg);
}

auto Log::getLogBuffer() -> debug::LogBuffer& { return g_logBuffer; }

void reportAssertion(const bool iCore, const std::string_view iMessage) {
	if (iCore)
		OWL_CORE_ERROR("Assert: Assertion failed: {}.", iMessage)
	else
		OWL_ERROR("Assert: Assertion failed: {}.", iMessage)
}

}// namespace owl::core
