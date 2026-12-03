/**
 * @file Touch_test.cpp
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <input/ActionFrame.h>
#include <input/ActionMap.h>
#include <input/Input.h>
#include <input/InputFrame.h>
#include <input/Touch.h>
#include <window/Window.h>

using namespace owl;
using namespace owl::input;

namespace {

auto twoFingers(const math::vec2& iFirst, const math::vec2& iSecond) -> TouchArray {
	TouchArray touches{};
	touches[0] = {true, iFirst};
	touches[1] = {true, iSecond};
	return touches;
}

}// namespace

TEST(Touch, CountsActivePoints) {
	TouchArray touches{};
	EXPECT_EQ(countTouches(touches), 0u);
	touches[3] = {true, {1.f, 2.f}};
	touches[7] = {true, {3.f, 4.f}};
	EXPECT_EQ(countTouches(touches), 2u);
}

TEST(Touch, GestureNeedsTwoFingersAtBothSamples) {
	TouchArray one{};
	one[0] = {true, {10.f, 10.f}};
	EXPECT_FALSE(evaluateGesture(one, one).active);
	EXPECT_FALSE(evaluateGesture({}, twoFingers({0.f, 0.f}, {10.f, 0.f})).active);
	const auto gesture = evaluateGesture(one, twoFingers({0.f, 0.f}, {10.f, 0.f}));
	EXPECT_FALSE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 1.f);
}

TEST(Touch, SpreadingGivesAPinchAboveOne) {
	const auto gesture = evaluateGesture(twoFingers({0.f, 0.f}, {10.f, 0.f}), twoFingers({-5.f, 0.f}, {15.f, 0.f}));
	ASSERT_TRUE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 2.f);
	EXPECT_FLOAT_EQ(gesture.pan.x(), 0.f);
	EXPECT_FLOAT_EQ(gesture.center.x(), 5.f);
}

TEST(Touch, PinchingGivesAScaleBelowOne) {
	const auto gesture = evaluateGesture(twoFingers({0.f, 0.f}, {20.f, 0.f}), twoFingers({5.f, 0.f}, {15.f, 0.f}));
	ASSERT_TRUE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 0.5f);
}

TEST(Touch, MovingBothFingersGivesAPan) {
	const auto gesture = evaluateGesture(twoFingers({0.f, 0.f}, {10.f, 0.f}), twoFingers({4.f, 6.f}, {14.f, 6.f}));
	ASSERT_TRUE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 1.f);
	EXPECT_FLOAT_EQ(gesture.pan.x(), 4.f);
	EXPECT_FLOAT_EQ(gesture.pan.y(), 6.f);
}

TEST(Touch, FingersOnTheSameSpotKeepAScaleOfOne) {
	const auto gesture = evaluateGesture(twoFingers({3.f, 3.f}, {3.f, 3.f}), twoFingers({8.f, 3.f}, {9.f, 3.f}));
	ASSERT_TRUE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 1.f);
}

TEST(Touch, FrameGivesEdgesPositionAndCount) {
	InputFrame frame;
	InputState down;
	down.touches[2] = {true, {12.f, 34.f}};
	frame.advance(down);
	EXPECT_TRUE(frame.isTouchActive(2));
	EXPECT_TRUE(frame.isTouchJustPressed(2));
	EXPECT_EQ(frame.getTouchCount(), 1u);
	EXPECT_EQ(frame.getTouchPosition(2), (math::vec2{12.f, 34.f}));
	frame.advance(down);
	EXPECT_FALSE(frame.isTouchJustPressed(2));
	frame.advance({});
	EXPECT_TRUE(frame.isTouchJustReleased(2));
	EXPECT_EQ(frame.getTouchPosition(2), (math::vec2{0.f, 0.f}));
	EXPECT_FALSE(frame.isTouchActive(g_TouchCount));
	EXPECT_FALSE(frame.isTouchJustPressed(g_TouchCount));
	EXPECT_FALSE(frame.isTouchJustReleased(g_TouchCount));
}

TEST(Touch, FrameGestureReadsBothSamples) {
	InputFrame frame;
	InputState first;
	first.touches = twoFingers({0.f, 0.f}, {10.f, 0.f});
	InputState second;
	second.touches = twoFingers({0.f, 0.f}, {20.f, 0.f});
	frame.advance(first);
	frame.advance(second);
	const auto gesture = frame.getGesture();
	ASSERT_TRUE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 2.f);
}

TEST(Touch, SamplerKeepsAShortTapForOneTick) {
	InputSampler sampler;
	sampler.reset({});
	InputState down;
	down.touches[0] = {true, {5.f, 6.f}};
	sampler.observe(down);
	sampler.observe({});
	const auto firstTick = sampler.take();
	EXPECT_TRUE(firstTick.touches[0].active);
	EXPECT_EQ(firstTick.touches[0].position, (math::vec2{5.f, 6.f}));
	sampler.observe({});
	EXPECT_FALSE(sampler.take().touches[0].active);
}

TEST(Touch, InjectedTouchReachesTheState) {
	Input::init(window::Type::Null);
	Input::injectTouch(1, {7.f, 8.f});
	auto state = Input::readState();
	EXPECT_TRUE(state.touches[1].active);
	EXPECT_EQ(state.touches[1].position, (math::vec2{7.f, 8.f}));
	Input::injectTouch(1, {9.f, 8.f});
	EXPECT_EQ(Input::readState().touches[1].position, (math::vec2{9.f, 8.f}));
	Input::injectTouchRelease(1);
	EXPECT_FALSE(Input::readState().touches[1].active);
	Input::injectTouch(4, {1.f, 1.f});
	Input::resetInjection();
	EXPECT_EQ(countTouches(Input::readState().touches), 0u);
	Input::injectTouch(g_TouchCount, {1.f, 1.f});
	Input::injectTouchRelease(g_TouchCount);
	EXPECT_EQ(countTouches(Input::readState().touches), 0u);
	Input::invalidate();
}

TEST(Touch, FrameGestureComesFromTheInjectedFingers) {
	Input::init(window::Type::Null);
	Input::injectTouch(0, {0.f, 0.f});
	Input::injectTouch(1, {10.f, 0.f});
	Input::beginFrame();
	EXPECT_FALSE(Input::getGesture().active);
	Input::injectTouch(1, {30.f, 0.f});
	Input::beginFrame();
	const auto gesture = Input::getGesture();
	ASSERT_TRUE(gesture.active);
	EXPECT_FLOAT_EQ(gesture.pinch, 3.f);
	Input::resetInjection();
	Input::beginFrame();
	EXPECT_FALSE(Input::getGesture().active);
	Input::invalidate();
}

TEST(Touch, InjectedFingerKeepsWhereItWentDown) {
	Input::init(window::Type::Null);
	Input::injectTouch(0, {10.f, 20.f});
	Input::injectTouch(0, {60.f, 20.f});
	const auto touch = Input::readState().touches[0];
	EXPECT_EQ(touch.origin, (math::vec2{10.f, 20.f}));
	EXPECT_EQ(touch.position, (math::vec2{60.f, 20.f}));
	Input::injectTouchRelease(0);
	Input::injectTouch(0, {5.f, 5.f});
	EXPECT_EQ(Input::readState().touches[0].origin, (math::vec2{5.f, 5.f}));
	Input::invalidate();
}

TEST(Touch, DragActsAsAVirtualStickAndHoldAsAButton) {
	ActionMap map;
	ActionDefinition steer{.name = "steer", .kind = ActionKind::Vector, .bindings = {}};
	steer.bindings.push_back({.source = BindingSource::TouchDrag, .code = 0});
	ActionDefinition grab{.name = "grab", .kind = ActionKind::Button, .bindings = {}};
	grab.bindings.push_back({.source = BindingSource::TouchHold, .code = 1});
	ASSERT_TRUE(map.setAction(steer));
	ASSERT_TRUE(map.setAction(grab));
	const auto shared = mkShared<const ActionMap>(map);
	InputState state;
	state.touches[0] = {true, {150.f, 100.f}, {100.f, 100.f}};
	InputFrame frame;
	frame.advance(state);
	ActionFrame actions;
	actions.update(shared, frame);
	EXPECT_GT(actions.getVector("steer").x(), 0.2f) << "50 px of 100 is past the dead zone";
	EXPECT_LT(actions.getVector("steer").x(), 0.8f);
	EXPECT_FALSE(actions.isHeld("grab"));
	state.touches[0].position = {300.f, 100.f};
	state.touches[1] = {true, {0.f, 0.f}, {0.f, 0.f}};
	frame.advance(state);
	actions.update(shared, frame);
	EXPECT_NEAR(actions.getVector("steer").x(), 1.f, 1e-5f);
	EXPECT_NEAR(actions.getVector("steer").y(), 0.f, 1e-5f);
	EXPECT_TRUE(actions.isHeld("grab"));
}

TEST(Touch, TouchBindingsRoundTripThroughYaml) {
	ActionMap map;
	ActionDefinition steer{.name = "steer", .kind = ActionKind::Vector, .bindings = {}};
	steer.bindings.push_back({.source = BindingSource::TouchDrag, .code = 0, .response = {.deadZone = 0.25f}});
	steer.bindings.push_back({.source = BindingSource::TouchHold, .code = 2});
	ASSERT_TRUE(map.setAction(steer));
	const auto loaded = ActionMap::fromYaml(map.toYaml());
	ASSERT_TRUE(loaded.has_value());
	EXPECT_EQ(*loaded, map);
	EXPECT_FALSE(ActionMap::fromYaml("FormatVersion: 1\nactions:\n  - name: x\n    type: button\n    bindings:\n"
									 "      - touch_hold: 10\n")
						 .has_value());
}
