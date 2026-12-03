/**
 * @file AndroidApp.h
 * @author Silmaen
 * @date 18/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"

#include <filesystem>

#ifdef OWL_PLATFORM_ANDROID
struct android_app;

/**
 * @brief
 *  Entry point of the native activity, called by the native app glue (defined by `app/EntryPoint.h`).
 * @param[in,out] ioApp The activity.
 */
extern "C" void android_main(android_app* ioApp);

/**
 * @brief
 *  Android native activity of the running application.
 *
 * The entry point (`app/EntryPoint.h`) registers the activity before the application starts; the window, the input
 * and the asset extraction read it.
 */
namespace owl::platform::android {

/**
 * @brief
 *  Register the native activity of the running application.
 * @param[in] ioApp The activity given to `android_main` by the native app glue.
 */
OWL_API void setApp(android_app* ioApp);

/**
 * @brief
 *  Native activity of the running application.
 * @return The activity registered by setApp(), nullptr before.
 */
[[nodiscard]] OWL_API auto getApp() -> android_app*;

/**
 * @brief
 *  Copy the files packed in the APK `assets/` folder to the internal storage of the application.
 *
 * The APK lists its files in `assets/owl_assets.txt`, one relative path per line after a first line identifying the
 * build; the copy is skipped when the internal storage already holds the list of the same build.
 * @return The internal storage directory, the working directory of the game; empty when no activity is registered.
 */
[[nodiscard]] OWL_API auto extractAssets() -> std::filesystem::path;

/**
 * @brief
 *  Close the activity once the application ended by itself, and wait until the system destroys it.
 */
OWL_API void finishActivity();

/**
 * @brief
 *  Internal storage directory of the application (`internalDataPath` of the activity).
 * @return The directory, empty when no activity is registered.
 */
[[nodiscard]] OWL_API auto getDataDirectory() -> std::filesystem::path;

/**
 * @brief
 *  Copy a log file to the `Download/Owl` folder of the shared storage, once a second while it grows, so that it can be
 *  read from the Files application or a computer without adb (MediaStore, no permission needed).
 *
 * The log of the run is copied as `Owl_<date>_<time>.log`; the file of the previous run, when there is one and when
 * it is not empty, as `OwlPrevious_<date>_<time>.log` (the time of its last line). Nothing is copied by a build that
 * the system refuses to give a MediaStore entry.
 * @param[in] iLive The log file of this run, already created by the logger.
 * @param[in] iPrevious The log file of the previous run (may not exist).
 */
OWL_API void startSharedLogExport(const std::filesystem::path& iLive, const std::filesystem::path& iPrevious);

/**
 * @brief
 *  Write the signal and the call stack of a native crash (SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGTRAP) at the
 *  end of a log file, then let the system handle the crash as usual.
 *
 * The stack lists `<offset> <library> (<symbol>)`; the libraries of an APK are stripped, so the offset is resolved
 * against the unstripped library of the build tree (`llvm-addr2line`).
 * @param[in] iFile The log file, already created by the logger.
 */
OWL_API void installCrashLog(const std::filesystem::path& iFile);

}// namespace owl::platform::android
#endif
