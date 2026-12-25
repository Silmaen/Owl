/**
 * @file SharedLibrary.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <filesystem>
#include <string>

namespace owl::app::plugin {

/**
 * @brief
 *  A shared library opened at run time (`dlopen`, `LoadLibraryW`), closed when the object goes.
 */
class SharedLibrary final {
public:
	SharedLibrary(const SharedLibrary&) = delete;

	auto operator=(const SharedLibrary&) -> SharedLibrary& = delete;

	SharedLibrary() = default;

	/**
	 * @brief
	 *  Take over the library of another object.
	 * @param[in,out] ioOther The other object, left closed.
	 */
	SharedLibrary(SharedLibrary&& ioOther) noexcept;

	/**
	 * @brief
	 *  Close this library and take over the one of another object.
	 * @param[in,out] ioOther The other object, left closed.
	 * @return This object.
	 */
	auto operator=(SharedLibrary&& ioOther) noexcept -> SharedLibrary&;

	~SharedLibrary();

	/**
	 * @brief
	 *  Whether this platform opens libraries at run time (not the Web).
	 * @return True when it does.
	 */
	[[nodiscard]] static auto isSupported() -> bool;

	/**
	 * @brief
	 *  Open a library, its symbols kept local to it.
	 * @param[in] iPath The file.
	 * @param[out] oError Why it did not open.
	 * @return True when it opened.
	 */
	auto open(const std::filesystem::path& iPath, std::string& oError) -> bool;

	/**
	 * @brief
	 *  Close the library (no-op when closed).
	 */
	void close();

	/**
	 * @brief
	 *  Whether a library is open.
	 * @return True when it is.
	 */
	[[nodiscard]] auto isOpen() const -> bool { return mp_handle != nullptr; }

	/**
	 * @brief
	 *  Address of an exported symbol.
	 * @param[in] iName Its name.
	 * @return The address, or null when the library does not export it.
	 */
	[[nodiscard]] auto getSymbol(const char* iName) const -> void*;

private:
	/// The handle of the platform (`void*` of `dlopen`, `HMODULE`).
	void* mp_handle = nullptr;
};

}// namespace owl::app::plugin
