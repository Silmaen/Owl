/**
 * @file SoundHelper.cpp
 * @author Silmaen
 * @date 08/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "sound/SoundHelper.h"

#include "app/EngineContext.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/SoundSource.h"
#include "scene/component/Transform.h"
#include "sound/SoundSystem.h"

#include <cstdint>
#include <optional>
#include <string>

namespace owl::sound {

auto SoundHelper::playEntitySound(const scene::Entity& iEntity) -> SoundHandle {
	if (!iEntity || !iEntity.hasComponent<scene::component::SoundSource>())
		return invalidSoundHandle;

	auto& [soundComp] = iEntity.getComponent<scene::component::SoundSource>();
	if (soundComp.soundAsset.empty())
		return invalidSoundHandle;

	const auto* scene = iEntity.getScene();
	auto* engine = scene != nullptr ? scene->getEngineContext() : nullptr;
	if (engine == nullptr)
		return invalidSoundHandle;
	auto& audio = engine->getSound();
	if (audio.getState() != SoundSystem::State::Running && audio.getState() != SoundSystem::State::Error)
		return invalidSoundHandle;

	math::vec3f position{0, 0, 0};
	if (soundComp.spatial && iEntity.hasComponent<scene::component::Transform>()) {
		const auto wt = scene->getWorldTransform(iEntity);
		position = {wt.translation().x(), wt.translation().y(), wt.translation().z()};
	}

	const PlayParams params{.volume = soundComp.volume,
							.pitch = soundComp.pitch,
							.loop = soundComp.loop,
							.spatial = soundComp.spatial,
							.position = position,
							.velocity = {0.f, 0.f, 0.f},
							.maxDistance = soundComp.maxDistance,
							.rolloff = soundComp.rolloff,
							.bus = soundComp.category,
							.filter = soundComp.filter};
	soundComp.runtimeHandle = audio.playAsset(soundComp.soundAsset, params);
	return soundComp.runtimeHandle;
}

void SoundHelper::stopEntitySound(const scene::Entity& iEntity) {
	if (!iEntity || !iEntity.hasComponent<scene::component::SoundSource>())
		return;
	if (auto& [soundComp] = iEntity.getComponent<scene::component::SoundSource>();
		soundComp.runtimeHandle != invalidSoundHandle) {
		if (const auto* scene = iEntity.getScene(); scene != nullptr && scene->getEngineContext() != nullptr)
			scene->getEngineContext()->getSound().stop(soundComp.runtimeHandle);
		soundComp.runtimeHandle = invalidSoundHandle;
	}
}

}// namespace owl::sound
