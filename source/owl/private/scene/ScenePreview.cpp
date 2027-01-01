/**
 * @file ScenePreview.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/ScenePreview.h"

#include "app/EngineContext.h"
#include "data/assets/AssetSearchPaths.h"
#include "renderer/MeshCache.h"
#include "renderer/RenderLayer.h"
#include "renderer/RenderStack.h"
#include "renderer/Renderer.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/Scene.h"
#include "scene/component/components.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace owl::scene {

namespace {

// Distance between two rigs along X, and where the first one sits: far from the world.
constexpr float g_rigSpacing = 2000.f;
constexpr math::vec3 g_rigOrigin{0.f, 50000.f, 0.f};

auto rigTag(const std::string& iTargetName) -> std::string { return std::format("Preview:{}", iTargetName); }

auto findByTag(Scene& iScene, const std::string& iTag) -> Entity {
	for (const auto view = iScene.view<component::Tag>(); const auto handle: view) {
		if (view.get<component::Tag>(handle).tag == iTag)
			return Entity{handle, &iScene};
	}
	return {};
}

auto isPrefab(const std::filesystem::path& iPath) -> bool { return iPath.extension() == ".owlprefab"; }

// World bounds of the meshes of a subtree.
struct Bounds {
	math::vec3 low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
				   std::numeric_limits<float>::max()};
	math::vec3 high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
					std::numeric_limits<float>::lowest()};
	bool any{false};
};

void growBounds(Scene& ioScene, const Entity& iRoot, Bounds& ioBounds) {
	for (const auto view = ioScene.view<component::MeshRenderer>(); const auto handle: view) {
		if (!ioScene.isInSubtree(handle, static_cast<entt::entity>(iRoot)))
			continue;
		const Entity entity{handle, &ioScene};
		const auto& renderer = view.get<component::MeshRenderer>(handle);
		auto resource = renderer.mesh;
		if (!resource && !renderer.meshPath.empty() && ioScene.getEngineContext() != nullptr)
			resource = ioScene.getEngineContext()->getMeshCache().get(renderer.meshPath);
		if (!resource)
			continue;
		const auto& geometry = resource->getGeometry();
		const math::mat4 world = ioScene.getWorldTransform(entity)();
		for (uint32_t corner = 0; corner < 8; ++corner) {
			const math::vec4 local{(corner & 1u) != 0 ? geometry.boundsMax.x() : geometry.boundsMin.x(),
								   (corner & 2u) != 0 ? geometry.boundsMax.y() : geometry.boundsMin.y(),
								   (corner & 4u) != 0 ? geometry.boundsMax.z() : geometry.boundsMin.z(), 1.f};
			const math::vec4 moved = world * local;
			ioBounds.low = {std::min(ioBounds.low.x(), moved.x()), std::min(ioBounds.low.y(), moved.y()),
							std::min(ioBounds.low.z(), moved.z())};
			ioBounds.high = {std::max(ioBounds.high.x(), moved.x()), std::max(ioBounds.high.y(), moved.y()),
							 std::max(ioBounds.high.z(), moved.z())};
			ioBounds.any = true;
		}
	}
}

// The source a rig shows: the mesh or the prefab hanging from its pivot.
auto sourceOf(Scene& iScene, const Entity& iPivot) -> std::string {
	const auto& children = iPivot.getComponent<component::Hierarchy>().childrenIds;
	if (children.empty())
		return {};
	const auto child = iScene.findEntityByUUID(children.front());
	if (!child)
		return {};
	if (child.hasComponent<component::PrefabLink>())
		return child.getComponent<component::PrefabLink>().prefabAssetPath;
	if (child.hasComponent<component::MeshRenderer>())
		return child.getComponent<component::MeshRenderer>().meshPath.generic_string();
	return {};
}

// Slot of the first rig no pivot uses: the rigs sit along X, slot `n` at `g_rigOrigin.x + n * g_rigSpacing`.
auto freeRigSlot(Scene& iScene) -> int64_t {
	std::vector<int64_t> used;
	for (const auto view = iScene.view<component::Tag>(); const auto handle: view) {
		const auto& tag = view.get<component::Tag>(handle).tag;
		if (!tag.starts_with("Preview:") || tag.ends_with(":camera") || tag.ends_with(":light"))
			continue;
		const float x = Entity{handle, &iScene}.getComponent<component::Transform>().transform.translation().x();
		used.push_back(std::llround((x - g_rigOrigin.x()) / g_rigSpacing));
	}
	int64_t slot = 0;
	while (std::ranges::find(used, slot) != used.end()) ++slot;
	return slot;
}

// Whether something under the model changes by itself each frame, so its image cannot stay still.
template<typename Component>
auto isAnimatedIn(Scene& iScene, const Entity& iRoot) -> bool {
	const auto view = iScene.view<Component>();
	return std::ranges::any_of(view, [&iScene, &iRoot](const entt::entity iHandle) -> bool {
		return iScene.isInSubtree(iHandle, static_cast<entt::entity>(iRoot));
	});
}

auto movesByItself(Scene& iScene, const Entity& iRoot) -> bool {
	return isAnimatedIn<component::Animator>(iScene, iRoot) ||
		   isAnimatedIn<component::AnimatedSpriteRenderer>(iScene, iRoot) ||
		   isAnimatedIn<component::ParticleEmitter>(iScene, iRoot) ||
		   isAnimatedIn<component::LuaScript>(iScene, iRoot) || isAnimatedIn<component::NativeScript>(iScene, iRoot) ||
		   isAnimatedIn<component::Spin>(iScene, iRoot) || isAnimatedIn<component::Oscillator>(iScene, iRoot) ||
		   isAnimatedIn<component::Orbit>(iScene, iRoot) || isAnimatedIn<component::Drift>(iScene, iRoot) ||
		   isAnimatedIn<component::LightFlicker>(iScene, iRoot) ||
		   isAnimatedIn<component::SequencePlayer>(iScene, iRoot) || isAnimatedIn<component::Trail>(iScene, iRoot);
}

// Put the untagged meshes of a model on the first mesh layer: the default layer of a 2D game draws no mesh.
void placeOnMeshLayer(Scene& ioScene, const Entity& iModel) {
	const auto* const renderer = ioScene.getRenderer();
	if (renderer == nullptr)
		return;
	const auto& layers = renderer->getRenderStack().getLayers();
	const auto layer = std::ranges::find_if(layers, [](const auto& iLayer) -> bool {
		return std::string_view{iLayer->getTypeKey()} == "RendererMesh";
	});
	if (layer == layers.end())
		return;
	std::vector<entt::entity> meshes;
	for (const auto view = ioScene.view<component::MeshRenderer>(); const auto handle: view) {
		if (ioScene.isInSubtree(handle, static_cast<entt::entity>(iModel)) &&
			!Entity{handle, &ioScene}.hasComponent<component::RendererTag>())
			meshes.push_back(handle);
	}
	for (const auto handle: meshes)
		Entity{handle, &ioScene}.addComponent<component::RendererTag>().rendererName = (*layer)->getName();
}

void destroyRig(Scene& ioScene, const std::string& iTargetName) {
	for (const auto& suffix: {std::string{}, std::string{":camera"}, std::string{":light"}}) {
		if (auto entity = findByTag(ioScene, rigTag(iTargetName) + suffix); entity)
			ioScene.destroyEntityWithChildren(entity);
	}
}

}// namespace

auto hasPreview(Scene& ioScene, const std::string& iTargetName) -> bool {
	return static_cast<bool>(findByTag(ioScene, rigTag(iTargetName)));
}

auto removePreview(Scene& ioScene, const std::string& iTargetName) -> bool {
	const bool had = hasPreview(ioScene, iTargetName);
	destroyRig(ioScene, iTargetName);
	return had;
}

auto renderPreview(Scene& ioScene, const PreviewSettings& iSettings) -> bool {
	if (iSettings.targetName.empty() || iSettings.source.empty()) {
		OWL_CORE_WARN("ScenePreview: A preview needs a target name and a source.")
		return false;
	}
	const std::string source = iSettings.source.generic_string();
	if (auto pivot = findByTag(ioScene, rigTag(iSettings.targetName)); pivot) {
		auto camera = findByTag(ioScene, rigTag(iSettings.targetName) + ":camera");
		const bool same = camera && camera.getComponent<component::RenderTarget>().size == iSettings.size &&
						  sourceOf(ioScene, pivot) == source;
		if (same) {
			auto& rotation = pivot.getComponent<component::Transform>().transform.rotation();
			const math::vec3 wanted{iSettings.pitch, iSettings.yaw, 0.f};
			if (rotation != wanted) {
				rotation = wanted;
				camera.getComponent<component::RenderTarget>().requestUpdate();
			}
			return true;
		}
		destroyRig(ioScene, iSettings.targetName);
	}
	if (!isPrefab(iSettings.source) && ioScene.getEngineContext() != nullptr &&
		!ioScene.getEngineContext()->getMeshCache().get(iSettings.source)) {
		OWL_CORE_WARN("ScenePreview: Mesh '{}' cannot be loaded.", source)
		return false;
	}
	const math::vec3 origin{g_rigOrigin.x() + static_cast<float>(freeRigSlot(ioScene)) * g_rigSpacing, g_rigOrigin.y(),
							g_rigOrigin.z()};
	Entity model;
	if (isPrefab(iSettings.source)) {
		const auto text = data::assets::readAssetText(iSettings.source);
		if (!text) {
			OWL_CORE_WARN("ScenePreview: Prefab '{}' not found.", source)
			return false;
		}
		model = PrefabSerializer::instantiateFromString(*text, ioScene, source);
		if (!model)
			return false;
	} else {
		model = ioScene.createEntity("PreviewMesh");
		model.addComponent<component::MeshRenderer>().setMeshPath(iSettings.source);
	}
	placeOnMeshLayer(ioScene, model);
	Bounds bounds;
	growBounds(ioScene, model, bounds);
	const math::vec3 center = bounds.any ? (bounds.low + bounds.high) * 0.5f : math::vec3{0.f, 0.f, 0.f};
	const float radius =
			bounds.any ? std::max(0.01f, 0.5f * std::sqrt((bounds.high - bounds.low) * (bounds.high - bounds.low)))
					   : 1.f;
	auto pivot = ioScene.createEntity(rigTag(iSettings.targetName));
	pivot.getComponent<component::Transform>().transform.translation() = origin;
	// The object goes where its centre meets the pivot, then hangs from it so the pivot turns it about its centre.
	model.getComponent<component::Transform>().transform.translation() =
			model.getComponent<component::Transform>().transform.translation() + origin - center;
	ioScene.setParent(model, pivot);
	// Attaching keeps the world pose of the model: the pivot turns afterwards.
	pivot.getComponent<component::Transform>().transform.rotation() = {iSettings.pitch, iSettings.yaw, 0.f};
	const float fov = std::clamp(iSettings.fieldOfView, 0.1f, 2.5f);
	const float distance = radius / std::sin(fov * 0.5f) * 1.05f;
	auto camera = ioScene.createEntity(rigTag(iSettings.targetName) + ":camera");
	camera.getComponent<component::Transform>().transform.translation() = {origin.x(), origin.y(),
																		   origin.z() + distance};
	auto& cameraData = camera.addComponent<component::Camera>();
	cameraData.primary = false;
	cameraData.camera.setPerspective(fov, std::max(0.01f, distance - 2.f * radius), distance + 2.f * radius);
	auto& target = camera.addComponent<component::RenderTarget>();
	target.targetName = iSettings.targetName;
	target.size = iSettings.size;
	// A still picture is drawn on request; a source moving by itself is drawn each frame.
	target.update = movesByItself(ioScene, model) ? component::RenderTarget::Update::EveryFrame
												  : component::RenderTarget::Update::OnRequest;
	auto light = ioScene.createEntity(rigTag(iSettings.targetName) + ":light");
	const math::vec3 toLight{radius * 2.f, radius * 2.f, distance};
	light.getComponent<component::Transform>().transform.translation() = origin + toLight;
	auto& lightData = light.addComponent<component::Light>();
	lightData.type = component::Light::Type::Point;
	// The lumens that give the object the illuminance of the default sun, which the camera is exposed for.
	lightData.intensity = 4.f * std::numbers::pi_v<float> * component::g_defaultSunIlluminance * toLight.normSq();
	lightData.range = distance * 8.f;
	return true;
}

auto updateImagePreview(Scene& ioWorld, const Entity& iImage) -> std::string {
	if (!iImage || !iImage.hasComponent<component::UiImage>())
		return {};
	auto& image = iImage.getComponent<component::UiImage>();
	auto name = std::format("preview_{}", static_cast<uint64_t>(iImage.getUUID()));
	if (image.previewSource.empty()) {
		removePreview(ioWorld, name);
		return {};
	}
	const PreviewSettings settings{.source = image.previewSource,
								   .targetName = name,
								   .size = image.previewSize,
								   .pitch = image.previewPitch,
								   .yaw = image.previewYaw};
	if (!renderPreview(ioWorld, settings))
		return {};
	image.renderTarget = name;
	return name;
}

void startImagePreviews(Scene& ioWorld) {
	const auto start = [&ioWorld](Scene& iOwner) -> void {
		std::vector<entt::entity> images;
		for (const auto view = iOwner.view<component::UiImage>(); const auto handle: view) {
			if (!view.get<component::UiImage>(handle).previewSource.empty())
				images.push_back(handle);
		}
		for (const auto handle: images) std::ignore = updateImagePreview(ioWorld, Entity{handle, &iOwner});
	};
	start(ioWorld);
	if (const auto hud = ioWorld.getHud(); hud && hud.get() != &ioWorld)
		start(*hud);
}

}// namespace owl::scene
