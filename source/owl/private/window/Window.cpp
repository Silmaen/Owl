/**
 * @file Window.cpp
 * @author Silmaen
 * @date 04/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "core/Log.h"
#include "null/Window.h"
#include "renderer/gpu/RenderDevice.h"
#include "window/Window.h"
#if OWL_WITH_DESKTOP
#include "glfw/Window.h"
#endif
#ifdef OWL_PLATFORM_ANDROID
#include "android/Window.h"
#endif

#include <cctype>

namespace owl::window {

namespace {
[[nodiscard]] auto toLower(const std::string_view iText) -> std::string {
	std::string result;
	result.reserve(iText.size());
	for (const char chr: iText) result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(chr))));
	return result;
}
}// namespace

auto parsePlatform(const std::string_view iName) -> std::optional<Platform> {
	const auto name = toLower(iName);
	if (name == "auto" || name == "any")
		return Platform::Auto;
	if (name == "wayland")
		return Platform::Wayland;
	if (name == "x11" || name == "xwayland")
		return Platform::X11;
	if (name == "win32" || name == "windows")
		return Platform::Win32;
	if (name == "android")
		return Platform::Android;
	if (name == "browser")
		return Platform::Browser;
	if (name == "none" || name == "null")
		return Platform::None;
	return std::nullopt;
}

auto platformName(const Platform iPlatform) -> std::string_view {
	switch (iPlatform) {
		case Platform::Auto:
			return "auto";
		case Platform::Wayland:
			return "wayland";
		case Platform::X11:
			return "x11";
		case Platform::Win32:
			return "win32";
		case Platform::Android:
			return "android";
		case Platform::Browser:
			return "browser";
		case Platform::None:
			return "none";
	}
	return "auto";
}

auto resolvePlatform(const Platform iConfigured, const std::optional<std::string_view>& iEnvValue) -> Platform {
	if (!iEnvValue.has_value() || iEnvValue->empty())
		return iConfigured;
	if (const auto parsed = parsePlatform(*iEnvValue); parsed.has_value())
		return *parsed;
	OWL_CORE_WARN("Window: Ignoring unknown {} value '{}' (expected auto, wayland or x11).", g_PlatformEnvVar,
				  *iEnvValue)
	return iConfigured;
}

auto makeAppId(const std::string_view iName) -> std::string {
	std::string result;
	result.reserve(iName.size());
	for (const char chr: iName) {
		const auto uChr = static_cast<unsigned char>(chr);
		if (std::isalnum(uChr) != 0)
			result.push_back(static_cast<char>(std::tolower(uChr)));
		else if (chr == '.' || chr == '-' || chr == '_')
			result.push_back(chr);
		else if (chr == ' ' && !result.empty() && result.back() != '-')
			result.push_back('-');
	}
	while (!result.empty() && (result.back() == '-' || result.back() == '.')) result.pop_back();
	if (result.empty())
		return "owl-engine";
	return result;
}

auto Window::create(const Properties& iProps) -> uniq<Window> {
	switch (iProps.winType) {
		case Type::Glfw:
#if OWL_WITH_DESKTOP
			return mkUniq<glfw::Window>(iProps);
#else
			// GLFW not built (OWL_MODULE_RENDER=OFF): the engine runs headless.
			OWL_CORE_INFO("Window: GLFW not built in (OWL_MODULE_RENDER=OFF), using the Null window.")
			return mkUniq<null::Window>(iProps);
#endif
		case Type::Android:
#ifdef OWL_PLATFORM_ANDROID
			return mkUniq<android::Window>(iProps);
#else
			OWL_CORE_ERROR("Window: The Android window exists on Android only.")
			return nullptr;
#endif
		case Type::Null:
			return mkUniq<null::Window>(iProps);
	}
	return nullptr;
}

Window::~Window() = default;

auto Window::getRenderApi() const -> renderer::gpu::RenderAPI::Type {
	return mp_device != nullptr ? mp_device->getApi() : renderer::gpu::RenderAPI::Type::Null;
}

}// namespace owl::window
