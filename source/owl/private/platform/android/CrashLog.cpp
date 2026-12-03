/**
 * @file CrashLog.cpp
 * @author Silmaen
 * @date 02/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "platform/AndroidApp.h"

#include <array>
#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <tuple>
#include <unistd.h>
#include <unwind.h>

namespace owl::platform::android {

namespace {

constexpr std::array<int, 6> g_crashSignals{SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGTRAP};
constexpr int g_maxFrames = 40;

int g_logFile = -1;

// The handler runs in a signal: only write(2) and plain arithmetic, no allocation, no formatting library.
void put(const char* iText) {
	if (g_logFile >= 0 && iText != nullptr)
		std::ignore = ::write(g_logFile, iText, std::strlen(iText));
}

void putNumber(const uint64_t iValue, const uint32_t iBase) {
	std::array<char, 24> digits{};
	std::size_t count = 0;
	uint64_t rest = iValue;
	do {
		digits[count++] = "0123456789abcdef"[rest % iBase];
		rest /= iBase;
	} while (rest != 0 && count < digits.size());
	std::array<char, 28> text{};
	std::size_t length = 0;
	if (iBase == 16) {
		text[length++] = '0';
		text[length++] = 'x';
	}
	while (count > 0) text[length++] = digits[--count];
	if (g_logFile >= 0)
		std::ignore = ::write(g_logFile, text.data(), length);
}

auto onFrame(_Unwind_Context* iContext, void* iUserData) -> _Unwind_Reason_Code {
	auto* count = static_cast<int*>(iUserData);
	const auto counter = *count;
	const auto pc = static_cast<uintptr_t>(_Unwind_GetIP(iContext));
	if (counter >= g_maxFrames || pc == 0)
		return _URC_END_OF_STACK;
	put("  #");
	putNumber(static_cast<uint64_t>(counter), 10);
	put(" ");
	Dl_info info{};
	if (dladdr(reinterpret_cast<void*>(pc), &info) != 0 && info.dli_fname != nullptr) {
		putNumber(pc - reinterpret_cast<uintptr_t>(info.dli_fbase), 16);
		put(" ");
		put(info.dli_fname);
		if (info.dli_sname != nullptr) {
			put(" (");
			put(info.dli_sname);
			put(")");
		}
	} else {
		putNumber(pc, 16);
	}
	put("\n");
	*count = counter + 1;
	return _URC_NO_REASON;
}

void onSignal(const int iSignal, siginfo_t* iInfo, [[maybe_unused]] void* iContext) {
	// Default action first: returning lets the system end the process, and a second fault ends it at once.
	static std::atomic_flag entered = ATOMIC_FLAG_INIT;
	std::signal(iSignal, SIG_DFL);
	if (entered.test_and_set())
		::_exit(128 + iSignal);
	put("FATAL: signal ");
	putNumber(static_cast<uint64_t>(iSignal), 10);
	put(" code ");
	putNumber(static_cast<uint64_t>(iInfo->si_code < 0 ? -iInfo->si_code : iInfo->si_code), 10);
	put(" fault address ");
	putNumber(reinterpret_cast<uintptr_t>(iInfo->si_addr), 16);
	put("\n");
	int count = 0;
	_Unwind_Backtrace(onFrame, &count);
	if (g_logFile >= 0)
		::fsync(g_logFile);
}

}// namespace

void installCrashLog(const std::filesystem::path& iFile) {
	g_logFile = ::open(iFile.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC);
	if (g_logFile < 0)
		return;
	struct sigaction action{};
	action.sa_sigaction = onSignal;
	action.sa_flags = static_cast<int>(SA_SIGINFO);
	sigemptyset(&action.sa_mask);
	for (const int signal: g_crashSignals) sigaction(signal, &action, nullptr);
}

}// namespace owl::platform::android
