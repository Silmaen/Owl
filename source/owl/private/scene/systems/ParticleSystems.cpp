/**
 * @file ParticleSystems.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "EngineSystems.h"

#include "math/linAlgebra.h"
#include "physics/PhysicCommand.h"
#include "renderer/Renderer.h"
#include "renderer/RendererParticles.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Atmosphere.h"
#include "scene/component/ParticleEmitter.h"
#include "scene/component/Trail.h"
#include "scene/component/Transform.h"
#include "scene/component/Volume.h"

namespace owl::scene::systems {

void updateParticles(Scene& ioScene, const SystemContext& iContext) {
	advanceEffects(ioScene, iContext.timeStep.getSeconds(), false);
}

namespace {

auto toFloat(const math::vec3d& iValue) -> math::vec3 {
	return math::vec3{static_cast<float>(iValue.x()), static_cast<float>(iValue.y()), static_cast<float>(iValue.z())};
}

void puffSmoke(Scene& ioScene, const Entity& iEmitter, const component::ParticleEmitter& iSettings,
			   const float iSeconds) {
	if (iSettings.smokeVolume == core::UUID{0} || !iSettings.m_slot.system || !iSettings.m_slot.system->isEmitting())
		return;
	auto target = ioScene.findEntityByUUID(iSettings.smokeVolume);
	if (!target || !target.hasComponent<component::Volume>())
		return;
	const float scale = ioScene.getRenderer() != nullptr ? ioScene.getRenderer()->getQuality().particleScale : 1.f;
	target.getComponent<component::Volume>().injectAt(ioScene.getWorldTransform(target)(),
													  ioScene.getWorldTransform(iEmitter).translation(),
													  iSettings.smokeRadius, iSettings.smokeAmount * iSeconds * scale);
}

void advanceVolumes(Scene& ioScene, const float iSeconds, const bool iWindy) {
	for (const auto view = ioScene.view<component::Volume, component::Transform>(); const auto handle: view) {
		auto& volume = view.get<component::Volume>(handle);
		const Entity entity{handle, &ioScene};
		math::vec3 wind{0.f, 0.f, 0.f};
		math::vec3 localWind{0.f, 0.f, 0.f};
		if (iWindy && volume.windDrift > 0.f) {
			wind = toFloat(physics::PhysicCommand::getWindAt(ioScene, ioScene.getEntityWorldPosition(entity)));
			const math::vec4 local =
					inverse(ioScene.getWorldTransform(entity)()) * math::vec4{wind.x(), wind.y(), wind.z(), 0.f};
			localWind = math::vec3{local.x(), local.y(), local.z()};
		}
		volume.advance(localWind, wind, iSeconds);
	}
}

}// namespace

void advanceEffects(Scene& ioScene, const float iSeconds, const bool iEditorMode) {
	OWL_PROFILE_FUNCTION()

	const bool windy = !ioScene.view<component::Atmosphere>().empty();
	for (const auto view = ioScene.view<component::ParticleEmitter, component::Transform>(); const auto handle: view) {
		auto& emitter = view.get<component::ParticleEmitter>(handle);
		auto& system = emitter.m_slot.system;
		if (!system) {
			if (auto* engineRenderer = ioScene.getRenderer(); engineRenderer != nullptr)
				system = engineRenderer->getParticles().createSystem();
			else
				system = mkShared<renderer::ParticleSystem>();
			if (iEditorMode || emitter.playOnStart)
				system->play();
		}
		const Entity entity{handle, &ioScene};
		if (const auto* engineRenderer = ioScene.getRenderer(); engineRenderer != nullptr)
			system->setEmissionScale(engineRenderer->getQuality().particleScale);
		if (windy && emitter.settings.windResponse > 0.f && emitter.settings.space == renderer::ParticleSpace::World) {
			system->setWind(
					toFloat(physics::PhysicCommand::getWindAt(ioScene, ioScene.getEntityWorldPosition(entity))));
		}
		system->advance(emitter.settings, iSeconds, ioScene.getWorldTransform(entity)());
		puffSmoke(ioScene, entity, emitter, iSeconds);
	}
	advanceVolumes(ioScene, iSeconds, windy);
	for (const auto view = ioScene.view<component::Trail, component::Transform>(); const auto handle: view) {
		const Entity entity{handle, &ioScene};
		view.get<component::Trail>(handle).record(ioScene.getWorldTransform(entity).translation(), iSeconds);
	}
}

}// namespace owl::scene::systems
