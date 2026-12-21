/**
 * @file SkyBlendSystem.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "EngineSystems.h"

#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Planet.h"

#include <algorithm>

namespace owl::scene::systems {

void updateSkyBlend(Scene& ioScene, [[maybe_unused]] const SystemContext& iContext) {
	float blend = 1.f;
	if (const Entity camera = ioScene.getPrimaryCamera(); camera) {
		const math::vec3d eye = ioScene.getEntityWorldPosition(camera);
		for (const auto [handle, planet]: ioScene.view<component::Planet>().each()) {
			const auto settings = planet.settings.clamped();
			if (settings.skyFadeEnd <= 0.f)
				continue;
			const double altitude =
					(eye - ioScene.getEntityWorldPosition(Entity{handle, &ioScene})).norm() - settings.radius;
			const double span = static_cast<double>(settings.skyFadeEnd - settings.skyFadeStart);
			const double t = std::clamp((altitude - static_cast<double>(settings.skyFadeStart)) / span, 0.0, 1.0);
			blend = std::min(blend, static_cast<float>(t * t * (3.0 - 2.0 * t)));
		}
	}
	ioScene.setSkyBlend(blend);
}

}// namespace owl::scene::systems
