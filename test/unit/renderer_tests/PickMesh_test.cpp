/**
 * @file PickMesh_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/MeshCache.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer3D.h>
#include <renderer/RendererMesh.h>
#include <renderer/gpu/RenderDevice.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/ScenePicking.h>
#include <scene/component/MeshRenderer.h>
#include <scene/component/Transform.h>

#include <cstdint>
#include <vector>

using namespace owl;

namespace {

class PickMeshTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_renderer = mkUniq<renderer::Renderer>(renderer::gpu::RenderAPI::Type::Null);
		mp_renderer->getDevice().init();
		mp_renderer->get3D().init();
		mp_renderer->getMesh().init();
		mp_cache = mkUniq<renderer::MeshCache>(*mp_renderer);
		m_scene = mkShared<scene::Scene>();
	}

	void TearDown() override {
		m_scene.reset();
		mp_cache->clear();
		mp_cache.reset();
		mp_renderer->getMesh().shutdown();
		mp_renderer->get3D().shutdown();
		mp_renderer.reset();
		core::Log::invalidate();
	}

	// A square of two triangles in the plane z = 0, from (-1, -1) to (1, 1), drawn by a new entity.
	auto addSquare(const char* iName, const math::vec3& iPosition) -> scene::Entity {
		const std::vector<float> positions{-1.f, -1.f, 0.f, 1.f, -1.f, 0.f, 1.f, 1.f, 0.f, -1.f, 1.f, 0.f};
		const std::vector<uint32_t> indices{0, 1, 2, 0, 2, 3};
		auto entity = m_scene->createEntity(iName);
		entity.getComponent<scene::component::Transform>().transform.translation() = iPosition;
		auto& meshRenderer = entity.addComponent<scene::component::MeshRenderer>();
		meshRenderer.mesh = mp_cache->setRuntimeMesh(iName, renderer::MeshGeometry::fromArrays(positions, {}, indices));
		return entity;
	}

	uniq<renderer::Renderer> mp_renderer;
	uniq<renderer::MeshCache> mp_cache;
	shared<scene::Scene> m_scene;
};

}// namespace

TEST_F(PickMeshTest, TheNearestTriangleUnderTheRayIsPicked) {
	const auto far = addSquare("Far", {0.f, 0.f, -5.f});
	const auto near = addSquare("Near", {0.f, 0.f, -2.f});
	const scene::ViewRay ray{.origin = {0.5f, -0.5f, 3.f}, .direction = {0.f, 0.f, -1.f}};
	const auto hit = scene::pickMesh(*m_scene, ray);
	ASSERT_TRUE(hit.has_value());
	EXPECT_EQ(hit->entity.getUUID(), near.getUUID());
	EXPECT_NEAR(hit->point.x(), 0.5f, 1e-5f);
	EXPECT_NEAR(hit->point.y(), -0.5f, 1e-5f);
	EXPECT_NEAR(hit->point.z(), -2.f, 1e-5f);
	EXPECT_NEAR(hit->distance, 5.f, 1e-4f);
	EXPECT_NEAR(hit->normal.z(), 1.f, 1e-5f);
	EXPECT_EQ(hit->triangle, 0u);
	EXPECT_NE(hit->entity.getUUID(), far.getUUID());
}

TEST_F(PickMeshTest, TheTriangleIndexTellsWhichHalfWasHit) {
	addSquare("Square", {0.f, 0.f, 0.f});
	const auto second = scene::pickMesh(*m_scene, {.origin = {-0.5f, 0.5f, 3.f}, .direction = {0.f, 0.f, -1.f}});
	ASSERT_TRUE(second.has_value());
	EXPECT_EQ(second->triangle, 1u);
}

TEST_F(PickMeshTest, TheNormalFacesTheRayFromEitherSide) {
	addSquare("Square", {0.f, 0.f, 0.f});
	const auto below = scene::pickMesh(*m_scene, {.origin = {0.5f, -0.5f, -3.f}, .direction = {0.f, 0.f, 1.f}});
	ASSERT_TRUE(below.has_value());
	EXPECT_NEAR(below->normal.z(), -1.f, 1e-5f);
}

TEST_F(PickMeshTest, AMovedEntityAndAMissedRay) {
	addSquare("Square", {10.f, 0.f, 0.f});
	EXPECT_FALSE(scene::pickMesh(*m_scene, {.origin = {0.f, 0.f, 3.f}, .direction = {0.f, 0.f, -1.f}}).has_value());
	const auto hit = scene::pickMesh(*m_scene, {.origin = {10.5f, 0.f, 3.f}, .direction = {0.f, 0.f, -1.f}});
	ASSERT_TRUE(hit.has_value());
	EXPECT_NEAR(hit->point.x(), 10.5f, 1e-5f);
}
