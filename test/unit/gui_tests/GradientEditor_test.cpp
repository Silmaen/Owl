/**
 * @file GradientEditor_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <gui/UiLayer.h>
#include <gui/widgets/GradientEditor.h>

#include <imgui.h>

#include <functional>

using namespace owl;

namespace {

/// Headless ImGui frames drawing the gradient editor.
class GradientEditorTest : public ::testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_layer.disableApp();
		m_layer.onAttach();
		ImGui::GetIO().IniFilename = nullptr;
	}

	void TearDown() override {
		m_layer.onDetach();
		core::Log::invalidate();
	}

	// One frame drawing the editor; whether it reported a change.
	auto frame(renderer::ColorGradient& ioGradient) -> bool {
		m_layer.begin();
		ImGui::SetNextWindowPos({0.f, 0.f});
		ImGui::SetNextWindowSize({400.f, 300.f});
		ImGui::Begin("Gradient");
		const bool changed = gui::widgets::gradientEditor("gradient", ioGradient);
		ImGui::End();
		m_layer.end();
		return changed;
	}

	gui::UiLayer m_layer;
};

}// namespace

TEST_F(GradientEditorTest, AnEmptyGradientDrawsUnchanged) {
	renderer::ColorGradient gradient;
	EXPECT_FALSE(frame(gradient));
	EXPECT_FALSE(frame(gradient));
	EXPECT_TRUE(gradient.keys.empty());
}

TEST_F(GradientEditorTest, StopsDrawUnchangedWithoutInput) {
	renderer::ColorGradient gradient;
	gradient.addKey({.time = 0.f, .color = {1.f, 0.f, 0.f, 1.f}});
	gradient.addKey({.time = 1.f, .color = {0.f, 0.f, 1.f, 1.f}});
	for (int index = 0; index < 3; ++index) EXPECT_FALSE(frame(gradient));
	ASSERT_EQ(gradient.keys.size(), 2U);
	EXPECT_FLOAT_EQ(gradient.keys.back().time, 1.f);
}
