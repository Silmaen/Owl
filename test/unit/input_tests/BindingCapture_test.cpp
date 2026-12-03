/**
 * @file BindingCapture_test.cpp
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <input/BindingCapture.h>

using namespace owl;
using namespace owl::input;

namespace {

auto keyDown(const input::KeyCode iKey) -> input::InputState {
	input::InputState state;
	state.setKey(iKey, true);
	return state;
}

auto connectedPad() -> input::InputState {
	input::InputState state;
	state.gamepads[0].connected = true;
	return state;
}

}// namespace

TEST(BindingCapture, IgnoresWhatIsHeldWhenItStarts) {
	BindingCapture capture;
	auto held = keyDown(input::key::W);
	held.setMouseButton(input::mouse::ButtonLeft, true);
	capture.begin(held, input::ActionKind::Button);
	EXPECT_FALSE(capture.feed(held).has_value());
	auto released = input::InputState{};
	EXPECT_FALSE(capture.feed(released).has_value());
	const auto again = capture.feed(held);
	ASSERT_TRUE(again.has_value()) << "released then pressed again counts";
	EXPECT_EQ(again->source, input::BindingSource::Key);
	EXPECT_EQ(again->code, input::key::W);
	EXPECT_FALSE(capture.isArmed());
	EXPECT_FALSE(capture.feed(held).has_value()) << "one input per capture";
}

TEST(BindingCapture, TakesMouseButtonsAndGamepadButtons) {
	BindingCapture capture;
	capture.begin(connectedPad(), input::ActionKind::Button);
	auto state = connectedPad();
	state.setMouseButton(input::mouse::ButtonRight, true);
	auto mouse = capture.feed(state);
	ASSERT_TRUE(mouse.has_value());
	EXPECT_EQ(mouse->source, input::BindingSource::MouseButton);
	EXPECT_EQ(mouse->code, input::mouse::ButtonRight);

	capture.begin(connectedPad(), input::ActionKind::Button);
	state = connectedPad();
	state.gamepads[0].setButton(input::gamepad::B, true);
	auto pad = capture.feed(state);
	ASSERT_TRUE(pad.has_value());
	EXPECT_EQ(pad->source, input::BindingSource::GamepadButton);
	EXPECT_EQ(pad->code, input::gamepad::B);
	EXPECT_EQ(pad->pad, -1) << "any gamepad";
}

TEST(BindingCapture, TakesAWholeStickForAVectorAndAnAxisOtherwise) {
	auto pushed = connectedPad();
	pushed.gamepads[0].setAxis(input::gamepad::RightY, 0.9f);

	BindingCapture vector;
	vector.begin(connectedPad(), input::ActionKind::Vector);
	const auto stick = vector.feed(pushed);
	ASSERT_TRUE(stick.has_value());
	EXPECT_EQ(stick->source, input::BindingSource::GamepadStick);
	EXPECT_EQ(stick->code, 1);

	BindingCapture axis;
	axis.begin(connectedPad(), input::ActionKind::Axis);
	const auto single = axis.feed(pushed);
	ASSERT_TRUE(single.has_value());
	EXPECT_EQ(single->source, input::BindingSource::GamepadAxis);
	EXPECT_EQ(single->code, input::gamepad::RightY);
}

TEST(BindingCapture, NeedsAFirmPushAndIgnoresADeflectedStickAtStart) {
	BindingCapture capture;
	auto start = connectedPad();
	start.gamepads[0].setAxis(input::gamepad::LeftX, 0.8f);
	capture.begin(start, input::ActionKind::Axis);
	EXPECT_FALSE(capture.feed(start).has_value()) << "deflected at the start";
	auto weak = connectedPad();
	weak.gamepads[0].setAxis(input::gamepad::LeftTrigger, 0.4f);
	EXPECT_FALSE(capture.feed(weak).has_value()) << "below the threshold";
	weak.gamepads[0].setAxis(input::gamepad::LeftTrigger, 0.9f);
	const auto trigger = capture.feed(weak);
	ASSERT_TRUE(trigger.has_value());
	EXPECT_EQ(trigger->code, input::gamepad::LeftTrigger);
}

TEST(BindingCapture, DoesNothingUnlessArmed) {
	BindingCapture capture;
	EXPECT_FALSE(capture.feed(keyDown(input::key::A)).has_value());
	capture.begin(input::InputState{}, input::ActionKind::Button);
	capture.cancel();
	EXPECT_FALSE(capture.feed(keyDown(input::key::A)).has_value());
}
