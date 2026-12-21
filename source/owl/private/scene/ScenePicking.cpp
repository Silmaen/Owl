/**
 * @file ScenePicking.cpp
 * @author Silmaen
 * @date 23/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "scene/ScenePicking.h"

#include "app/EngineContext.h"
#include "math/box.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2DLayer.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/utils/Billboards.h"
#include "scene/Scene.h"
#include "scene/component/components.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owl::scene {

namespace {

constexpr math::vec2ui g_fallbackViewport{1280u, 720u};

auto viewportOf(const Scene& iScene) -> math::vec2ui {
	const auto& viewport = iScene.getViewportSize();
	return viewport.x() == 0 || viewport.y() == 0 ? g_fallbackViewport : viewport;
}

using Ray = ViewRay;

enum struct Shape : uint8_t { Quad, Disc, Box };

// Distance along the ray to a shape given in the local space of an entity.
auto hitLocal(const Ray& iRay, const math::mat4& iWorld, const Shape iShape, const math::box3f& iBox)
		-> std::optional<float> {
	const math::mat4 toLocal = math::inverse(iWorld);
	const math::vec4 o = toLocal * math::vec4{iRay.origin.x(), iRay.origin.y(), iRay.origin.z(), 1.f};
	const math::vec4 d = toLocal * math::vec4{iRay.direction.x(), iRay.direction.y(), iRay.direction.z(), 0.f};
	if (!std::isfinite(o.x()) || !std::isfinite(d.x()))
		return std::nullopt;
	if (iShape != Shape::Box) {
		if (std::abs(d.z()) < 1e-8f)
			return std::nullopt;
		const float t = -o.z() / d.z();
		const float x = o.x() + t * d.x();
		const float y = o.y() + t * d.y();
		const bool inside = iShape == Shape::Quad ? std::abs(x) <= 0.5f && std::abs(y) <= 0.5f : x * x + y * y <= 0.25f;
		return inside && t >= 0.f ? std::optional{t} : std::nullopt;
	}
	float tMin = 0.f;
	float tMax = std::numeric_limits<float>::max();
	for (size_t axis = 0; axis < 3; ++axis) {
		const float lo = iBox.min()[axis];
		const float hi = iBox.max()[axis];
		if (std::abs(d[axis]) < 1e-8f) {
			if (o[axis] < lo || o[axis] > hi)
				return std::nullopt;
			continue;
		}
		float t0 = (lo - o[axis]) / d[axis];
		float t1 = (hi - o[axis]) / d[axis];
		if (t0 > t1)
			std::swap(t0, t1);
		tMin = std::max(tMin, t0);
		tMax = std::min(tMax, t1);
		if (tMin > tMax)
			return std::nullopt;
	}
	return tMin;
}

// Index of the stack layer drawing an entity, whether that layer is isometric and how it turns its sprites.
struct Route {
	size_t layer = 0;
	bool isometric = false;
	renderer::Renderer2DLayer::Billboard billboard = renderer::Renderer2DLayer::Billboard::None;
};

// The entity itself or its nearest ancestor holding a tag (any entity without a tag); invalid when none does.
auto taggedSelfOrAncestor(const Scene& iScene, const Entity& iEntity, const std::string_view iTag) -> Entity {
	if (iTag.empty())
		return iEntity;
	Entity current = iEntity;
	// The depth bound stops a malformed hierarchy that loops.
	for (size_t depth = 0; current && depth < 256; ++depth) {
		if (current.hasComponent<component::Tag>() && current.getComponent<component::Tag>().tag == iTag)
			return current;
		if (!current.hasComponent<component::Hierarchy>())
			break;
		const auto parent = current.getComponent<component::Hierarchy>().parentId;
		if (parent == core::UUID{0})
			break;
		current = iScene.findEntityByUUID(parent);
	}
	return Entity{};
}

auto routeOf(const Entity& iEntity) -> Route {
	const auto* renderer = iEntity.getScene() != nullptr ? iEntity.getScene()->getRenderer() : nullptr;
	if (renderer == nullptr)
		return {};
	const auto& layers = renderer->getRenderStack().getLayers();
	if (layers.empty())
		return {};
	size_t index = 0;
	if (iEntity.hasComponent<component::RendererTag>()) {
		const auto& name = iEntity.getComponent<component::RendererTag>().rendererName;
		const auto found = std::ranges::find_if(
				layers, [&name](const auto& iLayer) -> bool { return iLayer && iLayer->getName() == name; });
		index = found != layers.end() ? static_cast<size_t>(found - layers.begin()) : 0;
	}
	const auto* const layer2D = dynamic_cast<const renderer::Renderer2DLayer*>(layers[index].get());
	return {.layer = index,
			.isometric = dynamic_cast<const renderer::RendererIsometricLayer*>(layers[index].get()) != nullptr,
			.billboard = layer2D != nullptr && layer2D->getSpace() == renderer::Renderer2DLayer::Space::World
								 ? layer2D->getBillboard()
								 : renderer::Renderer2DLayer::Billboard::None};
}

struct Hit {
	Entity entity;
	size_t layer = 0;
	float distance = 0.f;
};

auto isBetter(const Hit& iCandidate, const std::optional<Hit>& iBest) -> bool {
	if (!iBest)
		return true;
	if (iCandidate.layer != iBest->layer)
		return iCandidate.layer > iBest->layer;
	return iCandidate.distance < iBest->distance;
}

const math::box3f g_unitBox{math::vec3{-0.5f, -0.5f, -0.5f}, math::vec3{0.5f, 0.5f, 0.5f}};

}// namespace

auto getViewRay(const Scene& iScene, const math::vec2& iPixel) -> std::optional<ViewRay> {
	const Entity camera = iScene.getPrimaryCamera();
	if (!camera)
		return std::nullopt;
	const math::mat4 world = iScene.getWorldTransform(camera)();
	const math::mat4& projection = camera.getComponent<component::Camera>().camera.getProjection();
	const math::mat4 unproject = math::inverse(projection * math::inverse(world));
	const auto viewport = viewportOf(iScene);
	const float ndcX = 2.f * iPixel.x() / static_cast<float>(viewport.x()) - 1.f;
	const float ndcY = 1.f - 2.f * iPixel.y() / static_cast<float>(viewport.y());
	const auto unprojectAt = [&](const float iDepth) -> math::vec3 {
		const math::vec4 point = unproject * math::vec4{ndcX, ndcY, iDepth, 1.f};
		return math::vec3{point.x(), point.y(), point.z()} * (1.f / point.w());
	};
	const math::vec3 first = unprojectAt(1.f);
	math::vec3 direction = unprojectAt(0.5f) - first;
	const math::vec3 eye{world(0, 3), world(1, 3), world(2, 3)};
	const math::vec3 forward = math::vec3{-world(0, 2), -world(1, 2), -world(2, 2)};
	if (direction * forward < 0.f)
		direction = -1.f * direction;
	const float length = direction.norm();
	if (!std::isfinite(length) || length <= 0.f)
		return std::nullopt;
	direction *= 1.f / length;
	// Start the ray in the plane of the eye, so that t >= 0 is in front of the camera.
	const math::vec3 origin = first - direction * ((first - eye) * direction);
	return ViewRay{.origin = origin, .direction = direction};
}

auto makeRuntimeIsometricCamera(const Scene& iScene) -> renderer::IsometricCamera {
	renderer::IsometricCamera camera;
	const auto* engineRenderer = iScene.getRenderer();
	if (engineRenderer == nullptr)
		return camera;
	for (const auto& layer: engineRenderer->getRenderStack().getLayers()) {
		if (const auto* isometric = dynamic_cast<const renderer::RendererIsometricLayer*>(layer.get());
			isometric != nullptr) {
			camera.setConfig(isometric->getConfig());
			camera.setZoomLevel(isometric->getZoomLevel());
			break;
		}
	}
	camera.setViewportSize(viewportOf(iScene));
	if (const auto primary = iScene.getPrimaryCamera(); primary) {
		const auto eye = iScene.getWorldTransform(primary).translation();
		camera.setTarget({eye.x(), eye.y(), 0.f});
	}
	return camera;
}

auto pickEntity(Scene& ioScene, const math::vec2& iPixel, const std::string_view iTag) -> Entity {
	OWL_PROFILE_FUNCTION()

	const auto ray = getViewRay(ioScene, iPixel);
	std::optional<renderer::IsometricCamera> isoCamera;
	std::optional<Hit> best;
	const auto consider = [&](const entt::entity iHandle, const Shape iShape, const math::box3f& iBox,
							  const bool iSprite) -> void {
		const Entity entity{iHandle, &ioScene};
		const Entity tagged = taggedSelfOrAncestor(ioScene, entity, iTag);
		if (!tagged)
			return;
		if (!ioScene.isEffectivelyVisible(entity, false))
			return;
		const Route route = routeOf(entity);
		math::Transform world = ioScene.getWorldTransform(entity);
		if (iSprite && route.billboard != renderer::Renderer2DLayer::Billboard::None) {
			const Entity camera = ioScene.getPrimaryCamera();
			const auto frame = renderer::utils::makeBillboardFrame(
					route.billboard, camera ? ioScene.getWorldTransform(camera)() : math::identity<float, 4>());
			world = math::Transform{renderer::utils::billboardMatrix(
					frame, world.translation(), world.scale(),
					entity.getComponent<component::Transform>().transform.rotation().z())};
		}
		if (route.isometric) {
			if (!iSprite)
				return;
			if (!isoCamera)
				isoCamera = makeRuntimeIsometricCamera(ioScene);
			const auto tileWidth = static_cast<float>(isoCamera->getConfig().tileSize.x());
			const renderer::IsometricSprite sprite{
					.foot = world.translation(),
					.size = {world.scale().x() * tileWidth, world.scale().y() * tileWidth}};
			const math::vec4 rect = renderer::getSpriteScreenRect(*isoCamera, sprite);
			if (iPixel.x() < rect.x() || iPixel.x() > rect.z() || iPixel.y() < rect.y() || iPixel.y() > rect.w())
				return;
			const Hit hit{.entity = tagged,
						  .layer = route.layer,
						  .distance = -isoCamera->getViewDepth(world.translation())};
			if (isBetter(hit, best))
				best = hit;
			return;
		}
		if (!ray)
			return;
		if (const auto distance = hitLocal(*ray, world(), iShape, iBox); distance) {
			const Hit hit{.entity = tagged, .layer = route.layer, .distance = *distance};
			if (isBetter(hit, best))
				best = hit;
		}
	};
	for (const auto entity: ioScene.view<component::Transform, component::SpriteRenderer>())
		consider(entity, Shape::Quad, g_unitBox, true);
	for (const auto entity: ioScene.view<component::Transform, component::AnimatedSpriteRenderer>())
		consider(entity, Shape::Quad, g_unitBox, true);
	for (const auto entity: ioScene.view<component::Transform, component::CircleRenderer>())
		consider(entity, Shape::Disc, g_unitBox, false);
	for (const auto view = ioScene.view<component::Transform, component::MeshRenderer>(); const auto entity: view) {
		const auto& mesh = view.get<component::MeshRenderer>(entity).mesh;
		if (!mesh)
			continue;
		const auto& geometry = mesh->getGeometry();
		consider(entity, Shape::Box, math::box3f{geometry.boundsMin, geometry.boundsMax}, false);
	}
	return best ? best->entity : Entity{};
}

namespace {

// Möller-Trumbore, both faces; the distance along the direction, when the ray hits in front of its origin.
auto hitTriangle(const math::vec3& iOrigin, const math::vec3& iDirection, const math::vec3& iA, const math::vec3& iB,
				 const math::vec3& iC) -> std::optional<float> {
	constexpr float epsilon = 1e-8f;
	const math::vec3 edge1 = iB - iA;
	const math::vec3 edge2 = iC - iA;
	const math::vec3 p = iDirection ^ edge2;
	const float det = edge1 * p;
	if (std::abs(det) < epsilon)
		return std::nullopt;
	const float invDet = 1.f / det;
	const math::vec3 s = iOrigin - iA;
	const float u = (s * p) * invDet;
	if (u < 0.f || u > 1.f)
		return std::nullopt;
	const math::vec3 q = s ^ edge1;
	const float v = (iDirection * q) * invDet;
	if (v < 0.f || u + v > 1.f)
		return std::nullopt;
	const float t = (edge2 * q) * invDet;
	return t >= 0.f ? std::optional{t} : std::nullopt;
}

auto toWorld(const math::mat4& iMatrix, const math::vec3& iPoint) -> math::vec3 {
	const math::vec4 moved = iMatrix * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return {moved.x(), moved.y(), moved.z()};
}

}// namespace

auto pickMesh(Scene& ioScene, const ViewRay& iRay) -> std::optional<MeshHit> {
	std::optional<MeshHit> best;
	for (const auto view = ioScene.view<component::MeshRenderer>(); const auto handle: view) {
		const Entity entity{handle, &ioScene};
		if (!ioScene.isEffectivelyVisible(entity, false))
			continue;
		const auto& renderer = view.get<component::MeshRenderer>(handle);
		auto resource = renderer.mesh;
		if (!resource && !renderer.meshPath.empty() && ioScene.getEngineContext() != nullptr)
			resource = ioScene.getEngineContext()->getMeshCache().get(renderer.meshPath);
		if (!resource)
			continue;
		const auto& geometry = resource->getGeometry();
		const math::mat4 world = ioScene.getWorldTransform(entity)();
		const math::mat4 toLocal = math::inverse(world);
		const math::vec4 o = toLocal * math::vec4{iRay.origin.x(), iRay.origin.y(), iRay.origin.z(), 1.f};
		const math::vec4 d = toLocal * math::vec4{iRay.direction.x(), iRay.direction.y(), iRay.direction.z(), 0.f};
		if (!std::isfinite(o.x()) || !std::isfinite(d.x()))
			continue;
		const math::vec3 localOrigin{o.x(), o.y(), o.z()};
		const math::vec3 localDirection{d.x(), d.y(), d.z()};
		for (size_t i = 0; i + 2 < geometry.indices.size(); i += 3) {
			const auto t = hitTriangle(localOrigin, localDirection, geometry.vertices[geometry.indices[i]].position,
									   geometry.vertices[geometry.indices[i + 1]].position,
									   geometry.vertices[geometry.indices[i + 2]].position);
			if (!t)
				continue;
			const math::vec3 point = toWorld(world, localOrigin + localDirection * *t);
			const float distance = std::sqrt((point - iRay.origin) * (point - iRay.origin));
			if (best && distance >= best->distance)
				continue;
			const math::vec3 a = toWorld(world, geometry.vertices[geometry.indices[i]].position);
			const math::vec3 b = toWorld(world, geometry.vertices[geometry.indices[i + 1]].position);
			const math::vec3 c = toWorld(world, geometry.vertices[geometry.indices[i + 2]].position);
			math::vec3 normal = ((b - a) ^ (c - a)).normalized();
			if (normal * iRay.direction > 0.f)
				normal = normal * -1.f;
			best = MeshHit{.entity = entity, .point = point, .normal = normal, .triangle = i / 3, .distance = distance};
		}
	}
	return best;
}

}// namespace owl::scene
