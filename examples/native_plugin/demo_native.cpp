/**
 * @file demo_native.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

// The native plugin of the Engine Demo pack `demo.native`: fireflies that a physics step flies around their centre,
// a render layer drawing their glow, and a Lua function the entry script of the pack pulses the glow with.

#include <app/plugin/Plugin.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <string_view>
#include <tuple>

namespace {

constexpr auto g_fireflyKey = "demo.native.Firefly";

// One `RendererGlow` layer: a soft halo and a bright core on every firefly, `Intensity` scaling the halo.
class GlowLayer final {
public:
	explicit GlowLayer(const std::string& /*iName*/) {}

	void configure(const std::string_view iYaml) {
		if (const auto key = iYaml.find("Intensity:"); key != std::string_view::npos) {
			auto number = iYaml.substr(key + 10);
			number.remove_prefix(std::min(number.find_first_not_of(' '), number.size()));
			std::ignore = std::from_chars(number.data(), number.data() + number.size(), m_intensity);
		}
	}

	void render(const owl::app::plugin::DrawContext& iContext, const owl::app::plugin::Scene& iScene) const {
		iScene.forEach(g_fireflyKey, [&](const OwlEntity iEntity) -> void {
			const auto transform = iScene.getTransform(iEntity);
			if (!transform)
				return;
			const auto color = iScene.getField(iEntity, g_fireflyKey, "color");
			const auto glow = static_cast<float>(iScene.getNumber(iEntity, g_fireflyKey, "glow", 0.4));
			OwlCircle halo{};
			for (int axis = 0; axis < 3; ++axis) halo.position[axis] = transform->translation[axis];
			halo.position[2] += 0.01f;
			for (size_t channel = 0; channel < 3 && channel < color.size(); ++channel)
				halo.color[channel] = static_cast<float>(color[channel]);
			halo.color[3] = 0.45f;
			halo.radius = glow * m_intensity;
			halo.thickness = 1.f;
			halo.fade = 0.6f;
			iContext.draw(halo);
			OwlCircle core = halo;
			core.radius = glow * 0.25f;
			core.color[3] = 1.f;
			core.fade = 0.1f;
			core.position[2] += 0.001f;
			iContext.draw(core);
		});
	}

private:
	float m_intensity = 1.f;
};

auto load(const owl::app::plugin::Host& iHost) -> bool {
	using owl::app::plugin::Field;
	bool done = iHost.addComponent(
			g_fireflyKey,
			{Field{.name = "radius", .type = OWL_FIELD_FLOAT, .defaultValue = {1.5}, .min = 0.f, .step = 0.05f},
			 Field{.name = "speed", .type = OWL_FIELD_FLOAT, .defaultValue = {1.2}, .step = 0.05f},
			 Field{.name = "angle", .type = OWL_FIELD_FLOAT},
			 Field{.name = "glow", .type = OWL_FIELD_FLOAT, .defaultValue = {0.4}, .min = 0.f, .step = 0.01f},
			 Field{.name = "color", .type = OWL_FIELD_COLOR, .defaultValue = {1.0, 0.85, 0.35, 1.0}},
			 Field{.name = "centre", .type = OWL_FIELD_VEC2}});
	done = done && iHost.addRenderLayer<GlowLayer>("RendererGlow");
	done = done &&
		   iHost.addPhysicsStep("orbit", [](const owl::app::plugin::Scene& ioScene, const double iDelta) -> void {
			   ioScene.forEach(g_fireflyKey, [&](const OwlEntity iEntity) -> void {
				   auto transform = ioScene.getTransform(iEntity);
				   if (!transform)
					   return;
				   const double radius = ioScene.getNumber(iEntity, g_fireflyKey, "radius", 1.0);
				   const double angle =
						   std::fmod(ioScene.getNumber(iEntity, g_fireflyKey, "angle", 0.0) +
											 ioScene.getNumber(iEntity, g_fireflyKey, "speed", 0.0) * iDelta,
									 2.0 * std::numbers::pi);
				   const auto centre = ioScene.getField(iEntity, g_fireflyKey, "centre");
				   const double cx = centre.size() > 1 ? centre[0] : 0.0;
				   const double cy = centre.size() > 1 ? centre[1] : 0.0;
				   transform->translation[0] = static_cast<float>(cx + radius * std::cos(angle));
				   transform->translation[1] = static_cast<float>(cy + radius * std::sin(angle));
				   std::ignore = ioScene.setTransform(iEntity, *transform);
				   std::ignore = ioScene.setField(iEntity, g_fireflyKey, "angle", {angle});
			   });
		   });
	done = done && iHost.addLuaFunction(
						   "demo_native.wave",
						   [](const owl::app::plugin::Table& iArgs, const owl::app::plugin::Table& oResults) -> bool {
							   const double time = iArgs.getNumber("time", 0.0);
							   const double amplitude = iArgs.getNumber("amplitude", 1.0);
							   const double frequency = iArgs.getNumber("frequency", 1.0);
							   oResults.set("value", amplitude * std::sin(2.0 * std::numbers::pi * frequency * time));
							   return true;
						   });
	iHost.log(OWL_LOG_DEBUG, "Fireflies ready.");
	return done;
}

}// namespace

OWL_PLUGIN("demo_native", "1.0.0",
		   "Fireflies of the Engine Demo: a component, a physics step, a glow layer and a "
		   "Lua function.",
		   load)
