/**
 * @file SharedLibrary.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "SharedLibrary.h"

#if defined(OWL_PLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(OWL_PLATFORM_WEB)
#include <dlfcn.h>
#endif

#include <format>
#include <string>
#include <utility>

namespace owl::app::plugin {

SharedLibrary::SharedLibrary(SharedLibrary&& ioOther) noexcept : mp_handle{std::exchange(ioOther.mp_handle, nullptr)} {}

auto SharedLibrary::operator=(SharedLibrary&& ioOther) noexcept -> SharedLibrary& {
	if (this != &ioOther) {
		close();
		mp_handle = std::exchange(ioOther.mp_handle, nullptr);
	}
	return *this;
}

SharedLibrary::~SharedLibrary() { close(); }

auto SharedLibrary::isSupported() -> bool {
#if defined(OWL_PLATFORM_WEB)
	return false;
#else
	return true;
#endif
}

auto SharedLibrary::open(const std::filesystem::path& iPath, std::string& oError) -> bool {
	close();
#if defined(OWL_PLATFORM_WINDOWS)
	mp_handle = static_cast<void*>(LoadLibraryW(iPath.wstring().c_str()));
	if (mp_handle == nullptr)
		oError = std::format("LoadLibrary error {}", GetLastError());
#elif defined(OWL_PLATFORM_WEB)
	oError = std::format("no run time loading on this platform ({})", iPath.string());
#else
	mp_handle = dlopen(iPath.c_str(), RTLD_NOW | RTLD_LOCAL);
	if (mp_handle == nullptr) {
		const char* message = dlerror();
		oError = message != nullptr ? message : "dlopen failed";
	}
#endif
	return mp_handle != nullptr;
}

void SharedLibrary::close() {
	if (mp_handle == nullptr)
		return;
#if defined(OWL_PLATFORM_WINDOWS)
	FreeLibrary(static_cast<HMODULE>(mp_handle));
#elif !defined(OWL_PLATFORM_WEB)
	dlclose(mp_handle);
#endif
	mp_handle = nullptr;
}

auto SharedLibrary::getSymbol([[maybe_unused]] const char* iName) const -> void* {
	if (mp_handle == nullptr)
		return nullptr;
#if defined(OWL_PLATFORM_WINDOWS)
	// GetProcAddress returns a function pointer type: an exported entry point is a plain address here.
	return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(mp_handle), iName));
#elif defined(OWL_PLATFORM_WEB)
	return nullptr;
#else
	return dlsym(mp_handle, iName);
#endif
}

}// namespace owl::app::plugin
