/**
 * @file Input.cpp
 * @author Silmaen
 * @date 18/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "input/android/Input.h"

#include "core/Log.h"
#include "platform/AndroidApp.h"

#include <android/keycodes.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <array>

namespace owl::input::android {

auto toKeyCode(const int32_t iAndroidKey) -> std::optional<KeyCode> {
	if (iAndroidKey >= AKEYCODE_A && iAndroidKey <= AKEYCODE_Z)
		return static_cast<KeyCode>(key::A + (iAndroidKey - AKEYCODE_A));
	if (iAndroidKey >= AKEYCODE_0 && iAndroidKey <= AKEYCODE_9)
		return static_cast<KeyCode>(key::D0 + (iAndroidKey - AKEYCODE_0));
	switch (iAndroidKey) {
		case AKEYCODE_SPACE:
			return key::Space;
		case AKEYCODE_ENTER:
			return key::Enter;
		case AKEYCODE_TAB:
			return key::Tab;
		case AKEYCODE_DEL:
			return key::Backspace;
		// The system Back button leaves menus and pauses, as Escape does on the desktop.
		case AKEYCODE_BACK:
		case AKEYCODE_ESCAPE:
			return key::Escape;
		case AKEYCODE_DPAD_UP:
			return key::Up;
		case AKEYCODE_DPAD_DOWN:
			return key::Down;
		case AKEYCODE_DPAD_LEFT:
			return key::Left;
		case AKEYCODE_DPAD_RIGHT:
			return key::Right;
		case AKEYCODE_SHIFT_LEFT:
			return key::LeftShift;
		case AKEYCODE_CTRL_LEFT:
			return key::LeftControl;
		case AKEYCODE_MENU:
			return key::Menu;
		default:
			return std::nullopt;
	}
}

namespace {

// android.view.HapticFeedbackConstants: LONG_PRESS and KEYBOARD_TAP.
constexpr jint g_hapticStrong = 0;
constexpr jint g_hapticWeak = 3;

auto performHaptic(android_app* iApp, const jint iConstant) -> bool {
	if (iApp == nullptr || iApp->activity == nullptr)
		return false;
	JavaVM* vm = iApp->activity->vm;
	JNIEnv* env = nullptr;
	bool attached = false;
	if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
		if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
			return false;
		attached = true;
	}
	bool performed = false;
	const jobject activity = iApp->activity->clazz;
	const jclass activityClass = env->GetObjectClass(activity);
	const jmethodID getWindow = env->GetMethodID(activityClass, "getWindow", "()Landroid/view/Window;");
	const jobject window = getWindow != nullptr ? env->CallObjectMethod(activity, getWindow) : nullptr;
	const jclass windowClass = window != nullptr ? env->GetObjectClass(window) : nullptr;
	const jmethodID getDecorView =
			windowClass != nullptr ? env->GetMethodID(windowClass, "getDecorView", "()Landroid/view/View;") : nullptr;
	const jobject view = getDecorView != nullptr ? env->CallObjectMethod(window, getDecorView) : nullptr;
	const jclass viewClass = view != nullptr ? env->GetObjectClass(view) : nullptr;
	const jmethodID perform =
			viewClass != nullptr ? env->GetMethodID(viewClass, "performHapticFeedback", "(I)Z") : nullptr;
	if (perform != nullptr)
		performed = env->CallBooleanMethod(view, perform, iConstant) == JNI_TRUE;
	if (env->ExceptionCheck() == JNI_TRUE) {
		env->ExceptionClear();
		performed = false;
	}
	const std::array<jobject, 5> locals{viewClass, view, windowClass, window, activityClass};
	for (const jobject local: locals)
		if (local != nullptr)
			env->DeleteLocalRef(local);
	if (attached)
		vm->DetachCurrentThread();
	return performed;
}

}// namespace

auto Input::deviceState() -> InputState& {
	static InputState sState;
	return sState;
}

auto Input::isKeyPressed_impl(const KeyCode iKeyCode) -> bool { return deviceState().isKeyPressed(iKeyCode); }

auto Input::isMouseButtonPressed_impl(const MouseCode iMouseCode) -> bool {
	return deviceState().isMouseButtonPressed(iMouseCode);
}

auto Input::getMousePos_impl() -> math::vec2 { return deviceState().cursor; }

void Input::readDevices_impl(InputState& oState) {
	const auto& state = deviceState();
	oState.keys = state.keys;
	oState.mouseButtons = state.mouseButtons;
	oState.cursor = state.cursor;
	oState.touches = state.touches;
	oState.touchPointer = state.touchPointer;
}

auto Input::getGamepadState_impl([[maybe_unused]] const std::size_t iPad) -> GamepadState { return {}; }

auto Input::getGamepadName_impl([[maybe_unused]] const std::size_t iPad) -> std::string { return {}; }

auto Input::rumble_impl(const RumbleRequest& iRequest) -> bool {
	if (iRequest.strong <= 0.f && iRequest.weak <= 0.f)
		return false;
	const bool performed = performHaptic(platform::android::getApp(),
										 iRequest.strong >= iRequest.weak ? g_hapticStrong : g_hapticWeak);
	if (!performed)
		OWL_CORE_WARN_ONCE("Android: The haptic feedback was refused by the system.")
	return performed;
}

auto Input::addGamepadMappings_impl([[maybe_unused]] const std::string_view iMappings) -> bool { return true; }

}// namespace owl::input::android
