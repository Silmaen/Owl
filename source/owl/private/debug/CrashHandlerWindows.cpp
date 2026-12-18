/**
 * @file CrashHandlerWindows.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#ifdef OWL_PLATFORM_WINDOWS

#include "CrashReporterState.h"

// clang-format off
#include <windows.h>
#include <process.h>
// clang-format on

#include <array>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <format>
#include <string>
#include <tuple>

namespace owl::debug::detail {

namespace {

LPTOP_LEVEL_EXCEPTION_FILTER g_previousFilter = nullptr;
using SignalHandler = void (*)(int);
SignalHandler g_previousAbort = SIG_DFL;
std::array<wchar_t, g_maxPath> g_widePath{};
std::array<char, g_maxPath> g_moduleName{};

auto widen(const char* iPath) -> const wchar_t* {
	if (MultiByteToWideChar(CP_UTF8, 0, iPath, -1, g_widePath.data(), static_cast<int>(g_widePath.size())) <= 0)
		g_widePath[0] = L'\0';
	return g_widePath.data();
}

auto toText(uint64_t iValue, const uint32_t iBase, std::array<char, 24>& oText) -> const char* {
	size_t pos = oText.size() - 1;
	oText[pos] = '\0';
	do {
		oText[--pos] = "0123456789abcdef"[iValue % iBase];
		iValue /= iBase;
	} while (iValue != 0 && pos > 0);
	return oText.data() + pos;
}

auto onException(EXCEPTION_POINTERS* iInfo) -> LONG {
	if (claimCrash()) {
		std::array<char, 160> reason{};
		size_t at = 0;
		const auto add = [&reason, &at](const char* iText) -> void {
			for (size_t i = 0; iText[i] != '\0' && at + 1 < reason.size(); ++i) reason[at++] = iText[i];
		};
		std::array<char, 24> number{};
		add("exception 0x");
		add(toText(iInfo->ExceptionRecord->ExceptionCode, 16, number));
		add(" at 0x");
		add(toText(reinterpret_cast<uintptr_t>(iInfo->ExceptionRecord->ExceptionAddress), 16, number));
		std::ignore = writeReport(reason.data(), iInfo->ContextRecord);
	}
	if (g_previousFilter != nullptr)
		return g_previousFilter(iInfo);
	return EXCEPTION_CONTINUE_SEARCH;
}

void onAbort(const int iSignal) {
	if (claimCrash())
		std::ignore = writeReport("abort", nullptr);
	std::signal(iSignal, g_previousAbort);
	std::ignore = std::raise(iSignal);
}

}// namespace

void installHandlers() {
	g_previousFilter = SetUnhandledExceptionFilter(onException);
	g_previousAbort = std::signal(SIGABRT, onAbort);
}

void uninstallHandlers() {
	SetUnhandledExceptionFilter(g_previousFilter);
	std::signal(SIGABRT, g_previousAbort == SIG_ERR ? SIG_DFL : g_previousAbort);
}

auto describeSystem() -> std::string {
	using RtlGetVersionFunction = LONG(WINAPI*)(OSVERSIONINFOW*);
	OSVERSIONINFOW version{};
	version.dwOSVersionInfoSize = sizeof(version);
	if (const auto ntdll = GetModuleHandleW(L"ntdll.dll"); ntdll != nullptr)
		if (const auto function = reinterpret_cast<RtlGetVersionFunction>(
					reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
			function != nullptr)
			function(&version);
	SYSTEM_INFO system{};
	GetNativeSystemInfo(&system);
	const char* architecture = system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64" : "x64";
	return std::format("Windows {}.{}.{} {}", version.dwMajorVersion, version.dwMinorVersion, version.dwBuildNumber,
					   architecture);
}

auto currentTime() -> int64_t { return static_cast<int64_t>(std::time(nullptr)); }

auto currentProcess() -> uint64_t { return static_cast<uint64_t>(GetCurrentProcessId()); }

auto makeFolder(const char* iPath) -> bool {
	const auto* path = widen(iPath);
	if (CreateDirectoryW(path, nullptr) != 0)
		return true;
	const DWORD attributes = GetFileAttributesW(path);
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

auto openWrite(const char* iPath) -> FileHandle {
	const HANDLE file = CreateFileW(widen(iPath), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
									FILE_ATTRIBUTE_NORMAL, nullptr);
	return file == INVALID_HANDLE_VALUE ? g_noFile : reinterpret_cast<FileHandle>(file);
}

auto openAppend(const char* iPath) -> FileHandle {
	const HANDLE file = CreateFileW(widen(iPath), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
									OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	return file == INVALID_HANDLE_VALUE ? g_noFile : reinterpret_cast<FileHandle>(file);
}

auto openRead(const char* iPath) -> FileHandle {
	const HANDLE file = CreateFileW(widen(iPath), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
									OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	return file == INVALID_HANDLE_VALUE ? g_noFile : reinterpret_cast<FileHandle>(file);
}

void writeFile(const FileHandle iFile, const char* iData, size_t iSize) {
	while (iSize > 0) {
		DWORD written = 0;
		if (WriteFile(reinterpret_cast<HANDLE>(iFile), iData, static_cast<DWORD>(iSize), &written, nullptr) == 0 ||
			written == 0)
			return;
		iData += written;
		iSize -= written;
	}
}

auto readFile(const FileHandle iFile, char* oData, const size_t iSize) -> size_t {
	DWORD count = 0;
	if (ReadFile(reinterpret_cast<HANDLE>(iFile), oData, static_cast<DWORD>(iSize), &count, nullptr) == 0)
		return 0;
	return count;
}

void closeFile(const FileHandle iFile) {
	FlushFileBuffers(reinterpret_cast<HANDLE>(iFile));
	CloseHandle(reinterpret_cast<HANDLE>(iFile));
}

void writeStack(const void* iContext) {
#if defined(_M_X64) || defined(__x86_64__)
	CONTEXT context{};
	if (iContext != nullptr)
		context = *static_cast<const CONTEXT*>(iContext);
	else
		RtlCaptureContext(&context);
	for (int index = 0; index < g_maxFrames && context.Rip != 0; ++index) {
		putFrame(index, static_cast<uintptr_t>(context.Rip));
		DWORD64 imageBase = 0;
		const auto* function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
		if (function == nullptr) {
			// A leaf function: the return address is on top of the stack.
			context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
			context.Rsp += sizeof(DWORD64);
			continue;
		}
		void* handlerData = nullptr;
		DWORD64 establisherFrame = 0;
		RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, const_cast<PRUNTIME_FUNCTION>(function), &context,
						 &handlerData, &establisherFrame, nullptr);
	}
#else
	static_cast<void>(iContext);
	std::array<void*, g_maxFrames> frames{};
	const auto count = RtlCaptureStackBackTrace(0, static_cast<DWORD>(frames.size()), frames.data(), nullptr);
	for (USHORT index = 0; index < count; ++index) putFrame(index, reinterpret_cast<uintptr_t>(frames[index]));
#endif
}

auto describeAddress(const uintptr_t iAddress, uintptr_t& oBase, const char*& oSymbol) -> const char* {
	HMODULE module = nullptr;
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
						   reinterpret_cast<LPCSTR>(iAddress), &module) == 0 ||
		module == nullptr)
		return nullptr;
	if (GetModuleFileNameA(module, g_moduleName.data(), static_cast<DWORD>(g_moduleName.size())) == 0)
		return nullptr;
	oBase = reinterpret_cast<uintptr_t>(module);
	oSymbol = nullptr;
	return g_moduleName.data();
}

}// namespace owl::debug::detail

#endif
