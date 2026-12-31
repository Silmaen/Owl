/**
 * @file render2d.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderHelpers.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "gui/FontPreviewCache.h"
#include "gui/IconFont.h"
#include "gui/UiLayer.h"
#include "gui/component/render.h"
#include "gui/utils.h"
#include "gui/widgets/AssetField.h"
#include "gui/widgets/Badge.h"
#include "gui/widgets/Combo.h"
#include "gui/widgets/CurveEditor.h"
#include "gui/widgets/GradientEditor.h"
#include "gui/widgets/IconButton.h"
#include "gui/widgets/ImageTile.h"
#include "gui/widgets/PropertyGrid.h"
#include "gui/widgets/SectionHeader.h"
#include "gui/widgets/Toggle.h"
#include "input/ActionMap.h"
#include "renderer/MaterialLibrary.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/HudTheme.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/nav/NavBake.h"
#include "scene/ui/HudLayout.h"
#include "script/ScriptEngine.h"
#include "script/visual/VisualScript.h"
#include "sound/AudioEffects.h"
#include "sound/Bus.h"
#include "sound/SoundCue.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

using namespace owl::scene;
using namespace owl::scene::component;

namespace owl::gui::component {

using namespace detail;

namespace {
// "Post process" section of a camera: exposure, bloom, vignette, colour-grading LUT and the lens effects.
void renderPostProcess(renderer::Camera& ioCamera) {
	if (!ImGui::TreeNodeEx("Post process", ImGuiTreeNodeFlags_SpanAvailWidth))
		return;
	auto settings = ioCamera.getPostProcess();
	const renderer::PostProcessSettings defaults;
	bool changed = false;
	changed |= resetFloat("EV100", settings.ev100, defaults.ev100, 0.05f, -6.f, 20.f, "%.2f");
	fieldTooltip("Exposure value of the camera at ISO 100: 15 sunny day, 12 overcast, 8 bright interior, 5 dim room, "
				 "3 candle light. One step up halves the brightness.");
	changed |= resetCheckbox("Auto exposure", settings.autoExposure, defaults.autoExposure);
	fieldTooltip("Follow the average brightness of the frame, like the eye, instead of the EV100 above.");
	if (settings.autoExposure) {
		changed |= resetFloat("Darkest (EV100)", settings.autoExposureMin, defaults.autoExposureMin, 0.05f, -6.f, 20.f,
							  "%.2f");
		fieldTooltip("Darkest scene the exposure adapts to; darker ones look dark.");
		changed |= resetFloat("Brightest (EV100)", settings.autoExposureMax, defaults.autoExposureMax, 0.05f, -6.f,
							  20.f, "%.2f");
		fieldTooltip("Brightest scene the exposure adapts to; brighter ones look bright.");
		changed |= resetFloat("Adaptation (EV/s)", settings.autoExposureSpeed, defaults.autoExposureSpeed, 0.02f, 0.f,
							  20.f, "%.2f");
		fieldTooltip("Speed the exposure follows a change of brightness, in stops per second.");
	}
	changed |= resetFloat("Compensation", settings.exposure, defaults.exposure, 0.02f, -10.f, 10.f, "%.2f EV");
	fieldTooltip("Exposure compensation in stops on top of the exposure: +1 doubles the brightness.");
	changed |= resetCheckbox("Bloom", settings.bloom, defaults.bloom);
	fieldTooltip("The bright parts of the image glow.");
	if (settings.bloom) {
		changed |= resetFloat("Bloom threshold", settings.bloomThreshold, defaults.bloomThreshold, 0.01f, 0.f, 100.f);
		fieldTooltip("Displayed brightness above which the colour blooms (1 is white).");
		changed |= resetFloat("Bloom knee", settings.bloomKnee, defaults.bloomKnee, 0.005f, 0.f, 1.f);
		fieldTooltip("Softness of the threshold, 0 hard to 1 soft.");
		changed |= resetFloat("Bloom intensity", settings.bloomIntensity, defaults.bloomIntensity, 0.005f, 0.f, 10.f);
		fieldTooltip("Strength of the glow added to the scene.");
		changed |= resetFloat("Bloom scatter", settings.bloomScatter, defaults.bloomScatter, 0.005f, 0.f, 1.f);
		fieldTooltip("Spread of the glow, 0 tight to 1 wide.");
	}
	changed |= resetCheckbox("Vignette", settings.vignette, defaults.vignette);
	fieldTooltip("The edges of the image darken.");
	if (settings.vignette) {
		changed |= resetFloat("Vignette intensity", settings.vignetteIntensity, defaults.vignetteIntensity, 0.005f, 0.f,
							  1.f);
		fieldTooltip("Strength of the vignette.");
		changed |= resetFloat("Vignette smoothness", settings.vignetteSmoothness, defaults.vignetteSmoothness, 0.005f,
							  0.f, 1.f);
		fieldTooltip("Softness of the vignette edge.");
		changed |= resetColor("Vignette colour", settings.vignetteColor, defaults.vignetteColor);
		fieldTooltip("Colour the edges fade to.");
	}
	if (assetPathRow("Colour LUT", settings.lut, "drop a .cube", "Colour-grading look-up table.", nullptr, false)) {
		settings.lut.clear();
		changed = true;
	}
	if (std::filesystem::path dropped; extensionDropTarget({".cube"}, dropped)) {
		settings.lut = dropped.generic_string();
		changed = true;
	}
	if (!settings.lut.empty()) {
		changed |= resetFloat("LUT contribution", settings.lutContribution, defaults.lutContribution, 0.005f, 0.f, 1.f);
		fieldTooltip("Weight of the look-up table, 0 none to 1 fully graded.");
	}
	changed |= resetCheckbox("Chromatic aberration", settings.chromaticAberration, defaults.chromaticAberration);
	fieldTooltip("The red and blue channels split towards the edges of the image, like a simple lens.");
	if (settings.chromaticAberration) {
		changed |= resetFloat("Aberration intensity", settings.chromaticAberrationIntensity,
							  defaults.chromaticAberrationIntensity, 0.005f, 0.f, 1.f);
		fieldTooltip("Strength of the split: 1 puts the channels 1 % of the frame width apart at the corners.");
	}
	changed |= resetCheckbox("Film grain", settings.filmGrain, defaults.filmGrain);
	fieldTooltip("A grain over the image, a new one each frame, strongest in the mid-tones.");
	if (settings.filmGrain) {
		changed |= resetFloat("Grain intensity", settings.filmGrainIntensity, defaults.filmGrainIntensity, 0.005f, 0.f,
							  1.f);
		fieldTooltip("Strength of the grain.");
		changed |= resetFloat("Grain size", settings.filmGrainSize, defaults.filmGrainSize, 0.01f, 1.f, 4.f, "%.2f px");
		fieldTooltip("Size of a grain, in pixels.");
	}
	changed |= resetCheckbox("Depth of field", settings.depthOfField, defaults.depthOfField);
	fieldTooltip("What is away from the focus distance blurs, the 3D layers by their depth.");
	if (settings.depthOfField) {
		changed |= resetFloat("Focus distance", settings.focusDistance, defaults.focusDistance, 0.05f, 0.f, 10000.f);
		fieldTooltip("Distance from the camera that stays sharp, in world units.");
		changed |= resetFloat("Focus range", settings.focusRange, defaults.focusRange, 0.05f, 0.001f, 10000.f);
		fieldTooltip("Distance from the focus over which the blur grows to its largest, in world units.");
		changed |= resetFloat("Bokeh radius", settings.bokehRadius, defaults.bokehRadius, 0.05f, 0.f, 32.f, "%.1f px");
		fieldTooltip("Largest blur radius, in pixels of a frame 1080 pixels high.");
	}
	changed |= resetCheckbox("Motion blur", settings.motionBlur, defaults.motionBlur);
	fieldTooltip("The image blurs along the motion of the camera, in Play only.");
	if (settings.motionBlur) {
		changed |= resetFloat("Shutter", settings.motionBlurIntensity, defaults.motionBlurIntensity, 0.005f, 0.f, 1.f);
		fieldTooltip("Fraction of the frame the shutter stays open: 1 blurs over the whole motion of a frame.");
	}
	changed |= resetCheckbox("Lens flares", settings.lensFlare, defaults.lensFlare);
	fieldTooltip("The lights with a flare strength (Light inspector) flare in the lens: a glow, a halo and ghosts, "
				 "hidden behind the meshes and voxels that cover them.");
	if (settings.lensFlare) {
		changed |= resetFloat("Flare intensity", settings.lensFlareIntensity, defaults.lensFlareIntensity, 0.01f, 0.f,
							  100.f);
		fieldTooltip("Strength of every flare.");
		changed |= resettable("Flare ghosts", settings.lensFlareGhosts, defaults.lensFlareGhosts,
							  [](const char* iId, uint32_t& ioField) -> bool {
								  int ghosts = static_cast<int>(ioField);
								  if (!prop::DragInt(iId, &ghosts, 0.05f, 0, 8))
									  return false;
								  ioField = static_cast<uint32_t>(std::clamp(ghosts, 0, 8));
								  return true;
							  });
		fieldTooltip("Discs along the line from a light through the centre of the image.");
		changed |= resetFloat("Ghost spacing", settings.lensFlareSpacing, defaults.lensFlareSpacing, 0.005f, 0.f, 2.f);
		fieldTooltip("Distance between two ghosts, as a fraction of the line from the centre to the light.");
		changed |= resetFloat("Halo radius", settings.lensFlareHalo, defaults.lensFlareHalo, 0.005f, 0.f, 2.f);
		fieldTooltip("Radius of the ring around the centre of the image, as a fraction of its height.");
		changed |= resetFloat("Glow size", settings.lensFlareSize, defaults.lensFlareSize, 0.002f, 0.f, 1.f);
		fieldTooltip("Size of the glow and streaks at a light, as a fraction of the image height.");
	}
	changed |= resetCheckbox("Anti-aliasing", settings.antiAliasing, defaults.antiAliasing);
	fieldTooltip("The jagged edges of the image are smoothed (FXAA), before the overlays and the HUD.");
	if (settings.antiAliasing) {
		changed |= resetFloat("Edge threshold", settings.antiAliasingThreshold, defaults.antiAliasingThreshold, 0.001f,
							  0.063f, 0.333f, "%.3f");
		fieldTooltip("Contrast under which a pixel is left as it is: lower smooths fainter edges.");
		changed |= resetFloat("Subpixel smoothing", settings.antiAliasingSubpixel, defaults.antiAliasingSubpixel,
							  0.005f, 0.f, 1.f);
		fieldTooltip("Smoothing of the details thinner than a pixel, 0 none to 1 soft.");
	}
	ImGui::TreePop();
	if (changed)
		ioCamera.setPostProcess(settings);
}

// A curve over a normalised time, in a collapsible row of its own.
auto curveRow(const char* iLabel, math::Curve& ioCurve, const char* iTooltip) -> bool {
	if (!ImGui::TreeNodeEx(iLabel, ImGuiTreeNodeFlags_SpanAvailWidth))
		return false;
	fieldTooltip(iTooltip);
	const bool changed = widgets::curveEditor(iLabel, ioCurve, {0.f, 120.f});
	ImGui::TreePop();
	return changed;
}

// A colour gradient, in a collapsible row of its own.
auto gradientRow(const char* iLabel, renderer::ColorGradient& ioGradient, const char* iTooltip) -> bool {
	if (!ImGui::TreeNodeEx(iLabel, ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen))
		return false;
	fieldTooltip(iTooltip);
	const bool changed = widgets::gradientEditor(iLabel, ioGradient);
	ImGui::TreePop();
	return changed;
}

void renderParticlePreview(const ParticleEmitter& iComponent) {
	const auto& system = iComponent.m_slot.system;
	prop::row("Preview", [&](const char* /*iId*/) -> bool {
		const float third = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.f) / 4.f;
		ImGui::BeginDisabled(!system);
		if (system && system->isPlaying()) {
			if (ImGui::Button("Pause", {third, 0.f}))
				system->pause();
		} else if (ImGui::Button("Play", {third, 0.f}) && system) {
			system->play();
		}
		ImGui::SameLine();
		if (ImGui::Button("Restart", {third, 0.f}) && system)
			system->restart();
		ImGui::SameLine();
		if (ImGui::Button("Stop", {third, 0.f}) && system)
			system->stop();
		ImGui::SameLine();
		if (ImGui::Button("Burst", {third, 0.f}) && system)
			system->emit(std::max(iComponent.settings.burst, 10u));
		ImGui::EndDisabled();
		return false;
	});
	fieldTooltip("Play, pause, restart or stop the emitter in the viewport, or spawn a burst; nothing of it is saved.");
	if (system)
		ImGui::TextDisabled("%llu spawned, %u slots, %s", static_cast<unsigned long long>(system->getSpawnedCount()),
							system->getCapacity(), system->isEmitting() ? "emitting" : "not emitting");
}

void renderParticleEmission(renderer::ParticleEmitterSettings& ioSettings) {
	const renderer::ParticleEmitterSettings defaults;
	resetUint("Max Particles", ioSettings.maxParticles, defaults.maxParticles, 1.f, 1, renderer::g_maxParticles);
	fieldTooltip("Largest number of living particles: past it, the oldest is replaced (1024 at most when blended with "
				 "Alpha, the GPU sort).");
	resetFloat("Rate", ioSettings.rate, defaults.rate, 0.1f, 0.f, 100000.f, "%.1f /s");
	fieldTooltip("Particles spawned per second while emitting.");
	resetUint("Burst", ioSettings.burst, defaults.burst, 0.5f, 0, renderer::g_maxParticles);
	fieldTooltip("Particles spawned at once each time the emission starts or loops.");
	resetFloat("Duration", ioSettings.duration, defaults.duration, 0.01f, 0.f, 3600.f, "%.2f s");
	fieldTooltip("Seconds the emission lasts; 0 emits forever.");
	resetCheckbox("Loop", ioSettings.loop, defaults.loop);
	fieldTooltip("Start the emission again at the end of its duration.");
	resetFloat("Lifetime Min", ioSettings.lifetimeMin, defaults.lifetimeMin, 0.01f, 0.001f, 600.f, "%.2f s");
	resetFloat("Lifetime Max", ioSettings.lifetimeMax, defaults.lifetimeMax, 0.01f, 0.001f, 600.f, "%.2f s");
	fieldTooltip("Each particle lives a random time between the two.");
	resettable("Shape", ioSettings.shape, defaults.shape, drawEnum<renderer::ParticleShape>);
	fieldTooltip("Where particles spawn: a point, a sphere, a box, a cone (along +Y) or a circle (2D, the XY plane).");
	resettable("Shape Size", ioSettings.shapeSize, defaults.shapeSize,
			   [](const char* iId, math::vec3& ioField) -> bool {
				   return prop::DragFloat3(iId, &ioField.x(), 0.01f, 0.f, 10000.f);
			   });
	fieldTooltip("Radius in X (sphere, cone, circle) or half extents (box), in the space of the entity.");
	if (ioSettings.shape == renderer::ParticleShape::Cone) {
		resetDegrees("Cone Angle", ioSettings.coneAngle, defaults.coneAngle, 0.f, 180.f);
		fieldTooltip("Half angle of the cone the particles leave in.");
	}
	resetUint("Seed", ioSettings.seed, defaults.seed, 1.f, 0, 1000000);
	fieldTooltip("Seed of the random draws: two emitters with different seeds never look the same.");
}

void renderParticleMotion(renderer::ParticleEmitterSettings& ioSettings) {
	const renderer::ParticleEmitterSettings defaults;
	resetFloat("Speed Min", ioSettings.speedMin, defaults.speedMin, 0.01f, 0.f, 10000.f);
	resetFloat("Speed Max", ioSettings.speedMax, defaults.speedMax, 0.01f, 0.f, 10000.f);
	fieldTooltip("Start speed along the direction of the shape, in units per second.");
	resettable("Velocity", ioSettings.velocity, defaults.velocity, [](const char* iId, math::vec3& ioField) -> bool {
		return prop::DragFloat3(iId, &ioField.x(), 0.01f, -10000.f, 10000.f);
	});
	fieldTooltip("Velocity added to every particle at spawn, in the space of the entity.");
	resettable("Gravity", ioSettings.gravity, defaults.gravity, [](const char* iId, math::vec3& ioField) -> bool {
		return prop::DragFloat3(iId, &ioField.x(), 0.01f, -10000.f, 10000.f);
	});
	fieldTooltip("Acceleration of every particle, in world units per second squared (smoke rises, sparks fall).");
	resetFloat("Drag", ioSettings.drag, defaults.drag, 0.01f, 0.f, 100.f);
	fieldTooltip("Share of the velocity lost per second.");
	if (ioSettings.space == renderer::ParticleSpace::World) {
		resetFloat("Wind Response", ioSettings.windResponse, defaults.windResponse, 0.01f, 0.f, 100.f, "%.2f /s");
		fieldTooltip("How fast the particles take the velocity of the wind of an Atmosphere, per second: 0 ignores "
					 "it, 1 reaches most of it within a second.");
	}
	resetFloat("Spin Min", ioSettings.spinMin, defaults.spinMin, 0.01f, -100.f, 100.f, "%.2f rad/s");
	resetFloat("Spin Max", ioSettings.spinMax, defaults.spinMax, 0.01f, -100.f, 100.f, "%.2f rad/s");
	fieldTooltip("Each particle turns at a random speed between the two.");
	resettable("Space", ioSettings.space, defaults.space, drawEnum<renderer::ParticleSpace>);
	fieldTooltip("World: particles stay where they were spawned when the entity moves; Local: they move with it.");
}

void renderParticleLook(renderer::ParticleEmitterSettings& ioSettings) {
	const renderer::ParticleEmitterSettings defaults;
	resetFloat("Size Min", ioSettings.sizeMin, defaults.sizeMin, 0.005f, 0.f, 1000.f);
	resetFloat("Size Max", ioSettings.sizeMax, defaults.sizeMax, 0.005f, 0.f, 1000.f);
	fieldTooltip("Start size of a particle, in world units.");
	curveRow("Size over Life", ioSettings.sizeOverLife,
			 "Size multiplier over the life of a particle, from its birth (0) to its death (1); empty keeps 1.");
	prop::ColorEdit4("Color", ioSettings.color.data());
	fieldTooltip("Tint of every particle.");
	gradientRow("Color over Life", ioSettings.colorOverLife,
				"Colour and opacity over the life of a particle, multiplying the tint.");
	resetFloat("Emissive", ioSettings.emissive, defaults.emissive, 1.f, 0.f, 1000000.f, "%.0f nits");
	fieldTooltip(
			"Luminance added to the colour, pre-exposed like the lights: with the bloom of the camera the particles "
			"glow (a few thousand nits at night, more under the sun).");
	resetFloat("Soft Distance", ioSettings.softDistance, defaults.softDistance, 0.01f, 0.f, 100.f, "%.2f");
	fieldTooltip("Depth fade: particles within this distance (world units) of the 3D geometry behind them fade out, "
				 "so smoke has no hard edge on the ground; 0 is off. Needs a 3D camera.");
	resettable("Blend", ioSettings.blend, defaults.blend, drawEnum<renderer::ParticleBlend>);
	fieldTooltip("Additive: added to the scene in any order (fire, sparks); Alpha: blended over it, sorted far to near "
				 "on the GPU (smoke, dust).");
	if (ioSettings.blend == renderer::ParticleBlend::Alpha) {
		prop::Checkbox("Lit", &ioSettings.lit);
		fieldTooltip("Light the particles by the sun and the ambient of the 3D scene, their colour as an albedo; off "
					 "draws the colour as it is.");
		prop::Checkbox("Cast Shadows", &ioSettings.castShadows);
		fieldTooltip("Draw the particles into the shadow of the sun, their opacity as a coverage: smoke darkens the "
					 "ground under it.");
	}
	widgets::textureField("Texture", ioSettings.texture);
	fieldTooltip("Texture of a particle; none draws a soft disc.");
}

void renderParticleTrail(renderer::ParticleEmitterSettings& ioSettings) {
	const renderer::ParticleEmitterSettings defaults;
	resetUint("Trail Length", ioSettings.trailLength, defaults.trailLength, 0.1f, 0, renderer::g_maxParticleTrail);
	fieldTooltip("Points of the ribbon each particle leaves behind; 0 draws no trail.");
	if (ioSettings.trailLength == 0)
		return;
	resetFloat("Trail Interval", ioSettings.trailInterval, defaults.trailInterval, 0.001f, 0.001f, 10.f, "%.3f s");
	fieldTooltip("Seconds between two points of a trail: longer trails for the same number of points.");
	resetFloat("Trail Width", ioSettings.trailWidth, defaults.trailWidth, 0.01f, 0.f, 10.f);
	fieldTooltip("Width of the trail at the particle, relative to its size; it tapers to the tail.");
}
}// namespace

namespace detail {
// Font combo (every font found), a drop target for a font file and a preview of the chosen font; a null font is the default.
void fontPicker(shared<data::fonts::Font>& ioFont) {
	if (!app::Application::instanced())
		return;
	auto& fontLib = app::Application::get().getFontLibrary();
	const bool isDefault = !ioFont || ioFont->isDefault();
	const std::string display = isDefault ? "(default)" : ioFont->getName();
	if (prop::BeginCombo("Font", display.c_str())) {
		for (const auto& font: data::fonts::FontLibrary::getFoundFontNames()) {
			if (ImGui::Selectable(font.c_str(), !isDefault && ioFont->getName() == font))
				ioFont = fontLib.getFont(font);
		}
		ImGui::EndCombo();
	}
	std::filesystem::path dropped;
	if (widgets::assetDropTarget(widgets::AssetKind::Font, dropped))
		ioFont = fontLib.getFont(dropped.stem().string());
	if (ioFont && !ioFont->isDefault()) {
		constexpr ImVec2 previewSize{220.f, 44.f};
		if (const auto previewFb = FontPreviewCache::get().request(ioFont); previewFb) {
			if (const auto preview = imTexture(previewFb, 0); preview.has_value())
				ImGui::Image(preview.value(), previewSize, gui::vec(previewFb->getLowerData()),
							 gui::vec(previewFb->getUpperData()));
		} else if (const auto atlas = imTexture(ioFont->getAtlasTexture()); atlas.has_value()) {
			// First-frame fallback: atlas thumbnail until pumpPending() renders the sample-string preview.
			ImGui::Image(atlas.value(), previewSize, {0, 1}, {1, 0});
		}
	}
}
}// namespace detail

void renderProps(Camera& ioComponent) {
	auto& camera = ioComponent.camera;
	prop::Checkbox("Primary", &ioComponent.primary);
	fieldTooltip("Mark this camera as the primary camera. Only one primary camera per scene at runtime.");
	prop::Checkbox("Enabled", &ioComponent.enabled);
	fieldTooltip("Draw the view of this camera. A disabled camera draws no world pass (shadows included), only the "
				 "HUD over a cleared frame: a full-screen map or menu covering the scene.");
	if (prop::BeginCombo("Projection", std::string(magic_enum::enum_name(camera.getProjectionType())).c_str())) {
		for (const SceneCamera::ProjectionType& projType: magic_enum::enum_values<SceneCamera::ProjectionType>()) {
			const bool isSelected = camera.getProjectionType() == projType;
			if (ImGui::Selectable(std::string(magic_enum::enum_name(projType)).c_str(), isSelected))
				camera.setProjectionType(projType);
			if (isSelected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Perspective: 3D with vanishing point. Orthographic: 2D/isometric with parallel projection.");
	if (prop::BeginCombo("Tone mapping", std::string(magic_enum::enum_name(camera.getToneMapping())).c_str())) {
		for (const renderer::ToneMapping& tone: magic_enum::enum_values<renderer::ToneMapping>()) {
			const bool isSelected = camera.getToneMapping() == tone;
			if (ImGui::Selectable(std::string(magic_enum::enum_name(tone)).c_str(), isSelected))
				camera.setToneMapping(tone);
			if (isSelected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	fieldTooltip("Operator mapping the HDR scene colour to the display range. None keeps the colour unchanged; "
				 "PbrNeutral preserves base colours; Aces gives a filmic look.");
	if (camera.getProjectionType() == SceneCamera::ProjectionType::Perspective) {
		float perspectiveVerticalFov = math::degrees(camera.getPerspectiveVerticalFov());
		if (prop::DragFloat("Vertical FOV", &perspectiveVerticalFov))
			camera.setPerspectiveVerticalFov(math::radians(perspectiveVerticalFov));
		fieldTooltip("Vertical field of view in degrees. Typical values: 60-90 degrees.");
		float perspectiveNear = camera.getPerspectiveNearClip();
		if (prop::DragFloat("Near", &perspectiveNear))
			camera.setPerspectiveNearClip(perspectiveNear);
		fieldTooltip("Near clipping plane distance. Objects closer than this are not rendered.");
		float perspectiveFar = camera.getPerspectiveFarClip();
		if (prop::DragFloat("Far", &perspectiveFar))
			camera.setPerspectiveFarClip(perspectiveFar);
		fieldTooltip("Far clipping plane distance. Objects farther than this are not rendered.");
	}
	if (camera.getProjectionType() == SceneCamera::ProjectionType::Orthographic) {
		float orthoSize = camera.getOrthographicSize();
		if (prop::DragFloat("Size", &orthoSize))
			camera.setOrthographicSize(orthoSize);
		fieldTooltip("Vertical half-size of the visible area in world units. Smaller = more zoomed in.");
		float orthoNear = camera.getOrthographicNearClip();
		if (prop::DragFloat("Near", &orthoNear))
			camera.setOrthographicNearClip(orthoNear);
		fieldTooltip("Near clipping plane distance.");
		float orthoFar = camera.getOrthographicFarClip();
		if (prop::DragFloat("Far", &orthoFar))
			camera.setOrthographicFarClip(orthoFar);
		fieldTooltip("Far clipping plane distance.");
		prop::Checkbox("Fixed Aspect Ratio", &ioComponent.fixedAspectRatio);
		fieldTooltip("Lock aspect ratio to prevent distortion when the viewport resizes.");
	}
	float maxAspect = camera.getMaxAspectRatio();
	if (prop::DragFloat("Max Aspect Ratio", &maxAspect, 0.01f, 0.f, 8.f))
		camera.setMaxAspectRatio(maxAspect);
	fieldTooltip("Fair play: a screen wider than this ratio sees the width of the ratio and less height, so no "
				 "screen shows more of the game than another (e.g. 1.78 for 16:9). 0 widens the view with the "
				 "screen.");
	renderPostProcess(camera);
}

void renderProps(SpriteRenderer& ioComponent) {
	prop::ColorEdit4("Color", ioComponent.color.data());
	widgets::textureField("Texture", ioComponent.texture);
	// Tiling: linked by default (same X and Y), checkbox to unlink.
	static bool s_tilingLinked = true;
	prop::Checkbox("Link Tiling X/Y", &s_tilingLinked);
	if (s_tilingLinked) {
		auto uniform = ioComponent.tilingFactor.x();
		if (prop::DragFloat("Tiling Factor", &uniform, 0.1f, 0.0f, 100.0f))
			ioComponent.tilingFactor = {uniform, uniform};
	} else {
		prop::DragFloat2("Tiling Factor", &ioComponent.tilingFactor.x(), 0.1f, 0.0f, 100.0f);
	}
	if (widgets::subHeader("2D Lighting")) {
		resetCheckbox("Lit", ioComponent.lit, true);
		fieldTooltip("Whether the Light 2D entities of the scene light the sprite; an unlit sprite keeps its colour "
					 "(glows, markers).");
		widgets::textureField("Normal Map", ioComponent.normalMap);
		fieldTooltip("Tangent-space normal map (OpenGL convention, green up), sampled like the texture: the 2D lights "
					 "slant on its bumps.");
		resetCheckbox("Cast Shadows", ioComponent.castShadows, false);
		fieldTooltip("The sprite's quad blocks the Light 2D entities casting shadows; the sprite itself stays lit.");
	}
	if (widgets::subHeader("Raycast (billboard)")) {
		fieldTooltip("Optional overrides used only when the entity is rendered through a "
					 "RendererRaycast layer. Leave at defaults to inherit from Transform.");
		prop::DragFloat2("Size", &ioComponent.raycastSize.x(), 0.05f, 0.0f, 16.0f, "%.2f");
		fieldTooltip("World size of the billboard in cells (X = width, Y = height). When either component is 0 "
					 "(default), the renderer falls back to Transform.scale.xy. Use this to keep the editor scale "
					 "small and the first-person size large (or vice-versa).");
		prop::DragFloat("Z Offset", &ioComponent.raycastZOffset, 0.025f, -4.0f, 4.0f, "%.3f");
		fieldTooltip("Vertical offset added to Transform.translation.z when the sprite is drawn in raycast view. "
					 "Positive values raise the sprite (lamps, ceiling decals); negative values lower it (floor "
					 "stains, half-buried props).");
	}
}

void renderProps(AnimatedSpriteRenderer& ioComponent) {
	prop::ColorEdit4("Color", ioComponent.color.data());
	widgets::textureField("Spritesheet", ioComponent.texture);
	if (ioComponent.texture == nullptr)
		widgets::notice("No sprite sheet: the entity draws a plain coloured quad. Drop a texture on the field.");

	const int maxFrame = static_cast<int>(std::max(ioComponent.columns * ioComponent.rows, 1u) - 1);
	int cols = static_cast<int>(ioComponent.columns);
	if (prop::DragInt("Columns", &cols, 1, 1, 256))
		ioComponent.columns = static_cast<uint32_t>(std::max(cols, 1));
	int rows = static_cast<int>(ioComponent.rows);
	if (prop::DragInt("Rows", &rows, 1, 1, 256))
		ioComponent.rows = static_cast<uint32_t>(std::max(rows, 1));
	int first = static_cast<int>(ioComponent.firstFrame);
	if (prop::DragInt("First Frame", &first, 1, 0, maxFrame))
		ioComponent.firstFrame = static_cast<uint32_t>(std::clamp(first, 0, maxFrame));
	int last = static_cast<int>(ioComponent.lastFrame);
	if (prop::DragInt("Last Frame", &last, 1, static_cast<int>(ioComponent.firstFrame), maxFrame))
		ioComponent.lastFrame =
				static_cast<uint32_t>(std::clamp(last, static_cast<int>(ioComponent.firstFrame), maxFrame));
	prop::DragFloat("Frame Duration", &ioComponent.frameDuration, 0.01f, 0.001f, 10.0f, "%.3f s");
	prop::Checkbox("Loop", &ioComponent.loop);
	prop::Checkbox("Lit", &ioComponent.lit);
	fieldTooltip("Lit by the 2D lights; off keeps the sprite as drawn (badges, markers).");
	ImGui::Text("Current Frame: %u", ioComponent.m_currentFrame);
	if (widgets::subHeader("Speed Curve")) {
		fieldTooltip("Optional speed remap. Empty = constant playback speed; non-empty multiplies dt by "
					 "curve.evaluate(progress).");
		widgets::curveEditor("##speedCurve", ioComponent.speedCurve);
	}
	if (widgets::subHeader("Raycast (billboard)")) {
		fieldTooltip("Optional overrides used only when the entity is rendered through a "
					 "RendererRaycast layer. Leave at defaults to inherit from Transform.");
		prop::DragFloat2("Size", &ioComponent.raycastSize.x(), 0.05f, 0.0f, 16.0f, "%.2f");
		fieldTooltip("World size of the billboard in cells (X = width, Y = height). When either component is 0 "
					 "(default), the renderer falls back to Transform.scale.xy.");
		prop::DragFloat("Z Offset", &ioComponent.raycastZOffset, 0.025f, -4.0f, 4.0f, "%.3f");
		fieldTooltip("Vertical offset added to Transform.translation.z when drawn in raycast view. Positive raises, "
					 "negative lowers.");
	}
}

void renderProps(CircleRenderer& ioComponent) {
	prop::ColorEdit4("Color", ioComponent.color.data());
	prop::DragFloat("Thickness", &ioComponent.thickness, 0.025f, 0.0f, 1.0f);
	prop::DragFloat("Fade", &ioComponent.fade, 0.00025f, 0.0f, 1.0f);
}

void renderProps(Light2D& ioComponent) {
	const Light2D defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("A light switched off keeps its settings and stops shining.");
	resettable("Type", ioComponent.type, defaults.type, drawEnum<Light2D::Type>);
	fieldTooltip("Ambient: the same light everywhere (day and night tint; without one the ambient is white). Point: "
				 "radiates from its position. Spot: a point light restricted to a cone along the +X axis of the "
				 "entity.");
	resetColor("Color", ioComponent.color, defaults.color);
	fieldTooltip("Colour of the light, as authored (sRGB).");
	resetFloat("Intensity", ioComponent.intensity, defaults.intensity, 0.01f, 0.f, 100.f);
	fieldTooltip("Multiplier of the colour: 1 lights a sprite with its own colour at the centre of the light.");
	if (ioComponent.type == Light2D::Type::Ambient)
		return;
	resetFloat("Radius", ioComponent.radius, defaults.radius, 0.05f, 0.01f, 10000.f);
	fieldTooltip("Distance where the light reaches zero, in world units.");
	resetFloat("Falloff", ioComponent.falloff, defaults.falloff, 0.01f, 0.1f, 8.f);
	fieldTooltip(
			"Exponent of the fade towards the radius: 1 linear, 2 brighter near the light and softer at the edge.");
	resetFloat("Height", ioComponent.height, defaults.height, 0.01f, 0.f, 100.f);
	fieldTooltip(
			"Height of the light above the sprites: the slant of its light on the normal-mapped sprites and on the "
			"isometric atlases.");
	if (ioComponent.type == Light2D::Type::Spot) {
		constexpr float maxAngle = 179.f;
		if (resetDegrees("Inner Angle", ioComponent.innerAngle, defaults.innerAngle, 0.f, maxAngle))
			ioComponent.outerAngle = std::max(ioComponent.outerAngle, ioComponent.innerAngle);
		fieldTooltip("Half angle of the cone at full intensity, in degrees.");
		if (resetDegrees("Outer Angle", ioComponent.outerAngle, defaults.outerAngle, 0.f, maxAngle))
			ioComponent.innerAngle = std::min(ioComponent.innerAngle, ioComponent.outerAngle);
		fieldTooltip("Half angle of the cone where the light reaches zero, in degrees.");
	}
	resetCheckbox("Cast Shadows", ioComponent.castShadows, defaults.castShadows);
	fieldTooltip(
			"The sprites flagged Cast Shadows block the light (2D layers; the isometric layer has no 2D shadows).");
	if (!ioComponent.castShadows)
		return;
	resetFloat("Shadow Softness", ioComponent.shadowSoftness, defaults.shadowSoftness, 0.01f, 0.f, 4.f);
	fieldTooltip("Width of the penumbra: 0 hard, 1 to 3 soft.");
}

void renderProps(Text& ioComponent) {
	prop::InputTextMultiline("Text String", &ioComponent.text, {0, 70});
	fontPicker(ioComponent.font);

	prop::ColorEdit4("Color", ioComponent.color.data());
	prop::DragFloat("Kerning", &ioComponent.kerning, 0.025f);
	prop::DragFloat("Line Spacing", &ioComponent.lineSpacing, 0.025f);
	prop::DragFloat("Outline Width", &ioComponent.outlineWidth, 0.005f, 0.0f, 1.0f);
	fieldTooltip("Outline around the glyphs, in text heights; 0 draws none.");
	if (ioComponent.outlineWidth > 0.f)
		prop::ColorEdit4("Outline Color", ioComponent.outlineColor.data());
	prop::ColorEdit4("Background", ioComponent.backgroundColor.data());
	fieldTooltip("Box behind the text block; a zero alpha draws none.");
	if (ioComponent.backgroundColor.a() > 0.f) {
		prop::DragFloat("Background Padding", &ioComponent.backgroundPadding, 0.01f, 0.0f, 5.0f);
		fieldTooltip("Margin between the text block and the edge of its background box, in text heights.");
	}
}

void renderProps(BackgroundTexture& ioComponent) {
	constexpr std::array modeNames = {"Background", "Skybox"};
	int modeIndex = static_cast<int>(ioComponent.mode);
	if (prop::Combo("Mode", &modeIndex, std::span<const char* const>{modeNames}))
		ioComponent.mode = static_cast<BackgroundTexture::Mode>(modeIndex);

	if (ioComponent.mode == BackgroundTexture::Mode::Background) {
		constexpr std::array typeNames = {"Solid Color", "Gradient", "Texture"};
		int typeIndex = static_cast<int>(ioComponent.type);
		if (prop::Combo("Type", &typeIndex, std::span<const char* const>{typeNames}))
			ioComponent.type = static_cast<BackgroundTexture::Type>(typeIndex);

		if (ioComponent.type == BackgroundTexture::Type::SolidColor) {
			prop::ColorEdit4("Color", ioComponent.color.data());
		} else if (ioComponent.type == BackgroundTexture::Type::Gradient) {
			prop::ColorEdit4("Bottom Color", ioComponent.color.data());
			prop::ColorEdit4("Top Color", ioComponent.topColor.data());
		} else {
			// Texture mode
			prop::ColorEdit4("Tint", ioComponent.color.data());
			widgets::textureField("Texture", ioComponent.texture);
		}
	} else {
		// Skybox mode
		widgets::textureField("Skybox Texture", ioComponent.texture);
	}
}

void renderProps(Visibility& ioComponent) {
	prop::Checkbox("Game Visible", &ioComponent.gameVisible);
	prop::Checkbox("Editor Visible", &ioComponent.editorVisible);
	prop::Checkbox("Gameplay", &ioComponent.gameplay);
	fieldTooltip("Fair play: the entity matters to the game (cover, occluder, a light whose shadow hides a player). "
				 "No quality setting nor backend budget cuts it: a gameplay light keeps its shadow on every backend.");
}

void renderProps(ParticleEmitter& ioComponent) {
	renderParticlePreview(ioComponent);
	resetCheckbox("Play on Start", ioComponent.playOnStart, true);
	fieldTooltip("Start the emission with the scene in Play; off waits for a script (entity.particles_play).");
	auto& settings = ioComponent.settings;
	if (widgets::subHeader("Emission", true))
		renderParticleEmission(settings);
	if (widgets::subHeader("Motion", true))
		renderParticleMotion(settings);
	if (widgets::subHeader("Look", true))
		renderParticleLook(settings);
	if (widgets::subHeader("Trails"))
		renderParticleTrail(settings);
	if (widgets::subHeader("Smoke")) {
		auto volume = static_cast<uint64_t>(ioComponent.smokeVolume);
		prop::row("Smoke Volume", [&](const char*) -> bool {
			if (scriptEntityPicker(volume, ImGui::GetContentRegionAvail().x)) {
				ioComponent.smokeVolume = core::UUID{volume};
				return true;
			}
			return false;
		});
		fieldTooltip("Entity of a Volume with the Grid source the emitter puffs smoke into while it emits; none for "
					 "no smoke.");
		const ParticleEmitter defaults;
		resetFloat("Smoke Amount", ioComponent.smokeAmount, defaults.smokeAmount, 0.01f, 0.f, 1000.f, "%.2f /s");
		fieldTooltip("Density of smoke puffed per second at the emitter.");
		resetFloat("Smoke Radius", ioComponent.smokeRadius, defaults.smokeRadius, 0.01f, 0.001f, 1000.f);
		fieldTooltip("Radius of a puff of smoke, in world units.");
	}
}

void renderProps(Trail& ioComponent) {
	const Trail defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("Record and draw the trail; off clears it.");
	resetFloat("Lifetime", ioComponent.lifetime, defaults.lifetime, 0.01f, 0.f, 600.f, "%.2f s");
	fieldTooltip("Seconds a point of the trail lives: the length of the trail behind a moving entity.");
	resetFloat("Min Distance", ioComponent.minDistance, defaults.minDistance, 0.005f, 0.f, 1000.f);
	fieldTooltip("Distance the entity moves before a new point is recorded, in world units.");
	resetUint("Max Points", ioComponent.maxPoints, defaults.maxPoints, 0.2f, 2,
			  renderer::RendererParticles::g_maxTrailPoints);
	fieldTooltip("Most points of the trail.");
	resetFloat("Width", ioComponent.width, defaults.width, 0.005f, 0.f, 1000.f);
	fieldTooltip("Width of the trail at a width multiplier of 1, in world units.");
	curveRow("Width over Length", ioComponent.widthOverLength,
			 "Width multiplier from the entity (0) to the tail (1); empty tapers from 1 to 0.");
	prop::ColorEdit4("Color", ioComponent.color.data());
	fieldTooltip("Tint of the trail.");
	gradientRow("Color over Length", ioComponent.colorOverLength,
				"Colour from the entity (0) to the tail (1), multiplying the tint; empty fades from opaque to clear.");
	resetFloat("Emissive", ioComponent.emissive, defaults.emissive, 1.f, 0.f, 1000000.f, "%.0f nits");
	fieldTooltip("Luminance added to the colour: with the bloom of the camera the trail glows.");
	resettable("Blend", ioComponent.blend, defaults.blend, drawEnum<renderer::ParticleBlend>);
	fieldTooltip("Additive: added to the scene; Alpha: blended over it.");
}

namespace {
// Points of the inspected polyline picked in its list (one polyline at a time).
struct PolylineSelection {
	const Polyline* owner = nullptr;
	std::vector<size_t> points;
	[[nodiscard]] auto contains(const size_t iIndex) const -> bool {
		return std::ranges::find(points, iIndex) != points.end();
	}
};

auto polylineSelection() -> PolylineSelection& {
	static PolylineSelection sSelection;
	return sSelection;
}

void renderPolylineTools(Polyline& ioComponent, PolylineSelection& ioSelection) {
	static math::vec3 sOffset{0.f, 0.f, 0.f};
	prop::DragFloat3("Offset", sOffset.data(), 0.05f, 0.f, 0.f, "%.2f");
	fieldTooltip("Translation applied by Move: to the selected points, or to every point when none is selected.");
	if (ImGui::Button(ioSelection.points.empty() ? "Move All" : "Move Selected", {-FLT_MIN, 0.f})) {
		const math::vec3d offset{static_cast<double>(sOffset.x()), static_cast<double>(sOffset.y()),
								 static_cast<double>(sOffset.z())};
		for (size_t index = 0; index < ioComponent.points.size(); ++index)
			if (ioSelection.points.empty() || ioSelection.contains(index))
				ioComponent.points[index] += offset;
	}
	ImGui::BeginDisabled(ioSelection.points.empty());
	if (ImGui::Button("Delete Selected", {-FLT_MIN, 0.f})) {
		std::vector<math::vec3d> kept;
		kept.reserve(ioComponent.points.size());
		for (size_t index = 0; index < ioComponent.points.size(); ++index)
			if (!ioSelection.contains(index))
				kept.push_back(ioComponent.points[index]);
		ioComponent.points = std::move(kept);
		ioSelection.points.clear();
	}
	ImGui::EndDisabled();
	if (ImGui::Button("Clear", {-FLT_MIN, 0.f})) {
		ioComponent.points.clear();
		ioSelection.points.clear();
	}
	static float sRadius = 5.f;
	static uint32_t sCount = 64;
	if (widgets::subHeader("Ring")) {
		prop::DragFloat("Radius", &sRadius, 0.1f, 0.f, 1.e9f, "%.2f");
		std::ignore = resetUint("Points", sCount, 64, 1.f, 3, 4096);
		if (ImGui::Button("Make Ring", {-FLT_MIN, 0.f})) {
			ioComponent.points.resize(sCount);
			for (uint32_t index = 0; index < sCount; ++index) {
				const double angle = 2.0 * std::numbers::pi * static_cast<double>(index) / static_cast<double>(sCount);
				ioComponent.points[index] = {static_cast<double>(sRadius) * std::cos(angle), 0.0,
											 static_cast<double>(sRadius) * std::sin(angle)};
			}
			ioComponent.closed = true;
			ioSelection.points.clear();
		}
		fieldTooltip("Replace the points by a closed ring around the origin of the space, in the XZ plane.");
	}
}
}// namespace

void renderProps(Polyline& ioComponent) {
	const Polyline defaults;
	resetCheckbox("Enabled", ioComponent.enabled, defaults.enabled);
	fieldTooltip("Draw the line.");
	enumCombo("Space", ioComponent.space);
	fieldTooltip("World: the points are world positions (double precision), the transform of the entity is ignored. "
				 "Local: the points are relative to the entity and follow it.");
	resetCheckbox("Closed", ioComponent.closed, defaults.closed);
	fieldTooltip("Join the last point to the first one.");
	prop::ColorEdit4("Color", ioComponent.color.data());
	fieldTooltip("Colour of the line; its alpha blends it over the scene.");
	resetFloat("Width", ioComponent.width, defaults.width, 0.005f, 0.f, 1.e6f);
	fieldTooltip("Width of the ribbon drawn by a 3D layer: world units, or pixels with Screen Width. A 2D layer draws "
				 "the line one pixel wide.");
	resetCheckbox("Screen Width", ioComponent.screenWidth, defaults.screenWidth);
	fieldTooltip("Keep the width on screen, in pixels, whatever the distance of the line.");
	resetFloat("Dash Length", ioComponent.dashLength, defaults.dashLength, 0.1f, 0.f, 1.e9f);
	fieldTooltip("Length of a dash, in the unit of the width; 0 draws a solid line. A 2D layer draws it solid.");
	if (ioComponent.dashLength > 0.f) {
		resetFloat("Gap Length", ioComponent.gapLength, defaults.gapLength, 0.1f, 0.f, 1.e9f);
		fieldTooltip("Length of the gap between two dashes, in the unit of the width.");
	}
	resetFloat("Emissive", ioComponent.emissive, defaults.emissive, 1.f, 0.f, 1000000.f, "%.0f nits");
	fieldTooltip("Luminance added to the colour: with the bloom of the camera the line glows.");
	auto& selection = polylineSelection();
	if (selection.owner != &ioComponent) {
		selection.owner = &ioComponent;
		selection.points.clear();
	}
	std::erase_if(selection.points, [&](const size_t iIndex) -> bool { return iIndex >= ioComponent.points.size(); });
	if (!widgets::subHeader(std::format("Points ({})###points", ioComponent.points.size()).c_str(), true))
		return;
	std::optional<size_t> removed;
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(ioComponent.points.size()));
	while (clipper.Step()) {
		for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
			const auto index = static_cast<size_t>(row);
			ImGui::PushID(row);
			if (ImGui::Selectable(std::format("Point {}", index).c_str(), selection.contains(index),
								  ImGuiSelectableFlags_AllowOverlap,
								  {ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.f})) {
				if (!ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift)
					selection.points.clear();
				if (const auto found = std::ranges::find(selection.points, index); found != selection.points.end())
					selection.points.erase(found);
				else
					selection.points.push_back(index);
			}
			ImGui::SameLine();
			if (removeButton("Delete the point"))
				removed = index;
			prop::InputDouble3("Position", &ioComponent.points[index].x());
			ImGui::PopID();
		}
	}
	if (removed) {
		eraseAt(ioComponent.points, removed);
		selection.points.clear();
	}
	if (ImGui::Button("Add Point", {-FLT_MIN, 0.f})) {
		const math::vec3d next = ioComponent.points.empty() ? math::vec3d{0.0, 0.0, 0.0}
															: ioComponent.points.back() + math::vec3d{1.0, 0.0, 0.0};
		ioComponent.points.push_back(next);
	}
	fieldTooltip(
			"Append a point one unit after the last one. Click a point to select it, Ctrl+click to select several; "
			"scripts rewrite the points at run time (polyline.set_point).");
	renderPolylineTools(ioComponent, selection);
}

}// namespace owl::gui::component
