/**
 * @file Joystick_test.cpp
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <input/ActionFrame.h>
#include <input/ActionMap.h>
#include <input/BindingCapture.h>
#include <input/Input.h>
#include <input/InputFrame.h>
#include <input/Joystick.h>
#include <window/Window.h>

#include <cstddef>
#include <string>

using namespace owl;
using namespace owl::input;

namespace {

auto throttleState(const float iAxis, const std::size_t iSlot = 0) -> InputState {
	InputState state;
	state.joysticks[iSlot].connected = true;
	state.joysticks[iSlot].setAxis(12, iAxis);
	return state;
}

}// namespace

TEST(Joystick, StateIgnoresIndexesOutOfRange) {
	JoystickState joystick;
	joystick.setAxis(g_JoystickAxisCount, 1.f);
	joystick.setButton(g_JoystickButtonCount, true);
	joystick.setAxis(15, 0.5f);
	joystick.setButton(31, true);
	EXPECT_FLOAT_EQ(joystick.getAxis(15), 0.5f);
	EXPECT_FLOAT_EQ(joystick.getAxis(g_JoystickAxisCount), 0.f);
	EXPECT_TRUE(joystick.isButtonPressed(31));
	EXPECT_FALSE(joystick.isButtonPressed(g_JoystickButtonCount));
	EXPECT_EQ(joystick.buttons.count(), 1u);
	const InputState state;
	EXPECT_FALSE(state.getJoystick(g_JoystickCount).connected);
}

TEST(Joystick, FrameGivesEdgesAndAxes) {
	InputFrame frame;
	InputState down = throttleState(0.75f, 2);
	down.joysticks[2].setButton(5, true);
	frame.advance(down);
	EXPECT_TRUE(frame.isJoystickButtonPressed(2, 5));
	EXPECT_TRUE(frame.isJoystickButtonJustPressed(2, 5));
	EXPECT_FLOAT_EQ(frame.getJoystickAxis(2, 12), 0.75f);
	frame.advance(down);
	EXPECT_FALSE(frame.isJoystickButtonJustPressed(2, 5));
	frame.advance({});
	EXPECT_TRUE(frame.isJoystickButtonJustReleased(2, 5));
	EXPECT_FLOAT_EQ(frame.getJoystickAxis(2, 12), 0.f);
	EXPECT_FALSE(frame.isJoystickButtonPressed(g_JoystickCount, 0));
	EXPECT_FALSE(frame.isJoystickButtonJustPressed(g_JoystickCount, 0));
	EXPECT_FALSE(frame.isJoystickButtonJustReleased(g_JoystickCount, 0));
	EXPECT_FLOAT_EQ(frame.getJoystickAxis(g_JoystickCount, 0), 0.f);
}

TEST(Joystick, SamplerKeepsAShortButtonPress) {
	InputSampler sampler;
	sampler.reset({});
	InputState down;
	down.joysticks[0].connected = true;
	down.joysticks[0].setButton(3, true);
	sampler.observe(down);
	InputState up;
	up.joysticks[0].connected = true;
	sampler.observe(up);
	EXPECT_TRUE(sampler.take().joysticks[0].isButtonPressed(3));
	sampler.observe(up);
	EXPECT_FALSE(sampler.take().joysticks[0].isButtonPressed(3));
}

TEST(Joystick, InjectionReplacesTheSlot) {
	Input::init(window::Type::Null);
	JoystickState injected;
	injected.connected = true;
	injected.setAxis(7, -1.f);
	Input::injectJoystick(1, injected);
	Input::injectJoystick(g_JoystickCount, injected);
	const auto state = Input::readState();
	EXPECT_TRUE(state.joysticks[1].connected);
	EXPECT_FLOAT_EQ(state.joysticks[1].axes[7], -1.f);
	EXPECT_FALSE(state.joysticks[0].connected);
	Input::resetInjection();
	EXPECT_FALSE(Input::readState().joysticks[1].connected);
	Input::invalidate();
}

TEST(Joystick, AnActionReadsARawAxisThroughItsResponse) {
	ActionMap map;
	ActionDefinition thrust{.name = "thrust", .kind = ActionKind::Axis, .bindings = {}};
	thrust.bindings.push_back({.source = BindingSource::JoystickAxis,
							   .code = 12,
							   .pad = 0,
							   .scale = 2.f,
							   .response = {.deadZone = 0.2f}});
	ASSERT_TRUE(map.setAction(thrust));
	const auto shared = mkShared<const ActionMap>(map);
	InputFrame frame;
	frame.advance(throttleState(0.1f));
	ActionFrame actions;
	actions.update(shared, frame);
	EXPECT_FLOAT_EQ(actions.getValue("thrust"), 0.f);
	frame.advance(throttleState(0.6f));
	actions.update(shared, frame);
	EXPECT_GT(actions.getValue("thrust"), 0.5f);
	frame.advance(throttleState(0.6f, 3));
	actions.update(shared, frame);
	EXPECT_FLOAT_EQ(actions.getValue("thrust"), 0.f) << "the binding reads slot 0 only";
}

TEST(Joystick, AnActionReadsARawButtonOnAnySlot) {
	ActionMap map;
	ActionDefinition fire{.name = "fire", .kind = ActionKind::Button, .bindings = {}};
	fire.bindings.push_back({.source = BindingSource::JoystickButton, .code = 4});
	ASSERT_TRUE(map.setAction(fire));
	const auto shared = mkShared<const ActionMap>(map);
	InputState state;
	state.joysticks[5].connected = true;
	state.joysticks[5].setButton(4, true);
	InputFrame frame;
	frame.advance(state);
	ActionFrame actions;
	actions.update(shared, frame);
	EXPECT_TRUE(actions.isHeld("fire"));
}

TEST(Joystick, BindingsRoundTripThroughYaml) {
	core::Log::init(core::Log::Level::Off);
	ActionMap map;
	ActionDefinition fire{.name = "fire", .kind = ActionKind::Button, .bindings = {}};
	fire.bindings.push_back({.source = BindingSource::JoystickButton, .code = 9, .pad = 1});
	ActionDefinition thrust{.name = "thrust", .kind = ActionKind::Axis, .bindings = {}};
	thrust.bindings.push_back({.source = BindingSource::JoystickAxis, .code = 12, .response = {.deadZone = 0.3f}});
	ASSERT_TRUE(map.setAction(fire));
	ASSERT_TRUE(map.setAction(thrust));
	const auto text = map.toYaml();
	EXPECT_NE(text.find("joystick_button: 9"), std::string::npos);
	const auto loaded = ActionMap::fromYaml(text);
	ASSERT_TRUE(loaded.has_value());
	EXPECT_EQ(*loaded, map);
	EXPECT_FALSE(ActionMap::fromYaml("FormatVersion: 1\nactions:\n  - name: x\n    type: button\n    bindings:\n"
									 "      - joystick_button: 99\n")
						 .has_value());
	core::Log::invalidate();
}

TEST(Joystick, CaptureTakesAButtonAndAnAxisThatMovedFromRest) {
	BindingCapture capture;
	InputState rest = throttleState(-1.f);
	rest.joysticks[0].setButton(2, true);
	capture.begin(rest, ActionKind::Button);
	EXPECT_FALSE(capture.feed(rest).has_value()) << "what rests or is held at the start is ignored";
	auto pushed = throttleState(0.f);
	pushed.joysticks[0].setButton(2, true);
	const auto axis = capture.feed(pushed);
	ASSERT_TRUE(axis.has_value());
	EXPECT_EQ(axis->source, BindingSource::JoystickAxis);
	EXPECT_EQ(axis->code, 12);

	capture.begin(rest, ActionKind::Button);
	auto other = rest;
	other.joysticks[0].setButton(2, false);
	EXPECT_FALSE(capture.feed(other).has_value());
	other.joysticks[0].setButton(7, true);
	const auto button = capture.feed(other);
	ASSERT_TRUE(button.has_value());
	EXPECT_EQ(button->source, BindingSource::JoystickButton);
	EXPECT_EQ(button->code, 7);
}

TEST(Rumble, TheRequestIsRecordedAndClampedWhateverTheBackEnd) {
	Input::init(window::Type::Null);
	EXPECT_FALSE(Input::getLastRumble().has_value());
	EXPECT_FALSE(Input::rumble(2, 3.f, -1.f, 250)) << "the Null back-end cannot vibrate";
	const auto request = Input::getLastRumble();
	ASSERT_TRUE(request.has_value());
	EXPECT_EQ(request->pad, 2u);
	EXPECT_FLOAT_EQ(request->strong, 1.f);
	EXPECT_FLOAT_EQ(request->weak, 0.f);
	EXPECT_EQ(request->durationMs, 250u);
	Input::resetInjection();
	EXPECT_FALSE(Input::getLastRumble().has_value());
	Input::invalidate();
}
