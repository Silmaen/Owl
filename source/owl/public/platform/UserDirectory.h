/**
 * @file UserDirectory.h
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#pragma once

#include "core/Core.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace owl::platform {

/**
 * @brief
 *  Directory holding the running executable.
 * @return The directory of `/proc/self/exe` (Linux) or of the module file (Windows), the current directory when the
 *  executable cannot be resolved.
 */
[[nodiscard]] OWL_API auto getExecutableDirectory() -> std::filesystem::path;

/**
 * @brief
 *  Choose the directory where an application writes its settings, saves, logs and caches.
 *
 * `<iAppDirectory>/user` when it can be created and written to; otherwise `<iFallbackName>` under the user profile:
 * `%LOCALAPPDATA%` (Windows), `$XDG_DATA_HOME` or `~/.local/share` (Linux), the temporary directory as a last resort.
 * @param[in] iAppDirectory Directory of the application.
 * @param[in] iFallbackName Folder name used in the user profile.
 * @return The chosen directory, created.
 */
[[nodiscard]] OWL_API auto resolveUserDirectory(const std::filesystem::path& iAppDirectory,
												const std::string& iFallbackName) -> std::filesystem::path;

/**
 * @brief
 *  Where the user directory of a program is looked for when nothing forces it.
 */
enum struct UserDirectoryPolicy : uint8_t {
	NextToExecutable,///< `<executable directory>/user`, the platform folder when read-only (games, runners).
	PlatformData,///< The platform user data folder, `<executable directory>/user` for a portable install (Owl Nest).
};

/**
 * @brief
 *  Name of the marker file that makes an install portable: next to the executable, its presence keeps the user
 *  directory in `<executable directory>/user` under the `PlatformData` policy.
 */
inline constexpr auto g_portableMarker = "portable";

/**
 * @brief
 *  Whether an install is portable: its application directory holds the `portable` marker file.
 * @param[in] iAppDirectory Directory of the executable.
 * @return True when the marker is there.
 */
[[nodiscard]] OWL_API auto isPortableInstall(const std::filesystem::path& iAppDirectory) -> bool;

/**
 * @brief
 *  The platform user data folder of a program: `$XDG_DATA_HOME/<name>` (`~/.local/share/<name>`), `%APPDATA%\<name>`.
 * @param[in] iName Folder name.
 * @return The folder, not created; the temporary directory when the platform gives no profile.
 */
[[nodiscard]] OWL_API auto getPlatformDataDirectory(const std::string& iName) -> std::filesystem::path;

/**
 * @brief
 *  Choose the user directory of an installed program under the `PlatformData` policy.
 *
 * `<iAppDirectory>/user` for a portable install, else the platform user data folder when it can be created and
 * written to, else what resolveUserDirectory() gives.
 * @param[in] iAppDirectory Directory of the executable.
 * @param[in] iName Folder name in the user profile.
 * @return The chosen directory, created.
 */
[[nodiscard]] OWL_API auto resolvePlatformUserDirectory(const std::filesystem::path& iAppDirectory,
														const std::string& iName) -> std::filesystem::path;

/**
 * @brief
 *  Choose where getUserDirectory() looks for the user directory; call it before the first use (the entry point does,
 *  for a program built with `OWL_USER_DIRECTORY_PLATFORM`).
 * @param[in] iPolicy The policy; the resolved directory is forgotten.
 */
OWL_API void setUserDirectoryPolicy(UserDirectoryPolicy iPolicy);

/**
 * @brief
 *  Directory where the running application writes its settings, saves, logs and caches.
 *
 * In order: the directory given to setUserDirectory(), the `OWL_USER_DIR` environment variable, then the policy of
 * setUserDirectoryPolicy(): resolveUserDirectory() on the executable directory with the executable name as fallback
 * (by default), or resolvePlatformUserDirectory(); resolved once.
 * @return The user directory of the process, created.
 */
[[nodiscard]] OWL_API auto getUserDirectory() -> std::filesystem::path;

/**
 * @brief
 *  Force the user directory of the process (tests, command line); an empty path restores the resolution.
 * @param[in] iDirectory The directory to use.
 */
OWL_API void setUserDirectory(const std::filesystem::path& iDirectory);

/**
 * @brief
 *  Directory where the running application keeps what it can generate again (font atlases, compiled shaders).
 *
 * The `OWL_CACHE_DIR` environment variable when set (processes that keep their own user directory but share the
 * caches, such as the scenario tests), else `<user directory>/cache`; read at each call.
 * @return The cache directory of the process, not created.
 */
[[nodiscard]] OWL_API auto getCacheDirectory() -> std::filesystem::path;

/**
 * @brief
 *  Directory of a game's settings and saves, inside the user directory.
 * @param[in] iGameName Name of the game; empty gives `OwlGame`.
 * @return `<user directory>/games/<game name>`, not created.
 */
[[nodiscard]] OWL_API auto getGameDirectory(const std::string& iGameName) -> std::filesystem::path;

}// namespace owl::platform
