/**
 * @file Core.h
 * @author Silmaen
 * @date 04/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 * @hideincludedbygraph
 */

#pragma once

#if defined(OWL_PLATFORM_WINDOWS)
#ifndef _WIN64
#error 32-bit windows platform is not supported
#endif
#ifdef OWL_BUILD_SHARED
#ifdef OWL_BUILD_DLL
#define OWL_API __declspec(dllexport)
#else
#define OWL_API __declspec(dllimport)
#endif
#else
#define OWL_API
#endif
#elif defined(OWL_PLATFORM_LINUX) || defined(OWL_PLATFORM_ANDROID)
// libOwlEngine.so is built with hidden visibility: only what OWL_API marks is exported.
#define OWL_API __attribute__((visibility("default")))
#elif defined(OWL_PLATFORM_WEB)
// WebAssembly links the engine statically into the runner: nothing to export.
#define OWL_API
#else
#define OWL_API
#if defined(__APPLE__) || defined(__MACH__)
#include <TargetConditionals.h>
#if TARGET_IPHONE_SIMULATOR == 1
#error "IOS simulator is not supported!"
#elif TARGET_OS_IPHONE == 1
#error "IOS is not supported!"
#elif TARGET_OS_MAC == 1
#error "MacOS is not supported!"
#else
#error "Unknown Apple platform!"
#endif
#else
#error "Unknown compile platform so: not supported!"
#endif
#endif

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

/**
 * @defgroup experimental Experimental API
 *  Outside the compatibility promise of the 1.x versions: it may change in a minor version, as @ref page-api-stability
 *  says.
 */

/**
 * @brief
 *  Base Namespace for the project.
 */
namespace owl {
/**
 * @brief
 *  Gets the version as code with first 2 bytes major, then minor, then patch, then 00.
 * @return version code.
 */
OWL_API auto getVersionCode() -> uint32_t;

/**
 * @brief
 *  Gets the major version number.
 * @return Major version code.
 */
OWL_API auto getVersionMajor() -> uint8_t;

/**
 * @brief
 *  Gets the minor version number.
 * @return Minor version code.
 */
OWL_API auto getVersionMinor() -> uint8_t;

/**
 * @brief
 *  Gets the patch version number.
 * @return Patch version code.
 */
OWL_API auto getVersionPatch() -> uint8_t;

/**
 * @brief
 *  Gets the engine version as a string x.y.z.
 * @return The current engine version.
 */
OWL_API auto getVersionString() -> std::string;

/**
 * @brief
 *  Gets the abbreviated commit the engine was configured from.
 * @return The short commit hash, or `unknown` when it could not be read at configure time.
 */
OWL_API auto getVersionCommit() -> std::string;

/**
 * @brief
 *  Gets the engine version followed by its commit, as the packages name it.
 * @return `x.y.z-<commit>`, or `x.y.z` when the commit is unknown.
 */
OWL_API auto getVersionFullString() -> std::string;

/// Wrap to unique pointer.
template<typename T, typename D = std::default_delete<T>>
using uniq = std::unique_ptr<T, D>;

/**
 * @brief
 *  Wrap to unique pointer creator.
 * @tparam T Type of data.
 * @tparam Args Args type to pass to the constructor.
 * @param[in] iArgs Args to pass to the constructor.
 * @return Unique pointer.
 */
template<typename T, typename... Args>
constexpr auto mkUniq(Args&&... iArgs) -> uniq<T> {
	return std::make_unique<T>(std::forward<Args>(iArgs)...);
}

/// Wrap to shared pointer.
template<typename T>
using shared = std::shared_ptr<T>;
/**
 * @brief
 *  Wrap to shared pointer creator.
 * @tparam T Type of data.
 * @tparam Args Args type to pass to the constructor.
 * @param[in] iArgs Args to pass to the constructor.
 * @return Shared pointer.
 */
template<typename T, typename... Args>
constexpr auto mkShared(Args&&... iArgs) -> shared<T> {// NOLINT(misc-no-recursion)
	return std::make_shared<T>(std::forward<Args>(iArgs)...);
}

/// Wrap to weak pointer.
template<typename T>
using weak = std::weak_ptr<T>;

}// namespace owl

#include "Assert.h"
