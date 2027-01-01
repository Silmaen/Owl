/**
 * @file HeadlessApp.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "DummyApp.h"

#include <app/Application.h>
#include <core/Core.h>
#include <core/Log.h>
#include <core/Macros.h>

#include <gtest/gtest.h>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wweak-vtables")
/**
 * @brief
 *  Fixture running each test on a dummy application, with the log off.
 *  The application is created in SetUp, after the log, and invalidated in TearDown before the log.
 */
class HeadlessAppTest : public ::testing::Test {
protected:
	/**
	 * @brief
	 *  Turn the log off, then create the dummy application, named as the test suite.
	 */
	void SetUp() override {
		owl::core::Log::init(owl::core::Log::Level::Off);
		mp_app = owl::test::makeDummyApp(::testing::UnitTest::GetInstance()->current_test_info()->test_suite_name());
	}

	/**
	 * @brief
	 *  Invalidate the application, then the log.
	 */
	void TearDown() override {
		owl::app::Application::invalidate();
		mp_app.reset();
		owl::core::Log::invalidate();
	}

	/// The dummy application of the fixture.
	owl::shared<owl::app::Application> mp_app;
};
OWL_DIAG_POP
