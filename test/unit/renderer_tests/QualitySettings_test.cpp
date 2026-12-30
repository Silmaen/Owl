/**
 * @file QualitySettings_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <array>
#include <core/Log.h>
#include <math/matrices.h>
#include <renderer/ColorEncoder.h>
#include <renderer/ParticleSystem.h>
#include <renderer/QualitySettings.h>
#include <renderer/Renderer.h>

#include <cstdint>
#include <limits>

using namespace owl;
using namespace owl::renderer;

TEST(QualitySettings, HighIsTheEngineDefault) {
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::High), QualitySettings{});
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::Custom), QualitySettings{});
	EXPECT_EQ(QualitySettings{}.getPreset(), QualityPreset::High);
}

TEST(QualitySettings, EveryPresetIsFoundAgainByItsValues) {
	for (const auto preset: {QualityPreset::Low, QualityPreset::Medium, QualityPreset::High, QualityPreset::Ultra}) {
		const auto quality = QualitySettings::fromPreset(preset);
		EXPECT_EQ(quality.getPreset(), preset);
		EXPECT_EQ(QualitySettings::parsePreset(QualitySettings::presetName(preset)), preset);
	}
	auto custom = QualitySettings::fromPreset(QualityPreset::Medium);
	custom.particleScale = 0.1f;
	EXPECT_EQ(custom.getPreset(), QualityPreset::Custom);
	EXPECT_EQ(QualitySettings::parsePreset("ULTRA"), QualityPreset::Ultra);
	EXPECT_FALSE(QualitySettings::parsePreset("potato").has_value());
}

TEST(QualitySettings, ThePresetsLeaveTheTemporalAntiAliasingAlone) {
	for (const auto preset: {QualityPreset::Low, QualityPreset::Medium, QualityPreset::High, QualityPreset::Ultra})
		EXPECT_FALSE(QualitySettings::fromPreset(preset).temporalAntiAliasing);
	auto temporal = QualitySettings::fromPreset(QualityPreset::Ultra);
	temporal.temporalAntiAliasing = true;
	EXPECT_EQ(temporal.getPreset(), QualityPreset::Ultra);
	const auto merged = QualitySettings::withPresetValues(QualitySettings::fromPreset(QualityPreset::Low), temporal);
	EXPECT_TRUE(merged.temporalAntiAliasing);
	EXPECT_EQ(merged.getPreset(), QualityPreset::Low);
	EXPECT_FLOAT_EQ(merged.renderScale, 0.5f);
}

TEST(QualitySettings, ValuesAreClampedIntoTheirRanges) {
	const auto clamped = QualitySettings{.renderScale = 9.f,
										 .shadowScale = 0.f,
										 .maxCascades = 0,
										 .lodBias = 99.f,
										 .msaaSamples = 5,
										 .particleScale = -1.f,
										 .textureScale = 0.f,
										 .volumeSteps = 1000,
										 .cloudScale = 0.f}
								 .clamped();
	EXPECT_FLOAT_EQ(clamped.renderScale, 1.f);
	EXPECT_FLOAT_EQ(clamped.shadowScale, 0.25f);
	EXPECT_EQ(clamped.maxCascades, 1u);
	EXPECT_FLOAT_EQ(clamped.lodBias, 4.f);
	EXPECT_EQ(clamped.msaaSamples, 4u);
	EXPECT_FLOAT_EQ(clamped.particleScale, 0.f);
	EXPECT_FLOAT_EQ(clamped.textureScale, 0.25f);
	EXPECT_EQ(clamped.volumeSteps, 256u);
	EXPECT_LT(QualitySettings::fromPreset(QualityPreset::Low).volumeSteps, QualitySettings{}.volumeSteps);
	EXPECT_GT(QualitySettings::fromPreset(QualityPreset::Ultra).volumeSteps, QualitySettings{}.volumeSteps);
	EXPECT_FLOAT_EQ(clamped.cloudScale, 0.25f);
	EXPECT_FLOAT_EQ(QualitySettings{.cloudScale = 3.f}.clamped().cloudScale, 1.f);
	EXPECT_FLOAT_EQ(QualitySettings{.impostorScreenSize = -1.f}.clamped().impostorScreenSize, 0.f);
	EXPECT_FLOAT_EQ(QualitySettings{.impostorScreenSize = 2.f}.clamped().impostorScreenSize, 1.f);
	EXPECT_LT(QualitySettings::fromPreset(QualityPreset::Low).cloudScale, QualitySettings{}.cloudScale);
	EXPECT_FLOAT_EQ(QualitySettings::fromPreset(QualityPreset::Ultra).cloudScale, 1.f);
}

TEST(QualitySettings, AnisotropyIsAPowerOfTwoUpToSixteen) {
	EXPECT_EQ(QualitySettings{}.anisotropy, 16u);
	EXPECT_EQ(QualitySettings{.anisotropy = 0}.clamped().anisotropy, 1u);
	EXPECT_EQ(QualitySettings{.anisotropy = 3}.clamped().anisotropy, 2u);
	EXPECT_EQ(QualitySettings{.anisotropy = 12}.clamped().anisotropy, 8u);
	EXPECT_EQ(QualitySettings{.anisotropy = 64}.clamped().anisotropy, 16u);
	EXPECT_LT(QualitySettings::fromPreset(QualityPreset::Low).anisotropy,
			  QualitySettings::fromPreset(QualityPreset::Medium).anisotropy);
	EXPECT_EQ(QualitySettings{.anisotropy = 4}.getPreset(), QualityPreset::Custom);
}

TEST(QualitySettings, TheShadowScaleStaysWithinTheMapSizes) {
	const QualitySettings low = QualitySettings::fromPreset(QualityPreset::Low);
	const QualitySettings ultra = QualitySettings::fromPreset(QualityPreset::Ultra);
	EXPECT_EQ(low.scaledShadowResolution(1024), 256u);
	EXPECT_EQ(low.scaledShadowResolution(256), 256u);
	EXPECT_EQ(QualitySettings{}.scaledShadowResolution(1024), 1024u);
	EXPECT_EQ(ultra.scaledShadowResolution(1024), 2048u);
	EXPECT_EQ(ultra.scaledShadowResolution(4096), 4096u);
}

TEST(QualitySettings, TheTextureScaleIsRoundedToWholeMipLevels) {
	EXPECT_EQ(QualitySettings{}.textureSkipLevels(), 0u);
	EXPECT_EQ(QualitySettings{.textureScale = 0.5f}.textureSkipLevels(), 1u);
	EXPECT_EQ(QualitySettings{.textureScale = 0.25f}.textureSkipLevels(), 2u);
	EXPECT_EQ(QualitySettings{.textureScale = 0.7f}.textureSkipLevels(), 1u);
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::Low).textureSkipLevels(), 1u);
}

TEST(QualitySettings, TheLodBiasMakesMeshesLookSmallerOrLarger) {
	EXPECT_FLOAT_EQ(QualitySettings{}.biasedScreenSize(0.2f), 0.2f);
	EXPECT_FLOAT_EQ(QualitySettings{.lodBias = 1.f}.biasedScreenSize(0.2f), 0.1f);
	EXPECT_FLOAT_EQ(QualitySettings{.lodBias = -1.f}.biasedScreenSize(0.2f), 0.4f);
}

TEST(QualitySettings, TheDynamicResolutionHoldsAClampedTargetOutsideThePresets) {
	EXPECT_FALSE(QualitySettings{}.dynamicResolution);
	EXPECT_FLOAT_EQ(QualitySettings{.targetFrameMs = 1.f}.clamped().targetFrameMs, 4.f);
	EXPECT_FLOAT_EQ(QualitySettings{.targetFrameMs = 500.f}.clamped().targetFrameMs, 100.f);
	auto dynamic = QualitySettings::fromPreset(QualityPreset::Medium);
	dynamic.dynamicResolution = true;
	dynamic.targetFrameMs = 33.f;
	EXPECT_EQ(dynamic.getPreset(), QualityPreset::Medium);
	const auto merged = QualitySettings::withPresetValues(QualitySettings::fromPreset(QualityPreset::Ultra), dynamic);
	EXPECT_TRUE(merged.dynamicResolution);
	EXPECT_FLOAT_EQ(merged.targetFrameMs, 33.f);
}

TEST(QualitySettings, TheDynamicResolutionLeavesTheRenderScaleWithoutGpuTimings) {
	core::Log::init(core::Log::Level::Off);
	{
		Renderer renderer{gpu::RenderAPI::Type::Null};
		renderer.getDevice().init();
		renderer.setQuality({.renderScale = 0.7f, .dynamicResolution = true});
		// The null backend times no frame: the render scale of the settings stays.
		EXPECT_FLOAT_EQ(renderer.getQuality().renderScale, 0.7f);
		renderer.updateDynamicResolution();
		EXPECT_FLOAT_EQ(renderer.getQuality().renderScale, 0.7f);
		renderer.setQuality({.renderScale = 0.7f});
		EXPECT_FLOAT_EQ(renderer.getQuality().renderScale, 0.7f);
	}
	core::Log::invalidate();
}

TEST(QualitySettings, TheRendererKeepsTheQualityItIsGiven) {
	core::Log::init(core::Log::Level::Off);
	{
		Renderer renderer{gpu::RenderAPI::Type::Null};
		EXPECT_EQ(renderer.getQuality(), QualitySettings{});
		renderer.setQuality({.shadowScale = 8.f});
		EXPECT_FLOAT_EQ(renderer.getQuality().shadowScale, 2.f);
	}
	core::Log::invalidate();
}

TEST(QualitySettings, TheLiquidDetailGivesTheLightsAndTheReflections) {
	const std::array<std::array<uint32_t, 2>, 4> expected{{{0, 0}, {4, 0}, {8, 24}, {16, 48}}};
	for (uint32_t detail = 0; detail < 4; ++detail) {
		const QualitySettings quality{.liquidDetail = detail};
		EXPECT_EQ(quality.getLiquidLightCount(), expected[detail][0]);
		EXPECT_EQ(quality.getLiquidReflectionSteps(), expected[detail][1]);
	}
	EXPECT_EQ(QualitySettings{.liquidDetail = 9}.clamped().liquidDetail, 3u);
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::Low).liquidDetail, 0u);
}

TEST(QualitySettings, TheParticleScaleScalesTheEmission) {
	ParticleEmitterSettings settings;
	settings.rate = 100.f;
	settings.lifetimeMin = settings.lifetimeMax = 100.f;
	settings.maxParticles = 4096;
	const auto alive = [&settings](const float iScale) -> uint32_t {
		ParticleSystem system{ParticleSystem::Path::Cpu};
		system.setEmissionScale(iScale);
		system.play();
		system.advance(settings, 1.f, math::identity<float, 4>());
		return system.getAliveCount();
	};
	const uint32_t full = alive(1.f);
	EXPECT_NEAR(static_cast<float>(full), 100.f, 3.f);
	EXPECT_NEAR(static_cast<float>(alive(0.5f)), 50.f, 3.f);
	EXPECT_EQ(alive(0.f), 0u);
}

TEST(DisplayAdjust, BrightnessAndGammaShapeTheToneMappedColour) {
	const DisplayAdjust neutral;
	EXPECT_FLOAT_EQ(neutral.apply(0.25f), 0.25f);
	EXPECT_FLOAT_EQ((DisplayAdjust{.brightness = 2.f, .gamma = 1.f}.apply(0.25f)), 0.5f);
	EXPECT_FLOAT_EQ((DisplayAdjust{.brightness = 2.f, .gamma = 1.f}.apply(0.75f)), 1.f);
	EXPECT_FLOAT_EQ((DisplayAdjust{.brightness = 1.f, .gamma = 2.f}.apply(0.25f)), 0.5f);
	EXPECT_LT((DisplayAdjust{.brightness = 1.f, .gamma = 0.5f}.apply(0.5f)), 0.5f);
	const auto clamped = DisplayAdjust{.brightness = 9.f, .gamma = std::numeric_limits<float>::quiet_NaN()}.clamped();
	EXPECT_FLOAT_EQ(clamped.brightness, 2.f);
	EXPECT_FLOAT_EQ(clamped.gamma, 1.f);
}
