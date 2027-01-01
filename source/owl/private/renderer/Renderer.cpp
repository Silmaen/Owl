/**
 * @file Renderer.cpp
 * @author Silmaen
 * @date 08/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer.h"

#include "data/assets/AssetReference.h"
#include "renderer/AntiAliasing.h"
#include "renderer/BackgroundRenderer.h"
#include "renderer/ColorEncoder.h"
#include "renderer/ColorVision.h"
#include "renderer/DecalPass.h"
#include "renderer/LensFlare.h"
#include "renderer/OutlinePass.h"
#include "renderer/PixelArt.h"
#include "renderer/PlasmaPass.h"
#include "renderer/PostProcess.h"
#include "renderer/ReflectionProbes.h"
#include "renderer/Renderer2D.h"
#include "renderer/Renderer2DLayer.h"
#include "renderer/Renderer3D.h"
#include "renderer/RendererIsometric.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererMesh.h"
#include "renderer/RendererMeshLayer.h"
#include "renderer/RendererParticles.h"
#include "renderer/RendererParticlesLayer.h"
#include "renderer/RendererPlanet.h"
#include "renderer/RendererPlanetLayer.h"
#include "renderer/RendererRaycast.h"
#include "renderer/RendererRaycastLayer.h"
#include "renderer/RendererTilemap.h"
#include "renderer/RendererVoxel.h"
#include "renderer/RendererVoxelLayer.h"
#include "renderer/TemporalAntiAliasing.h"
#include "renderer/VolumePass.h"

#include <cstdint>
#include <format>
#include <string>
#include <tuple>

namespace owl::renderer {

Renderer::Renderer(const gpu::RenderAPI::Type iType)
	: mp_device{mkUniq<gpu::RenderDevice>(iType)}, mp_sceneData{mkUniq<SceneData>()},
	  mp_textureLibrary{mkUniq<TextureLibrary>(
			  [this](const std::filesystem::path& iFile) -> shared<gpu::Texture2D> {
				  return gpu::Texture2D::create(*mp_device, iFile);
			  },
			  [this](const gpu::Texture2D::Specification& iSpec) -> shared<gpu::Texture2D> {
				  return gpu::Texture2D::create(*mp_device, iSpec);
			  })},
	  m_renderGraph{*mp_device}, mp_renderer2D{mkUniq<Renderer2D>(*this)}, mp_renderer3D{mkUniq<Renderer3D>(*this)},
	  mp_mesh{mkUniq<RendererMesh>(*this)}, mp_isometric{mkUniq<RendererIsometric>(*this)},
	  mp_tilemap{mkUniq<RendererTilemap>(*this)}, mp_raycast{mkUniq<RendererRaycast>(*this)},
	  mp_particles{mkUniq<RendererParticles>(*this)}, mp_planet{mkUniq<RendererPlanet>(*this)},
	  mp_background{mkUniq<BackgroundRenderer>(*this)}, mp_postProcess{mkUniq<PostProcess>(*this)},
	  mp_lensFlare{mkUniq<LensFlare>(*this)}, mp_reflectionProbes{mkUniq<ReflectionProbes>(*this)},
	  mp_colorEncoder{mkUniq<ColorEncoder>(*this)}, mp_colorVision{mkUniq<ColorVision>(*this)},
	  mp_antiAliasing{mkUniq<AntiAliasing>(*this)}, mp_temporalAntiAliasing{mkUniq<TemporalAntiAliasing>(*this)},
	  mp_outline{mkUniq<OutlinePass>(*this)}, mp_pixelArt{mkUniq<PixelArtPass>(*this)},
	  mp_decal{mkUniq<DecalPass>(*this)}, mp_volume{mkUniq<VolumePass>(*this)}, mp_plasma{mkUniq<PlasmaPass>(*this)},
	  mp_voxel{mkUniq<RendererVoxel>(*this)} {}

Renderer::~Renderer() {
	if (m_internalState == State::Running)
		shutdown();
}

void Renderer::init() {
	OWL_PROFILE_FUNCTION()

	initContext();
	if (m_internalState == State::Error)
		return;
	initShaders();
}

void Renderer::initContext() {
	OWL_PROFILE_FUNCTION()

	m_internalState = State::Created;

	mp_device->init();
	if (mp_device->getState() != gpu::RenderAPI::State::Ready) {
		m_internalState = State::Error;
		return;
	}
	mp_device->setSamplerAnisotropy(m_quality.anisotropy);
}

void Renderer::setQuality(const QualitySettings& iQuality) {
	m_quality = iQuality.clamped();
	// The dynamic resolution keeps its scale across a change of the other values; without GPU timings it cannot step.
	if (m_quality.dynamicResolution && mp_device && mp_device->hasGpuTimestamps())
		m_quality.renderScale = m_dynamicResolution.getScale();
	else
		m_dynamicResolution.reset();
	if (mp_device)
		mp_device->setSamplerAnisotropy(m_quality.anisotropy);
}

void Renderer::initShaders(const ShaderProgressCallback& iProgress, const RendererSet& iRenderers) {
	OWL_PROFILE_FUNCTION()

	m_rendererSet = iRenderers;
	if (iProgress)
		iProgress(0, 5, "renderer2D (quad, circle, line, text)");
	mp_renderer2D->init();

	if (iProgress)
		iProgress(4, 5, "background");
	mp_background->init();
	mp_colorEncoder->init();
	mp_colorVision->init();
	mp_antiAliasing->init();
	mp_temporalAntiAliasing->init();
	mp_outline->init();
	mp_pixelArt->init();
	mp_decal->init();
	mp_volume->init();
	mp_postProcess->init();
	mp_lensFlare->init();
	mp_particles->init();

	if (iRenderers.raycast)
		mp_raycast->init();
	mp_tilemap->init();
	if (iRenderers.isometric)
		mp_isometric->init();
	if (iRenderers.renderer3D) {
		mp_renderer3D->init();
		mp_mesh->init();
		mp_reflectionProbes->init();
		mp_planet->init();
	}

	Renderer2DLayer::registerWithFactory();
	RendererParticlesLayer::registerWithFactory();
	if (iRenderers.raycast)
		RendererRaycastLayer::registerWithFactory();
	if (iRenderers.renderer3D) {
		RendererVoxelLayer::registerWithFactory();
		RendererMeshLayer::registerWithFactory();
		RendererPlanetLayer::registerWithFactory();
	}
	if (iRenderers.isometric)
		RendererIsometricLayer::registerWithFactory();

	m_internalState = State::Running;
}

auto Renderer::getRendererSet() const -> const RendererSet& { return m_rendererSet; }

void Renderer::updateDynamicResolution() {
	if (!m_quality.dynamicResolution || !mp_device)
		return;
	if (!m_dynamicTimestamps) {
		if (!mp_device->hasGpuTimestamps())
			return;
		mp_device->setGpuTimestampsEnabled(true);
		m_dynamicTimestamps = true;
	}
	const auto timing = mp_device->getLastGpuFrameTiming();
	if (!timing.has_value() || timing->frameId == m_dynamicFrame)
		return;
	m_dynamicFrame = timing->frameId;
	if (m_dynamicResolution.update(timing->busyMs, m_quality.targetFrameMs))
		m_quality.renderScale = m_dynamicResolution.getScale();
}

void Renderer::shutdown() {
	// A 3D family started by an earlier set is stopped too: the current set may not hold it.
	if (m_rendererSet.renderer3D || mp_renderer3D->isReady()) {
		mp_planet->shutdown();
		mp_reflectionProbes->shutdown();
		mp_mesh->shutdown();
		mp_renderer3D->shutdown();
	}
	mp_isometric->shutdown();
	mp_tilemap->shutdown();
	mp_raycast->shutdown();
	m_renderGraph.releasePool();
	mp_particles->shutdown();
	mp_lensFlare->shutdown();
	mp_postProcess->shutdown();
	mp_plasma->shutdown();
	mp_volume->shutdown();
	mp_decal->shutdown();
	mp_pixelArt->shutdown();
	mp_outline->shutdown();
	mp_temporalAntiAliasing->shutdown();
	mp_antiAliasing->shutdown();
	mp_colorVision->shutdown();
	mp_colorEncoder->shutdown();
	mp_background->shutdown();
	mp_renderer2D->shutdown();
	reset();
	m_internalState = State::Stopped;
}

void Renderer::reset() {
	m_internalState = State::Created;
	mp_device->getShaderLibrary().clear();
	mp_textureLibrary->clear();
	m_renderStack = RenderStack{};
}

void Renderer::setRenderStack(RenderStack iStack) { m_renderStack = std::move(iStack); }

void Renderer::swapRenderStack(RenderStack& ioStack) { std::swap(m_renderStack, ioStack); }

auto Renderer::getRenderStack() const -> const RenderStack& { return m_renderStack; }

auto Renderer::getRenderGraph() -> RenderGraph& { return m_renderGraph; }

void Renderer::beginScene(const Camera& iCamera) { mp_sceneData->viewProjectionMatrix = iCamera.getViewProjection(); }

void Renderer::endScene() {}

void Renderer::onWindowResized(const uint32_t iWidth, const uint32_t iHeight) {
	mp_device->setViewport(0, 0, iWidth, iHeight);
}

auto Renderer::getShaderLibrary() -> ShaderLibrary& { return mp_device->getShaderLibrary(); }

auto Renderer::getTextureLibrary() -> TextureLibrary& { return *mp_textureLibrary; }

auto Renderer::getTexture(const std::string& iReference) -> shared<gpu::Texture2D> {
	if (iReference.empty())
		return nullptr;
	if (const auto found = m_textureReferences.find(iReference); found != m_textureReferences.end())
		return found->second;
	const auto serialized = data::assets::fromTextureReference(iReference);
	auto texture = mp_textureLibrary->exists(serialized)
						   ? mp_textureLibrary->get(serialized)
						   : gpu::Texture2D::createFromSerializedForDeserialize(*this, iReference);
	// Without an application the loader leaves the library alone: keep the texture there too.
	if (texture && !mp_textureLibrary->exists(serialized))
		mp_textureLibrary->add(serialized, texture);
	m_textureReferences.emplace(iReference, texture);
	return texture;
}

auto Renderer::getRuntimeTextureReference(const std::string& iName) -> std::string {
	return std::format("runtime://{}", iName);
}

void Renderer::setRuntimeTexture(const std::string& iName, shared<gpu::Texture2D> iTexture) {
	const auto reference = getRuntimeTextureReference(iName);
	std::ignore = mp_textureLibrary->remove(reference);
	if (iTexture) {
		iTexture->setRuntimeReference(reference);
		mp_textureLibrary->add(reference, iTexture);
	}
	m_textureReferences.erase(reference);
}

}// namespace owl::renderer
