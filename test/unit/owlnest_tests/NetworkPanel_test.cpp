/**
 * @file NetworkPanel_test.cpp
 * @author Silmaen
 * @date 01/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "panel/NetworkPanel.h"
#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <gui/UiLayer.h>
#include <network/GameSession.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <gtest/gtest.h>

using namespace owl;
using namespace owl::nest::panel;

namespace {

// ImGui recovers from a PushID without PopID (and the other unbalanced calls) and reports it through this callback.
void countError([[maybe_unused]] ImGuiContext* iContext, void* iUserData, [[maybe_unused]] const char* iMessage) {
	++*static_cast<int*>(iUserData);
}

void watchErrors(int& oErrors) {
	ImGui::GetIO().ConfigErrorRecoveryEnableAssert = false;
	ImGui::GetIO().ConfigErrorRecoveryEnableTooltip = false;
	auto* context = ImGui::GetCurrentContext();
	context->ErrorCallback = countError;
	context->ErrorCallbackUserData = &oErrors;
}

}// namespace

TEST(NetworkPanel, ReportsNoImGuiErrorOffline) {
	core::Log::init(core::Log::Level::Off);
	gui::UiLayer layer;
	layer.disableApp();
	layer.onAttach();
	ImGui::GetIO().IniFilename = nullptr;
	int errors = 0;
	watchErrors(errors);
	app::EngineContext context;
	NetworkPanel panel;
	panel.toggle();
	for (int frame = 0; frame < 3; ++frame) {
		layer.begin();
		panel.onImGuiRender(context);
		layer.end();
		EXPECT_EQ(errors, 0) << "frame " << frame;
	}
	layer.onDetach();
	core::Log::invalidate();
}

TEST(NetworkPanel, ReportsNoImGuiErrorOnline) {
	core::Log::init(core::Log::Level::Off);
	gui::UiLayer layer;
	layer.disableApp();
	layer.onAttach();
	ImGui::GetIO().IniFilename = nullptr;
	int errors = 0;
	watchErrors(errors);
	app::EngineContext context;
	ASSERT_TRUE(context.getNetworkSession().host(0));
	NetworkPanel panel;
	panel.toggle();
	for (int frame = 0; frame < 3; ++frame) {
		layer.begin();
		panel.onImGuiRender(context);
		layer.end();
		EXPECT_EQ(errors, 0) << "frame " << frame;
	}
	context.getNetworkSession().leave();
	layer.onDetach();
	core::Log::invalidate();
}
