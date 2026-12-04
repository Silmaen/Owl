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
#include <sys/ucontext.h>
#include <tuple>
#include <unistd.h>
#include <unwind.h>

namespace owl::platform::android {

namespace {

constexpr std::array<int, 6> g_crashSignals{SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGTRAP};
constexpr int g_maxFrames = 40;

int g_logFile = -1;
// The handlers installed before ours (the system's debuggerd one): called after the log, they write the tombstone.
std::array<struct sigaction, g_crashSignals.size()> g_previous{};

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

void putFrame(const int iIndex, const uintptr_t iPc) {
	put("  #");
	putNumber(static_cast<uint64_t>(iIndex), 10);
	put(" ");
	Dl_info info{};
	if (dladdr(reinterpret_cast<void*>(iPc), &info) != 0 && info.dli_fname != nullptr) {
		putNumber(iPc - reinterpret_cast<uintptr_t>(info.dli_fbase), 16);
		put(" ");
		put(info.dli_fname);
		if (info.dli_sname != nullptr) {
			put(" (");
			put(info.dli_sname);
			put(")");
		}
	} else {
		putNumber(iPc, 16);
	}
	put("\n");
}

auto onFrame(_Unwind_Context* iContext, void* iUserData) -> _Unwind_Reason_Code {
	auto* count = static_cast<int*>(iUserData);
	const auto pc = static_cast<uintptr_t>(_Unwind_GetIP(iContext));
	if (*count >= g_maxFrames || pc == 0)
		return _URC_END_OF_STACK;
	putFrame(*count, pc);
	++*count;
	return _URC_NO_REASON;
}

// The stack of the faulting code, read from the signal context: the unwinder stops at the signal frame.
auto putInterruptedStack([[maybe_unused]] void* iContext) -> bool {
#if defined(__aarch64__)
	const auto* context = static_cast<const ucontext_t*>(iContext);
	if (context == nullptr)
		return false;
	const auto& machine = context->uc_mcontext;
	putFrame(0, static_cast<uintptr_t>(machine.pc));
	putFrame(1, static_cast<uintptr_t>(machine.regs[30]));
	// Each frame record is {previous frame pointer, return address}, at an aligned, rising address.
	auto framePointer = static_cast<uintptr_t>(machine.regs[29]);
	constexpr uintptr_t maxStack = uintptr_t{8} << 20u;
	const uintptr_t stackStart = framePointer;
	for (int index = 2; index < g_maxFrames && framePointer != 0; ++index) {
		if (framePointer % 16 != 0 || framePointer - stackStart > maxStack)
			break;
		const auto* record = reinterpret_cast<const uintptr_t*>(framePointer);
		const uintptr_t next = record[0];
		const uintptr_t returnAddress = record[1];
		if (returnAddress == 0)
			break;
		putFrame(index, returnAddress);
		if (next <= framePointer)
			break;
		framePointer = next;
	}
	return true;
#else
	return false;
#endif
}

auto previousOf(const int iSignal) -> const struct sigaction* {
	for (std::size_t i = 0; i < g_crashSignals.size(); ++i)
		if (g_crashSignals[i] == iSignal)
			return &g_previous[i];
	return nullptr;
}

void callPrevious(const int iSignal, siginfo_t* iInfo, void* iContext) {
	const auto* previous = previousOf(iSignal);
	if (previous == nullptr) {
		std::signal(iSignal, SIG_DFL);
		return;
	}
	// Restored first: a fault inside the previous handler, or the re-raise after it, reaches it and not us.
	sigaction(iSignal, previous, nullptr);
	if ((previous->sa_flags & SA_SIGINFO) != 0 && previous->sa_sigaction != nullptr)
		previous->sa_sigaction(iSignal, iInfo, iContext);
	else if (previous->sa_handler != SIG_DFL && previous->sa_handler != SIG_IGN)
		previous->sa_handler(iSignal);
}

void onSignal(const int iSignal, siginfo_t* iInfo, void* iContext) {
	static std::atomic_flag entered = ATOMIC_FLAG_INIT;
	if (entered.test_and_set()) {
		callPrevious(iSignal, iInfo, iContext);
		return;
	}
	put("FATAL: signal ");
	putNumber(static_cast<uint64_t>(iSignal), 10);
	put(" code ");
	putNumber(static_cast<uint64_t>(iInfo->si_code < 0 ? -iInfo->si_code : iInfo->si_code), 10);
	put(" fault address ");
	putNumber(reinterpret_cast<uintptr_t>(iInfo->si_addr), 16);
	put("\n");
	if (!putInterruptedStack(iContext)) {
		int count = 0;
		_Unwind_Backtrace(onFrame, &count);
	}
	if (g_logFile >= 0)
		::fsync(g_logFile);
	callPrevious(iSignal, iInfo, iContext);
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
	for (std::size_t i = 0; i < g_crashSignals.size(); ++i) sigaction(g_crashSignals[i], &action, &g_previous[i]);
}

}// namespace owl::platform::android
