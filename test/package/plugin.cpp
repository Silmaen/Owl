/**
 * @file plugin.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

// A native plugin of the pack `test.native`, built against the plugin headers alone: a Lua function, a component, a
// render layer family and a physics step. The plugin tests build it in the build tree, the SDK check against the SDK.

#include <app/plugin/Plugin.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>

namespace {

constexpr auto g_spinKey = "test.native.Spin";

// The layers of the family: each one draws a disc on every entity with a Spin component.
class SpinMarkers final {
public:
	explicit SpinMarkers(const std::string& /*iName*/) {}

	void configure(const std::string_view iYaml) { m_configured = !iYaml.empty(); }

	void render(const owl::app::plugin::DrawContext& iContext, const owl::app::plugin::Scene& iScene) const {
		iScene.forEach(g_spinKey, [&](const OwlEntity iEntity) -> void {
			const auto transform = iScene.getTransform(iEntity);
			if (!transform)
				return;
			OwlCircle circle{};
			circle.position[0] = transform->translation[0];
			circle.position[1] = transform->translation[1];
			circle.position[2] = transform->translation[2];
			circle.radius = 0.25f;
			circle.thickness = 1.f;
			circle.color[0] = 1.f;
			circle.color[3] = m_configured ? 1.f : 0.5f;
			iContext.draw(circle);
		});
	}

private:
	bool m_configured = false;
};

auto load(const owl::app::plugin::Host& iHost) -> bool {
	iHost.log(OWL_LOG_DEBUG, "Test plugin loading.");
	bool done = iHost.addLuaFunction(
			"test_native.add",
			[](const owl::app::plugin::Table& iArgs, const owl::app::plugin::Table& oResults) -> bool {
				const auto a = iArgs.getNumber("a");
				const auto b = iArgs.getNumber("b");
				if (!a || !b) {
					oResults.setError("test_native.add: give a and b.");
					return false;
				}
				oResults.set("sum", *a + *b);
				oResults.set("plugin", std::string{"test_native"});
				return true;
			});
	done = done && iHost.addComponent(g_spinKey, {{.name = "speed", .type = OWL_FIELD_FLOAT, .defaultValue = {2.0}},
												  {.name = "turns", .type = OWL_FIELD_INT}});
	done = done && iHost.addRenderLayer<SpinMarkers>("RendererTestNative");
	done = done &&
		   iHost.addPhysicsStep("spin", [](const owl::app::plugin::Scene& ioScene, const double iDelta) -> void {
			   ioScene.forEach(g_spinKey, [&](const OwlEntity iEntity) -> void {
				   auto transform = ioScene.getTransform(iEntity);
				   if (!transform)
					   return;
				   const double speed = ioScene.getNumber(iEntity, g_spinKey, "speed", 0.0);
				   transform->rotation[2] += static_cast<float>(speed * iDelta);
				   std::ignore = ioScene.setTransform(iEntity, *transform);
				   const double turns = ioScene.getNumber(iEntity, g_spinKey, "turns", 0.0);
				   std::ignore = ioScene.setField(iEntity, g_spinKey, "turns", {turns + 1.0});
			   });
		   });
	return done;
}

}// namespace

#if defined(OWL_TEST_PLUGIN_STATIC)
// Linked into the test program, as a Web game links its plugins.
OWL_STATIC_PLUGIN(testNativeEntryPoints, "test_native", "1.0.0", "The test plugin, linked into the game.", load)
#else
OWL_PLUGIN("test_native", "1.0.0", "Lua function, component, render layer and physics step of the plugin tests.", load)
#endif
