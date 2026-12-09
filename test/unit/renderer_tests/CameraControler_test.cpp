/**
 * @file CameraControler_test.cpp
 * @author Silmaen
 * @date 03/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <input/Input.h>
#include <renderer/CameraOrthoController.h>
#include <window/Window.h>

#include <chrono>

using namespace owl::input;
using namespace owl::renderer;

TEST(Input, baseCameraControler) {
	CameraOrthoController coc(1);
	EXPECT_EQ(coc.getZoomLevel(), 1.0f);
	coc.setZoomLevel(2.0f);
	EXPECT_EQ(coc.getZoomLevel(), 2.0f);
}

TEST(Input, ResizeCameraControler) {
	CameraOrthoController coc(1);
	coc.onResize({10, 5});
	EXPECT_EQ(coc.getZoomLevel(), 1.0f);
}

TEST(Input, EventCameraControler) {
	CameraOrthoController coc(1);
	owl::event::AppRenderEvent e;
	coc.onEvent(e);// nothing
	owl::event::WindowResizeEvent re({10, 5});
	coc.onEvent(re);// resize
	owl::event::MouseScrolledEvent me(0, 1);
	coc.onEvent(me);// resize
	EXPECT_EQ(coc.getZoomLevel(), 0.75f);
}

TEST(Input, KeyOrthoControler) {
	Input input(owl::window::Type::Null);
	owl::core::Timestep ts;
	const owl::core::Timestep::duration delta = std::chrono::milliseconds(3);
	ts.forceUpdate(delta);
	CameraOrthoController coc(1);
	coc.onUpdate(ts, input);
	coc.getCamera().setPosition({0, 0, 0});
	{
		input.injectKey(key::A);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().x(), -0.003, 0.001);
		input.resetInjection();
	}
	coc.getCamera().setPosition({0, 0, 0});
	{
		input.injectKey(key::D);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().x(), 0.0, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::W);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().y(), 0.003, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::S);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().y(), -0.0, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::Q);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getRotation(), 0.00, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::E);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getRotation(), 0, 0.001);
		input.resetInjection();
	}
}

TEST(Input, KeyOrthoControlerRotation) {
	Input input(owl::window::Type::Null);
	owl::core::Timestep ts;
	const owl::core::Timestep::duration delta = std::chrono::milliseconds(3);
	ts.forceUpdate(delta);
	CameraOrthoController coc(1, true);
	coc.onUpdate(ts, input);

	{
		input.injectKey(key::Q);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getRotation(), 0.54, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::E);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getRotation(), 0, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::Q);
		ts.forceUpdate(std::chrono::milliseconds(500));
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getRotation(), 90, 0.001);
		input.resetInjection();
	}
	coc.getCamera().setPosition({0, 0, 0});
	{
		input.injectKey(key::A);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().y(), -0.003, 0.001);
		input.resetInjection();
	}
	coc.getCamera().setPosition({0, 0, 0});
	{
		input.injectKey(key::D);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().y(), 0.0, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::W);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().x(), 0.003, 0.001);
		input.resetInjection();
	}
	{
		input.injectKey(key::S);
		ts.forceUpdate(delta);
		coc.onUpdate(ts, input);
		EXPECT_NEAR(coc.getCamera().getPosition().x(), -0.0, 0.001);
		input.resetInjection();
	}
}

TEST(Input, PinchZoomsTheOrthoControler) {
	CameraOrthoController coc(1);
	coc.onResize({100, 100});
	GestureState gesture;
	gesture.active = true;
	gesture.pinch = 2.f;
	coc.onGesture(gesture);
	EXPECT_FLOAT_EQ(coc.getZoomLevel(), 0.5f);
	gesture.pinch = 100.f;
	coc.onGesture(gesture);
	EXPECT_FLOAT_EQ(coc.getZoomLevel(), 0.25f);
}

TEST(Input, TwoFingerPanMovesTheOrthoControler) {
	CameraOrthoController coc(1);
	coc.onResize({100, 100});
	GestureState gesture;
	gesture.active = true;
	gesture.pan = {50.f, 0.f};
	coc.onGesture(gesture);
	EXPECT_NEAR(coc.getCamera().getPosition().x(), -1.f, 1e-4f);
	const GestureState idle;
	coc.onGesture(idle);
	EXPECT_NEAR(coc.getCamera().getPosition().x(), -1.f, 1e-4f);
}
