/**
 * @file Camera.cpp
 * @author Silmaen
 * @date 1/28/25
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/SerializerImpl.h"
#include "scene/component/Camera.h"

namespace owl::scene::component {

namespace {

template<typename T>
void readInto(const core::YamlNode& iNode, const char* iKey, T& oValue) {
	if (const auto value = iNode[iKey]; value && value.isScalar())
		oValue = value.as<T>();
}

void writePostProcess(core::YamlEmitter& iOut, const renderer::PostProcessSettings& iSettings) {
	iOut << core::yaml::Key << "postProcess" << core::yaml::Value << core::yaml::BeginMap;
	iOut << core::yaml::Key << "ev100" << core::yaml::Value << iSettings.ev100;
	iOut << core::yaml::Key << "autoExposure" << core::yaml::Value << iSettings.autoExposure;
	iOut << core::yaml::Key << "autoExposureMin" << core::yaml::Value << iSettings.autoExposureMin;
	iOut << core::yaml::Key << "autoExposureMax" << core::yaml::Value << iSettings.autoExposureMax;
	iOut << core::yaml::Key << "autoExposureSpeed" << core::yaml::Value << iSettings.autoExposureSpeed;
	iOut << core::yaml::Key << "exposure" << core::yaml::Value << iSettings.exposure;
	iOut << core::yaml::Key << "bloom" << core::yaml::Value << iSettings.bloom;
	iOut << core::yaml::Key << "bloomThreshold" << core::yaml::Value << iSettings.bloomThreshold;
	iOut << core::yaml::Key << "bloomKnee" << core::yaml::Value << iSettings.bloomKnee;
	iOut << core::yaml::Key << "bloomIntensity" << core::yaml::Value << iSettings.bloomIntensity;
	iOut << core::yaml::Key << "bloomScatter" << core::yaml::Value << iSettings.bloomScatter;
	iOut << core::yaml::Key << "vignette" << core::yaml::Value << iSettings.vignette;
	iOut << core::yaml::Key << "vignetteIntensity" << core::yaml::Value << iSettings.vignetteIntensity;
	iOut << core::yaml::Key << "vignetteSmoothness" << core::yaml::Value << iSettings.vignetteSmoothness;
	iOut << core::yaml::Key << "vignetteColor" << core::yaml::Value << core::yaml::Flow << core::yaml::BeginSeq
		 << iSettings.vignetteColor.x() << iSettings.vignetteColor.y() << iSettings.vignetteColor.z()
		 << core::yaml::EndSeq;
	iOut << core::yaml::Key << "lut" << core::yaml::Value << iSettings.lut;
	iOut << core::yaml::Key << "lutContribution" << core::yaml::Value << iSettings.lutContribution;
	iOut << core::yaml::Key << "chromaticAberration" << core::yaml::Value << iSettings.chromaticAberration;
	iOut << core::yaml::Key << "chromaticAberrationIntensity" << core::yaml::Value
		 << iSettings.chromaticAberrationIntensity;
	iOut << core::yaml::Key << "filmGrain" << core::yaml::Value << iSettings.filmGrain;
	iOut << core::yaml::Key << "filmGrainIntensity" << core::yaml::Value << iSettings.filmGrainIntensity;
	iOut << core::yaml::Key << "filmGrainSize" << core::yaml::Value << iSettings.filmGrainSize;
	iOut << core::yaml::Key << "depthOfField" << core::yaml::Value << iSettings.depthOfField;
	iOut << core::yaml::Key << "focusDistance" << core::yaml::Value << iSettings.focusDistance;
	iOut << core::yaml::Key << "focusRange" << core::yaml::Value << iSettings.focusRange;
	iOut << core::yaml::Key << "bokehRadius" << core::yaml::Value << iSettings.bokehRadius;
	iOut << core::yaml::Key << "motionBlur" << core::yaml::Value << iSettings.motionBlur;
	iOut << core::yaml::Key << "motionBlurIntensity" << core::yaml::Value << iSettings.motionBlurIntensity;
	iOut << core::yaml::Key << "lensFlare" << core::yaml::Value << iSettings.lensFlare;
	iOut << core::yaml::Key << "lensFlareIntensity" << core::yaml::Value << iSettings.lensFlareIntensity;
	iOut << core::yaml::Key << "lensFlareGhosts" << core::yaml::Value << iSettings.lensFlareGhosts;
	iOut << core::yaml::Key << "lensFlareSpacing" << core::yaml::Value << iSettings.lensFlareSpacing;
	iOut << core::yaml::Key << "lensFlareHalo" << core::yaml::Value << iSettings.lensFlareHalo;
	iOut << core::yaml::Key << "lensFlareSize" << core::yaml::Value << iSettings.lensFlareSize;
	iOut << core::yaml::Key << "antiAliasing" << core::yaml::Value << iSettings.antiAliasing;
	iOut << core::yaml::Key << "antiAliasingThreshold" << core::yaml::Value << iSettings.antiAliasingThreshold;
	iOut << core::yaml::Key << "antiAliasingSubpixel" << core::yaml::Value << iSettings.antiAliasingSubpixel;
	iOut << core::yaml::EndMap;
}

auto readPostProcess(const core::YamlNode& iNode) -> renderer::PostProcessSettings {
	renderer::PostProcessSettings settings;
	if (!iNode || !iNode.isMap())
		return settings;
	readInto(iNode, "ev100", settings.ev100);
	readInto(iNode, "autoExposure", settings.autoExposure);
	readInto(iNode, "autoExposureMin", settings.autoExposureMin);
	readInto(iNode, "autoExposureMax", settings.autoExposureMax);
	readInto(iNode, "autoExposureSpeed", settings.autoExposureSpeed);
	readInto(iNode, "exposure", settings.exposure);
	readInto(iNode, "bloom", settings.bloom);
	readInto(iNode, "bloomThreshold", settings.bloomThreshold);
	readInto(iNode, "bloomKnee", settings.bloomKnee);
	readInto(iNode, "bloomIntensity", settings.bloomIntensity);
	readInto(iNode, "bloomScatter", settings.bloomScatter);
	readInto(iNode, "vignette", settings.vignette);
	readInto(iNode, "vignetteIntensity", settings.vignetteIntensity);
	readInto(iNode, "vignetteSmoothness", settings.vignetteSmoothness);
	if (const auto color = iNode["vignetteColor"]; color && color.isSequence() && color.size() == 3)
		settings.vignetteColor = {color[0].as<float>(), color[1].as<float>(), color[2].as<float>()};
	readInto(iNode, "lut", settings.lut);
	readInto(iNode, "lutContribution", settings.lutContribution);
	readInto(iNode, "chromaticAberration", settings.chromaticAberration);
	readInto(iNode, "chromaticAberrationIntensity", settings.chromaticAberrationIntensity);
	readInto(iNode, "filmGrain", settings.filmGrain);
	readInto(iNode, "filmGrainIntensity", settings.filmGrainIntensity);
	readInto(iNode, "filmGrainSize", settings.filmGrainSize);
	readInto(iNode, "depthOfField", settings.depthOfField);
	readInto(iNode, "focusDistance", settings.focusDistance);
	readInto(iNode, "focusRange", settings.focusRange);
	readInto(iNode, "bokehRadius", settings.bokehRadius);
	readInto(iNode, "motionBlur", settings.motionBlur);
	readInto(iNode, "motionBlurIntensity", settings.motionBlurIntensity);
	readInto(iNode, "lensFlare", settings.lensFlare);
	readInto(iNode, "lensFlareIntensity", settings.lensFlareIntensity);
	readInto(iNode, "lensFlareGhosts", settings.lensFlareGhosts);
	readInto(iNode, "lensFlareSpacing", settings.lensFlareSpacing);
	readInto(iNode, "lensFlareHalo", settings.lensFlareHalo);
	readInto(iNode, "lensFlareSize", settings.lensFlareSize);
	readInto(iNode, "antiAliasing", settings.antiAliasing);
	readInto(iNode, "antiAliasingThreshold", settings.antiAliasingThreshold);
	readInto(iNode, "antiAliasingSubpixel", settings.antiAliasingSubpixel);
	return settings;
}

}// namespace

void Camera::serialize(const core::Serializer& iOut) const {
	iOut.getImpl()->emitter << core::yaml::Key << key();
	iOut.getImpl()->emitter << core::yaml::BeginMap;// CameraComponent
	iOut.getImpl()->emitter << core::yaml::Key << "camera" << core::yaml::Value;
	iOut.getImpl()->emitter << core::yaml::BeginMap;// Camera
	iOut.getImpl()->emitter << core::yaml::Key << "projectionType" << core::yaml::Value
							<< std::string(magic_enum::enum_name(camera.getProjectionType()));
	iOut.getImpl()->emitter << core::yaml::Key << "toneMapping" << core::yaml::Value
							<< std::string(magic_enum::enum_name(camera.getToneMapping()));
	iOut.getImpl()->emitter << core::yaml::Key << "perspectiveFOV" << core::yaml::Value
							<< camera.getPerspectiveVerticalFov();
	iOut.getImpl()->emitter << core::yaml::Key << "perspectiveNear" << core::yaml::Value
							<< camera.getPerspectiveNearClip();
	iOut.getImpl()->emitter << core::yaml::Key << "perspectiveFar" << core::yaml::Value
							<< camera.getPerspectiveFarClip();
	iOut.getImpl()->emitter << core::yaml::Key << "orthographicSize" << core::yaml::Value
							<< camera.getOrthographicSize();
	iOut.getImpl()->emitter << core::yaml::Key << "orthographicNear" << core::yaml::Value
							<< camera.getOrthographicNearClip();
	iOut.getImpl()->emitter << core::yaml::Key << "orthographicFar" << core::yaml::Value
							<< camera.getOrthographicFarClip();
	if (camera.getMaxAspectRatio() > 0.f)
		iOut.getImpl()->emitter << core::yaml::Key << "maxAspectRatio" << core::yaml::Value
								<< camera.getMaxAspectRatio();
	writePostProcess(iOut.getImpl()->emitter, camera.getPostProcess());
	iOut.getImpl()->emitter << core::yaml::EndMap;// Camera
	iOut.getImpl()->emitter << core::yaml::Key << "primary" << core::yaml::Value << primary;
	iOut.getImpl()->emitter << core::yaml::Key << "fixedAspectRatio" << core::yaml::Value << fixedAspectRatio;
	if (!enabled)
		iOut.getImpl()->emitter << core::yaml::Key << "enabled" << core::yaml::Value << enabled;
	iOut.getImpl()->emitter << core::yaml::EndMap;// Camera
}

void Camera::deserialize(const core::Serializer& iNode) {
	auto cameraProps = iNode.getImpl()->node["camera"];
	const auto projType =
			magic_enum::enum_cast<SceneCamera::ProjectionType>(cameraProps["projectionType"].as<std::string>());
	if (projType.has_value())
		camera.setProjectionType(projType.value());
	renderer::ToneMapping toneMapping = renderer::ToneMapping::None;
	if (const auto toneNode = cameraProps["toneMapping"]; toneNode && toneNode.isScalar()) {
		if (const auto parsed = magic_enum::enum_cast<renderer::ToneMapping>(toneNode.as<std::string>());
			parsed.has_value())
			toneMapping = parsed.value();
	}
	camera.setToneMapping(toneMapping);
	camera.setPostProcess(readPostProcess(cameraProps["postProcess"]));
	camera.setPerspectiveVerticalFov(cameraProps["perspectiveFOV"].as<float>());
	camera.setPerspectiveNearClip(cameraProps["perspectiveNear"].as<float>());
	camera.setPerspectiveFarClip(cameraProps["perspectiveFar"].as<float>());

	camera.setOrthographicSize(cameraProps["orthographicSize"].as<float>());
	camera.setOrthographicNearClip(cameraProps["orthographicNear"].as<float>());
	camera.setOrthographicFarClip(cameraProps["orthographicFar"].as<float>());
	camera.setMaxAspectRatio(cameraProps["maxAspectRatio"] ? cameraProps["maxAspectRatio"].as<float>() : 0.f);

	primary = iNode.getImpl()->node["primary"].as<bool>();
	fixedAspectRatio = iNode.getImpl()->node["fixedAspectRatio"].as<bool>();
	enabled = iNode.getImpl()->node["enabled"].as<bool>(true);
}

}// namespace owl::scene::component
