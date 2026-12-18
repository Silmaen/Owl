/**
 * @file CrashHandlerPosix.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#if !defined(OWL_PLATFORM_WINDOWS) && !defined(OWL_PLATFORM_WEB)

#include "CrashReporterState.h"
#include "core/Macros.h"

#include <array>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <dlfcn.h>
#include <fcntl.h>
#include <format>
#include <string>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <sys/utsname.h>
#include <tuple>
#include <unistd.h>
#include <unwind.h>

// glibc spells the members of struct sigaction as macros.
OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wdisabled-macro-expansion")

namespace owl::debug::detail {

namespace {

constexpr std::array<int, 6> g_crashSignals{SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGTRAP};
// The handlers installed before ours (a sanitizer's, Android's debuggerd): called after the report.
std::array<struct sigaction, g_crashSignals.size()> g_previous{};
// A stack of its own: a stack overflow leaves none to the handler.
std::array<char, 65536> g_alternateStack{};

auto signalName(const int iSignal) -> const char* {
	switch (iSignal) {
		case SIGSEGV:
			return "SIGSEGV";
		case SIGABRT:
			return "SIGABRT";
		case SIGBUS:
			return "SIGBUS";
		case SIGFPE:
			return "SIGFPE";
		case SIGILL:
			return "SIGILL";
		case SIGTRAP:
			return "SIGTRAP";
		default:
			return "signal";
	}
}

struct Walk {
	int count = 0;
	int skipped = 0;
};

auto onFrame(_Unwind_Context* iContext, void* iUserData) -> _Unwind_Reason_Code {
	auto* walk = static_cast<Walk*>(iUserData);
	const auto pc = static_cast<uintptr_t>(_Unwind_GetIP(iContext));
	if (walk->count >= g_maxFrames || pc == 0)
		return _URC_END_OF_STACK;
	// The first frames are the reporter's own.
	if (walk->skipped < 2) {
		++walk->skipped;
		return _URC_NO_REASON;
	}
	putFrame(walk->count++, pc);
	return _URC_NO_REASON;
}

auto interruptedPc(const void* iContext) -> uintptr_t {
	const auto* context = static_cast<const ucontext_t*>(iContext);
#if defined(__x86_64__)
	return static_cast<uintptr_t>(context->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
	return static_cast<uintptr_t>(context->uc_mcontext.pc);
#else
	static_cast<void>(context);
	return 0;
#endif
}

// arm64: the unwinder of the NDK stops at the signal frame, the frame records of the interrupted code are read.
auto walkFramePointers([[maybe_unused]] const void* iContext) -> bool {
#if defined(__aarch64__) && defined(OWL_PLATFORM_ANDROID)
	const auto& machine = static_cast<const ucontext_t*>(iContext)->uc_mcontext;
	putFrame(1, static_cast<uintptr_t>(machine.regs[30]));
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
	for (size_t i = 0; i < g_crashSignals.size(); ++i)
		if (g_crashSignals[i] == iSignal)
			return &g_previous[i];
	return nullptr;
}

void passOn(const int iSignal, siginfo_t* iInfo, void* iContext) {
	const auto* previous = previousOf(iSignal);
	if (previous == nullptr) {
		std::signal(iSignal, SIG_DFL);
		std::ignore = ::raise(iSignal);
		return;
	}
	// Restored first: a fault inside the previous handler, or the signal raised again, reaches it and not us.
	sigaction(iSignal, previous, nullptr);
	if ((previous->sa_flags & SA_SIGINFO) != 0 && previous->sa_sigaction != nullptr)
		previous->sa_sigaction(iSignal, iInfo, iContext);
	else if (previous->sa_handler != SIG_DFL && previous->sa_handler != SIG_IGN)
		previous->sa_handler(iSignal);
	else
		std::ignore = ::raise(iSignal);
}

void onSignal(const int iSignal, siginfo_t* iInfo, void* iContext) {
	if (claimCrash()) {
		std::array<char, 160> reason{};
		size_t at = 0;
		const auto add = [&reason, &at](const char* iText) -> void {
			for (size_t i = 0; iText[i] != '\0' && at + 1 < reason.size(); ++i) reason[at++] = iText[i];
		};
		std::array<char, 24> number{};
		const auto toText = [&number](uint64_t iValue, const uint32_t iBase) -> const char* {
			size_t pos = number.size() - 1;
			number[pos] = '\0';
			do {
				number[--pos] = "0123456789abcdef"[iValue % iBase];
				iValue /= iBase;
			} while (iValue != 0 && pos > 0);
			return number.data() + pos;
		};
		add("signal ");
		add(toText(static_cast<uint64_t>(iSignal), 10));
		add(" (");
		add(signalName(iSignal));
		add(") at 0x");
		add(toText(reinterpret_cast<uintptr_t>(iInfo->si_addr), 16));
		std::ignore = writeReport(reason.data(), iContext);
	}
	passOn(iSignal, iInfo, iContext);
}

}// namespace

void installHandlers() {
	stack_t alternate{};
	alternate.ss_sp = g_alternateStack.data();
	alternate.ss_size = g_alternateStack.size();
	sigaltstack(&alternate, nullptr);
	// The unwinder loads its tables at its first call: done here, not in a crash.
	Walk warm{.count = g_maxFrames};
	_Unwind_Backtrace(onFrame, &warm);
	struct sigaction action{};
	action.sa_sigaction = onSignal;
	action.sa_flags = static_cast<int>(SA_SIGINFO | SA_ONSTACK);
	sigemptyset(&action.sa_mask);
	for (size_t i = 0; i < g_crashSignals.size(); ++i) sigaction(g_crashSignals[i], &action, &g_previous[i]);
}

void uninstallHandlers() {
	for (size_t i = 0; i < g_crashSignals.size(); ++i) sigaction(g_crashSignals[i], &g_previous[i], nullptr);
}

auto describeSystem() -> std::string {
	utsname name{};
	if (uname(&name) != 0)
		return "unknown";
	return std::format("{} {} {}", name.sysname, name.release, name.machine);
}

auto currentTime() -> int64_t { return static_cast<int64_t>(::time(nullptr)); }

auto currentProcess() -> uint64_t { return static_cast<uint64_t>(::getpid()); }

auto makeFolder(const char* iPath) -> bool {
	struct stat info{};
	return ::mkdir(iPath, 0755) == 0 || (::stat(iPath, &info) == 0 && S_ISDIR(info.st_mode));
}

auto openWrite(const char* iPath) -> FileHandle {
	return ::open(iPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
}

auto openAppend(const char* iPath) -> FileHandle { return ::open(iPath, O_WRONLY | O_APPEND | O_CLOEXEC); }

auto openRead(const char* iPath) -> FileHandle { return ::open(iPath, O_RDONLY | O_CLOEXEC); }

void writeFile(const FileHandle iFile, const char* iData, size_t iSize) {
	while (iSize > 0) {
		const auto written = ::write(static_cast<int>(iFile), iData, iSize);
		if (written <= 0)
			return;
		iData += written;
		iSize -= static_cast<size_t>(written);
	}
}

auto readFile(const FileHandle iFile, char* oData, const size_t iSize) -> size_t {
	const auto count = ::read(static_cast<int>(iFile), oData, iSize);
	return count > 0 ? static_cast<size_t>(count) : 0;
}

void closeFile(const FileHandle iFile) {
	::fsync(static_cast<int>(iFile));
	::close(static_cast<int>(iFile));
}

void writeStack(const void* iContext) {
	if (iContext != nullptr) {
		putFrame(0, interruptedPc(iContext));
		if (walkFramePointers(iContext))
			return;
	}
	Walk walk{.count = iContext != nullptr ? 1 : 0};
	_Unwind_Backtrace(onFrame, &walk);
}

auto describeAddress(const uintptr_t iAddress, uintptr_t& oBase, const char*& oSymbol) -> const char* {
	Dl_info info{};
	// NOLINTNEXTLINE(performance-no-int-to-ptr): the unwinder gives a code address as an integer, dladdr a pointer.
	if (dladdr(reinterpret_cast<void*>(iAddress), &info) == 0 || info.dli_fname == nullptr)
		return nullptr;
	oBase = reinterpret_cast<uintptr_t>(info.dli_fbase);
	oSymbol = info.dli_sname;
	return info.dli_fname;
}

}// namespace owl::debug::detail
OWL_DIAG_POP

#endif
