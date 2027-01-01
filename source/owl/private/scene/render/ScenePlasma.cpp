/**
 * @file ScenePlasma.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "SceneRenderer.h"

#include "math/Frustum.h"
#include "math/linAlgebra.h"
#include "physics/PhysicCommand.h"
#include "renderer/ClipSpace.h"
#include "renderer/MeshCache.h"
#include "renderer/PlasmaPass.h"
#include "renderer/Renderer.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace owl::scene::render {

namespace {

// Strength under which a glow is not drawn.
constexpr float g_faintest = 1e-3f;

auto turn(const math::mat4& iWorld, const math::vec3& iDirection) -> math::vec3 {
	const math::vec4 turned = iWorld * math::vec4{iDirection.x(), iDirection.y(), iDirection.z(), 0.f};
	return {turned.x(), turned.y(), turned.z()};
}

// Velocity of a craft: that of its orbit on rails, else of its body.
auto velocityOf(const Scene& iScene, const Entity& iEntity) -> math::vec3d {
	if (iEntity.hasComponent<component::Orbit>()) {
		const auto& orbit = iEntity.getComponent<component::Orbit>();
		if (orbit.enabled && orbit.m_placed)
			return orbit.m_velocity;
	}
	if (iScene.getPhysicsWorld() == nullptr)
		return {0.0, 0.0, 0.0};
	const math::vec3f velocity = physics::PhysicCommand::getVelocity3D(iEntity);
	return {static_cast<double>(velocity.x()), static_cast<double>(velocity.y()), static_cast<double>(velocity.z())};
}

}// namespace

auto SceneRenderer::getPlasmaWind(const Entity& iEntity, const component::PlasmaGlow& iGlow) const -> PlasmaWind {
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	PlasmaWind wind{.along = turn(drawnWorld(iEntity)(), iGlow.heading) * -1.f, .strength = iGlow.strength};
	if (!iGlow.automatic || (editorMode && iGlow.preview))
		return wind;
	wind.strength = 0.f;
	if (editorMode)
		return wind;
	const math::vec3d place = m_scene.getEntityWorldPosition(iEntity);
	const auto air = physics::PhysicCommand::getAtmosphereAt(m_scene, place);
	if (!air)
		return wind;
	const math::vec3d past = physics::PhysicCommand::getWindAt(m_scene, place) - velocityOf(m_scene, iEntity);
	const double speed = past.norm();
	wind.strength = iGlow.strengthIn(air->density, speed);
	if (wind.strength > 0.f && speed > 0.0)
		wind.along = {static_cast<float>(past.x() / speed), static_cast<float>(past.y() / speed),
					  static_cast<float>(past.z() / speed)};
	return wind;
}

auto SceneRenderer::getCraftBounds(const entt::entity iRoot, const math::mat4& iAxes) -> std::optional<math::box3f> {
	std::optional<math::box3f> bounds;
	const float bend = getBendReach(iRoot);
	const math::vec3 reach{bend, bend, bend};
	const auto add = [&](const entt::entity iHandle, const renderer::MeshResource& iMesh) -> void {
		const auto& geometry = iMesh.getGeometry();
		const math::box3f placed = math::transformBox(iAxes * drawnWorld(Entity{iHandle, &m_scene})(),
													  {geometry.boundsMin, geometry.boundsMax});
		const math::box3f box{placed.min() - reach, placed.max() + reach};
		if (!bounds) {
			bounds = box;
			return;
		}
		for (size_t axis = 0; axis < 3; ++axis) {
			bounds->min()[axis] = std::min(bounds->min()[axis], box.min()[axis]);
			bounds->max()[axis] = std::max(bounds->max()[axis], box.max()[axis]);
		}
	};
	if (const auto merged = m_mergedAssemblies.find(iRoot);
		merged != m_mergedAssemblies.end() && merged->second.ready && merged->second.mesh) {
		if (!merged->second.parts.empty())
			add(iRoot, *merged->second.mesh);
		for (const auto& member: merged->second.members)
			if (!member.merged && member.visible && member.mesh != nullptr)
				add(member.handle, *member.mesh);
		return bounds;
	}
	const auto& registry = m_scene.m_registry;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	m_plasmaStack.assign(1, iRoot);
	while (!m_plasmaStack.empty()) {
		const auto handle = m_plasmaStack.back();
		m_plasmaStack.pop_back();
		const auto* meshRenderer = registry.try_get<component::MeshRenderer>(handle);
		if (meshRenderer != nullptr && meshRenderer->mesh &&
			m_scene.isEffectivelyVisible(Entity{handle, &m_scene}, editorMode))
			add(handle, *meshRenderer->mesh);
		const auto* hierarchy = registry.try_get<component::Hierarchy>(handle);
		if (hierarchy == nullptr)
			continue;
		for (const auto& child: hierarchy->childrenIds)
			if (const Entity entity = m_scene.findEntityByUUID(child); entity)
				m_plasmaStack.push_back(static_cast<entt::entity>(entity));
	}
	return bounds;
}

void SceneRenderer::selectPlasmas() {
	m_plasmas.clear();
	const auto view = m_scene.m_registry.view<const component::PlasmaGlow>();
	if (view.empty() || mp_renderCamera == nullptr ||
		std::ranges::none_of(rendering().getRenderStack().getLayers(), [](const auto& iLayer) -> bool {
			return std::string_view{iLayer->getTypeKey()} == "RendererMesh";
		}))
		return;
	const bool editorMode = m_scene.status == Scene::Status::Editing;
	const math::mat4 toClip =
			mp_renderCamera->getProjection() * renderer::cameraRelativeView(mp_renderCamera->getView());
	const math::mat4 camera = inverse(mp_renderCamera->getView());
	const math::vec3 eye{camera(0, 3), camera(1, 3), camera(2, 3)};
	for (const auto handle: view) {
		const auto& glow = view.get<const component::PlasmaGlow>(handle);
		const Entity entity{handle, &m_scene};
		if (!glow.enabled || !m_scene.isEffectivelyVisible(entity, editorMode))
			continue;
		PlasmaWind wind = getPlasmaWind(entity, glow);
		// A warm-up draws the glows of the scene before the first of them shows: its pipelines are then ready.
		if (!m_warmingUp && wind.strength < g_faintest)
			continue;
		if (wind.along.normSq() < 1e-12f)
			wind.along = {0.f, 0.f, 1.f};
		PlasmaDraw draw{.handle = handle, .glow = &glow, .strength = wind.strength};
		draw.flow = renderer::makePlasmaFlow(wind.along, drawnWorld(entity)());
		const auto bounds = getCraftBounds(handle, draw.flow.getAxes());
		if (!bounds)
			continue;
		draw.flow.place(*bounds);
		if (!m_warmingUp && !renderer::coverOfBox(toClip * inverse(draw.flow.toFlow(eye)), draw.flow.getBox(glow.look)))
			continue;
		draw.weight = wind.strength * draw.flow.size / std::max((draw.flow.origin - eye).norm(), draw.flow.size);
		m_plasmas.push_back(draw);
	}
	std::ranges::sort(m_plasmas,
					  [](const PlasmaDraw& iA, const PlasmaDraw& iB) -> bool { return iA.weight > iB.weight; });
	if (m_plasmas.size() > renderer::g_maxPlasmas)
		m_plasmas.resize(renderer::g_maxPlasmas);
}

void SceneRenderer::recordPlasmaPasses(renderer::RenderGraph& ioGraph) {
	using Graph = renderer::RenderGraph;
	OWL_PROFILE_FUNCTION()

	selectPlasmas();
	m_scene.m_cullingStats.plasmaGlows = static_cast<uint32_t>(m_plasmas.size());
	if (m_plasmas.empty())
		return;
	if (!rendering().getPlasma().prepare()) {
		m_plasmas.clear();
		return;
	}
	const math::vec2ui mapSize{renderer::PlasmaPass::g_mapSize, renderer::PlasmaPass::g_mapSize};
	for (size_t index = 0; index < m_plasmas.size(); ++index) {
		auto& draw = m_plasmas[index];
		draw.depth = ioGraph.createTarget("plasma depth", Graph::TargetFormat::Depth, mapSize);
		draw.rows = ioGraph.createTarget("plasma rows", Graph::TargetFormat::Linear, mapSize);
		draw.shape = ioGraph.createTarget("plasma shape", Graph::TargetFormat::Linear, mapSize);
		ioGraph.addPass(
				"plasma depth", [&draw](Graph::PassBuilder& ioBuilder) -> void { ioBuilder.write(draw.depth); },
				[this, index](const Graph::PassContext&) -> void {
					const renderer::Camera camera = m_plasmas[index].flow.getCamera();
					m_meshFilterRoot = m_plasmas[index].handle;
					m_flowPass = true;
					renderShadowCasters(camera, true);
					m_flowPass = false;
					m_meshFilterRoot = entt::null;
				});
		ioGraph.addPass(
				"plasma rows",
				[&draw](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(draw.depth);
					ioBuilder.write(draw.rows);
				},
				[this, index](const Graph::PassContext& iContext) -> void {
					const auto& drawn = m_plasmas[index];
					rendering().getPlasma().gather(iContext.getTexture(drawn.depth), drawn.flow);
				});
		ioGraph.addPass(
				"plasma shape",
				[&draw](Graph::PassBuilder& ioBuilder) -> void {
					ioBuilder.read(draw.rows);
					ioBuilder.write(draw.shape);
				},
				[this, index](const Graph::PassContext& iContext) -> void {
					const auto& drawn = m_plasmas[index];
					rendering().getPlasma().spread(iContext.getTexture(drawn.rows), drawn.flow);
				});
	}
}

auto SceneRenderer::drawsMergesOf(const entt::entity iRoot) const -> bool {
	if (iRoot == entt::null)
		return true;
	// A part of a merge is drawn alone: the merge holds the rest of its assembly.
	return m_flowPass && (!isMergedPart(iRoot) || m_mergedAssemblies.contains(iRoot));
}

}// namespace owl::scene::render
