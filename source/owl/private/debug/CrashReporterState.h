/**
 * @file CrashReporterState.h
 * @author Silmaen
 * @date 17/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

/**
 * @brief
 *  The split of the crash reporter: the portable part (CrashReporter.cpp) prepares fixed buffers outside the crash and
 *  writes the report; each platform part installs the handlers and gives the file primitives and the stack walk. Every
 *  function a crash handler reaches here allocates nothing and takes no lock.
 */
namespace owl::debug::detail {

/// Longest path of a report root, a report folder or a log file, nul included.
constexpr size_t g_maxPath = 1024;
/// Frames written per stack.
constexpr int g_maxFrames = 48;
/// A file handle of the platform part; g_noFile when none.
using FileHandle = intptr_t;
/// No file.
constexpr FileHandle g_noFile = -1;

/**
 * @brief
 *  Write the report of a crash: the folder, the header, the reason, the stack and the copy of the log.
 * @param[in] iReason The reason line.
 * @param[in] iContext The signal or exception context the stack is walked from, null for the calling thread.
 * @return False when no reporter is installed or the folder cannot be written.
 */
auto writeReport(const char* iReason, const void* iContext) -> bool;

/**
 * @brief
 *  Claim the crash of the process: a later fatal event (the abort of a terminate handler) only passes on.
 * @return True for the first claim.
 */
auto claimCrash() -> bool;

/**
 * @brief
 *  Append a text to the report being written and to the log.
 * @param[in] iText Nul-terminated text.
 */
void put(const char* iText);

/**
 * @brief
 *  Append a number to the report being written and to the log.
 * @param[in] iValue The number.
 * @param[in] iBase 10, or 16 (`0x` prefixed).
 */
void putNumber(uint64_t iValue, uint32_t iBase);

/**
 * @brief
 *  Append one frame: its index, the offset in its module, the module and the symbol when known.
 * @param[in] iIndex Index of the frame.
 * @param[in] iAddress Its code address.
 */
void putFrame(int iIndex, uintptr_t iAddress);

/**
 * @brief
 *  Folder of the last report written.
 * @return Nul-terminated path.
 */
auto lastFolder() -> const char*;

/**
 * @brief
 *  Platform part: install the handlers of the fatal events.
 */
void installHandlers();

/**
 * @brief
 *  Platform part: restore the handlers found at the installation.
 */
void uninstallHandlers();

/**
 * @brief
 *  Platform part: describe the system, outside a crash.
 * @return Name, version and architecture.
 */
auto describeSystem() -> std::string;

/**
 * @brief
 *  Platform part: the current time.
 * @return Seconds since the epoch.
 */
auto currentTime() -> int64_t;

/**
 * @brief
 *  Platform part: the current process.
 * @return Its identifier.
 */
auto currentProcess() -> uint64_t;

/**
 * @brief
 *  Platform part: create a folder whose parent exists.
 * @param[in] iPath UTF-8 path.
 * @return True when the folder exists afterwards.
 */
auto makeFolder(const char* iPath) -> bool;

/**
 * @brief
 *  Platform part: open a file to write, created or truncated.
 * @param[in] iPath UTF-8 path.
 * @return The handle, g_noFile on failure.
 */
auto openWrite(const char* iPath) -> FileHandle;

/**
 * @brief
 *  Platform part: open an existing file to append to.
 * @param[in] iPath UTF-8 path.
 * @return The handle, g_noFile on failure.
 */
auto openAppend(const char* iPath) -> FileHandle;

/**
 * @brief
 *  Platform part: open a file to read.
 * @param[in] iPath UTF-8 path.
 * @return The handle, g_noFile on failure.
 */
auto openRead(const char* iPath) -> FileHandle;

/**
 * @brief
 *  Platform part: write bytes to a file.
 * @param[in] iFile The file.
 * @param[in] iData The bytes.
 * @param[in] iSize Their count.
 */
void writeFile(FileHandle iFile, const char* iData, size_t iSize);

/**
 * @brief
 *  Platform part: read bytes from a file.
 * @param[in] iFile The file.
 * @param[out] oData Where the bytes go.
 * @param[in] iSize Room in oData.
 * @return The count read, 0 at the end or on error.
 */
auto readFile(FileHandle iFile, char* oData, size_t iSize) -> size_t;

/**
 * @brief
 *  Platform part: flush and close a file.
 * @param[in] iFile The file.
 */
void closeFile(FileHandle iFile);

/**
 * @brief
 *  Platform part: write the stack through putFrame().
 * @param[in] iContext The signal or exception context, null for the calling thread.
 */
void writeStack(const void* iContext);

/**
 * @brief
 *  Platform part: the module holding an address and the symbol there.
 * @param[in] iAddress A code address.
 * @param[out] oBase The base address of the module.
 * @param[out] oSymbol The exported symbol there, null when none.
 * @return The path of the module, null when unknown.
 */
auto describeAddress(uintptr_t iAddress, uintptr_t& oBase, const char*& oSymbol) -> const char*;

}// namespace owl::debug::detail
