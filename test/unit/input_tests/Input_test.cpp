/**
 * @file Input_test.cpp
 * @author Silmaen
 * @date 03/01/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <input/Input.h>
#include <window/Window.h>

using namespace owl::input;

TEST(input, Input_uninitialized) {
	Input input;
	EXPECT_FALSE(input.isMouseButtonPressed(0));
	EXPECT_FALSE(input.isKeyPressed(0));
	EXPECT_EQ(input.getMouseX(), 0);
	EXPECT_EQ(input.getMouseY(), 0);
	const auto pos = input.getMousePos();
	EXPECT_EQ(pos.x(), 0);
	EXPECT_EQ(pos.y(), 0);
	// The injection belongs to the input layer: it works without a back-end and is cleared by `resetInjection()`.
	input.injectKey(0);
	EXPECT_TRUE(input.isKeyPressed(0));
	input.injectMouseButton(0);
	EXPECT_TRUE(input.isMouseButtonPressed(0));
	input.injectMousePos({5.f, 6.f});
	EXPECT_EQ(input.getMouseY(), 6.f);
	input.resetInjection();
	EXPECT_FALSE(input.isKeyPressed(0));
	EXPECT_FALSE(input.isMouseButtonPressed(0));
	EXPECT_EQ(input.getMouseX(), 0);
}

TEST(input, Input_injectedWheelLastsOneFrame) {
	Input input;
	input.injectWheel({0.f, -2.f});
	EXPECT_FLOAT_EQ(input.readState().wheel.x(), 0.f);
	EXPECT_FLOAT_EQ(input.readState().wheel.y(), -2.f);
	input.beginFrame();
	EXPECT_FLOAT_EQ(input.readState().wheel.y(), 0.f);
}

TEST(input, Input_twoInstances) {
	Input other(owl::window::Type::Glfw);
	other.injectKey(3);
	Input input(owl::window::Type::Null);
	EXPECT_FALSE(input.isKeyPressed(3)) << "an input owns its own injection";
	input.injectKey(3);
	EXPECT_TRUE(input.isKeyPressed(3));
	input.injectKey(3);
	EXPECT_FALSE(input.isKeyPressed(3));
}
