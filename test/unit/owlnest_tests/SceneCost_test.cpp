/**
 * @file SceneCost_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include "SceneCost.h"

#include <renderer/PlanetTerrain.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/MeshRenderer.h>
#include <scene/component/PhysicBody.h>
#include <scene/component/Planet.h>
#include <scene/component/RenderTarget.h>
#include <scene/component/Spin.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>

using namespace owl;
using namespace owl::nest;

namespace {

// A planet of 1000 m radius whose only scatter rule has the given density and distance.
auto addPlanet(scene::Scene& iScene, float iDensity, float iDistance) -> void {
	auto planet = iScene.createEntity("Planet");
	auto& component = planet.addComponent<scene::component::Planet>();
	component.settings.radius = 1000.0;
	renderer::PlanetScatterRule rule;
	rule.mesh = "gid:tree";
	rule.density = iDensity;
	rule.distance = iDistance;
	component.settings.scatter.push_back(rule);
}

}// namespace

TEST(SceneCost, RedrawingRenderTargetWithNothingMovingIsReported) {
	auto scene = mkShared<scene::Scene>();
	auto camera = scene->createEntity("Preview camera");
	camera.addComponent<scene::component::RenderTarget>();
	const auto warnings = findRedrawingRenderTargets(*scene);
	ASSERT_EQ(warnings.size(), 1U);
	EXPECT_EQ(static_cast<uint64_t>(warnings.front().entity), static_cast<uint64_t>(camera.getUUID()));
	EXPECT_NE(warnings.front().message.find("Preview camera"), std::string::npos);
	EXPECT_NE(warnings.front().message.find("Update OnRequest"), std::string::npos);
}

TEST(SceneCost, RedrawingRenderTargetNotReportedWhenAnotherEntityMoves) {
	auto scene = mkShared<scene::Scene>();
	auto camera = scene->createEntity("Preview camera");
	camera.addComponent<scene::component::RenderTarget>();
	auto spinner = scene->createEntity("Spinner");
	spinner.addComponent<scene::component::Spin>();
	EXPECT_TRUE(findRedrawingRenderTargets(*scene).empty());
}

TEST(SceneCost, OnRequestRenderTargetNotReported) {
	auto scene = mkShared<scene::Scene>();
	auto camera = scene->createEntity("Preview camera");
	camera.addComponent<scene::component::RenderTarget>().update = scene::component::RenderTarget::Update::OnRequest;
	EXPECT_TRUE(findRedrawingRenderTargets(*scene).empty());
}

TEST(SceneCost, ScatterAboveTheLimitIsReported) {
	auto scene = mkShared<scene::Scene>();
	addPlanet(*scene, 1.f, 1000.f);
	const auto warnings = findOverloadedScatter(*scene);
	ASSERT_EQ(warnings.size(), 1U);
	EXPECT_NE(warnings.front().message.find("scatter rule 0"), std::string::npos);
}

TEST(SceneCost, ScatterBelowTheLimitIsNotReported) {
	auto scene = mkShared<scene::Scene>();
	addPlanet(*scene, 0.002f, 300.f);
	EXPECT_TRUE(findOverloadedScatter(*scene).empty());
}

TEST(SceneCost, ScatterCountIsLimitedByThePlanetArea) {
	renderer::PlanetSettings settings;
	settings.radius = 10.0;
	renderer::PlanetScatterRule rule;
	rule.mesh = "gid:tree";
	rule.density = 1.f;
	rule.distance = 1e6f;
	// The disc is far larger than the planet: the count stops at the area of the sphere, 4 pi r^2.
	EXPECT_NEAR(estimateScatterCount(settings, rule), 4.0 * 3.14159265358979 * 100.0, 1e-3);
	rule.mesh.clear();
	EXPECT_DOUBLE_EQ(estimateScatterCount(settings, rule), 0.0);
}

TEST(SceneCost, PhysicBodyWithoutLoadedMeshIsNotReported) {
	auto scene = mkShared<scene::Scene>();
	auto body = scene->createEntity("Hull");
	body.addComponent<scene::component::PhysicBody>().body.shape = scene::SceneBody::Shape::ConvexHull;
	body.addComponent<scene::component::MeshRenderer>();
	EXPECT_TRUE(findHeavyColliders(*scene).empty());
}

TEST(SceneCost, HeavyColliderThreshold) {
	EXPECT_TRUE(isHeavyCollider(scene::SceneBody::Shape::Mesh, g_colliderTriangleLimit + 1));
	EXPECT_TRUE(isHeavyCollider(scene::SceneBody::Shape::ConvexHull, 50000));
	EXPECT_FALSE(isHeavyCollider(scene::SceneBody::Shape::Mesh, g_colliderTriangleLimit));
	EXPECT_FALSE(isHeavyCollider(scene::SceneBody::Shape::Box, 50000));
}

TEST(SceneCost, LeanSceneHasNoCost) {
	auto scene = mkShared<scene::Scene>();
	scene->createEntity("Empty");
	EXPECT_TRUE(findSceneCosts(*scene).empty());
}
