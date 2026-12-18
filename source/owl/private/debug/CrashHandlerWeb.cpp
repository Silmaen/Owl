/**
 * @file CrashHandlerWeb.cpp
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#ifdef OWL_PLATFORM_WEB

#include "CrashReporterState.h"

#include <cstddef>
#include <cstdint>
#include <string>

// The browser shows a WebAssembly trap in its console: no handler, no file.
namespace owl::debug::detail {

void installHandlers() {}

void uninstallHandlers() {}

auto describeSystem() -> std::string { return "WebAssembly"; }

auto currentTime() -> int64_t { return 0; }

auto currentProcess() -> uint64_t { return 0; }

auto makeFolder(const char* /*iPath*/) -> bool { return false; }

auto openWrite(const char* /*iPath*/) -> FileHandle { return g_noFile; }

auto openAppend(const char* /*iPath*/) -> FileHandle { return g_noFile; }

auto openRead(const char* /*iPath*/) -> FileHandle { return g_noFile; }

void writeFile(const FileHandle /*iFile*/, const char* /*iData*/, const size_t /*iSize*/) {}

auto readFile(const FileHandle /*iFile*/, char* /*oData*/, const size_t /*iSize*/) -> size_t { return 0; }

void closeFile(const FileHandle /*iFile*/) {}

void writeStack(const void* /*iContext*/) {}

auto describeAddress(const uintptr_t /*iAddress*/, uintptr_t& /*oBase*/, const char*& /*oSymbol*/) -> const char* {
	return nullptr;
}

}// namespace owl::debug::detail

#endif
