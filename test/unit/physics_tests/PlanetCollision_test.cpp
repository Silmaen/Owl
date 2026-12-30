/**
 * @file PlanetCollision_test.cpp
 * @author Silmaen
 * @date 13/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <core/Log.h>
#include <physics/PhysicCommand.h>
#include <physics/PlanetCollision.h>
#include <renderer/PlanetScatter.h>
#include <renderer/PlanetTerrain.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto toDouble(const math::vec3f& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

auto makeFrame() -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::microseconds(16'667));
	return ts;
}

void runFrames(Scene& ioScene, const int iFrames) {
	for (int f = 0; f < iFrames; ++f) PhysicCommand::frame(ioScene, makeFrame());
}

auto makeSurface() -> renderer::PlanetSurface {
	renderer::PlanetSettings settings;
	settings.radius = 1000.0;
	settings.heightScale = 40.f;
	settings.seaLevel = 0.f;
	settings.detailAmplitude = 0.2f;
	settings.detailFrequency = 8.f;
	return {settings, {}, 7};
}

auto addPlanet(Scene& ioScene) -> Entity {
	auto planet = ioScene.createEntity("Planet");
	auto& component = planet.addComponent<component::Planet>();
	component.settings.radius = 1000.0;
	component.settings.heightScale = 40.f;
	component.settings.seaLevel = 0.f;
	component.settings.detailAmplitude = 0.2f;
	component.settings.detailFrequency = 8.f;
	component.seed = 7;
	return planet;
}

auto groundUnder(Entity& ioPlanet, const math::vec3d& iPosition) -> double {
	return component::getPlanetGround(ioPlanet, iPosition).value_or(component::PlanetGround{}).point.norm();
}

auto addBox(Scene& ioScene, const math::vec3f& iPosition) -> Entity {
	auto box = ioScene.createEntity("Box");
	box.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = box.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.shape = SceneBody::Shape::Box;
	return box;
}

auto translationOf(const Entity& iEntity) -> math::vec3f {
	return iEntity.getComponent<component::Transform>().transform.translation();
}

class PlanetCollisionTest : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(PlanetCollisionTest, APatchHoldsTheDirectionsOfItsCell) {
	EXPECT_EQ(getPlanetPatchCount(600'000.0, 32.f), 29'453u);
	EXPECT_EQ(getPlanetPatchCount(1.0, 4096.f), 1u);
	constexpr uint32_t count = 100;
	for (uint8_t face = 0; face < renderer::g_planetFaces; ++face) {
		const auto key = findPlanetPatch(renderer::cubeToSphere(face, -0.505, 0.215), count);
		EXPECT_EQ(key.face, face);
		EXPECT_EQ(key.x, 24u);
		EXPECT_EQ(key.y, 60u);
	}
	EXPECT_LT((PlanetPatchKey{.face = 1, .x = 2, .y = 3}), (PlanetPatchKey{.face = 1, .x = 3, .y = 0}));
	EXPECT_NE((PlanetPatchKey{.face = 1, .x = 2, .y = 3}).packed(),
			  (PlanetPatchKey{.face = 1, .x = 3, .y = 2}).packed());
}

TEST_F(PlanetCollisionTest, OnlyABodyNearTheGroundAsksForPatches) {
	const auto surface = makeSurface();
	const component::PlanetCollision collision;
	const math::vec3d direction = math::vec3d{0.3, 0.8, -0.2}.normalized();
	const double ground = surface.getSurfaceRadius(direction);
	std::vector<PlanetPatchKey> keys;
	selectPlanetPatches(surface, collision, direction * (ground + 50.0), 2.0, keys);
	EXPECT_TRUE(keys.empty());
	selectPlanetPatches(surface, collision, direction * (ground + 1.0), 2.0, keys);
	ASSERT_FALSE(keys.empty());
	const auto count = getPlanetPatchCount(1000.0, collision.patchSize);
	EXPECT_NE(std::ranges::find(keys, findPlanetPatch(direction, count)), keys.end());
	std::vector<PlanetPatchKey> wide;
	selectPlanetPatches(surface, collision, direction * (ground + 1.0), 100.0, wide);
	std::ranges::sort(wide);
	const auto [first, last] = std::ranges::unique(wide);
	wide.erase(first, last);
	EXPECT_GE(wide.size(), 25u);
}

TEST_F(PlanetCollisionTest, APatchLiesOnTheGroundAndMeetsItsNeighbours) {
	const auto surface = makeSurface();
	component::PlanetCollision collision;
	collision.patchResolution = 8;
	const auto count = getPlanetPatchCount(1000.0, collision.patchSize);
	const PlanetPatchKey key{.face = 2, .x = count / 2, .y = count / 3};
	const auto mesh = buildPlanetPatch(surface, collision, key);
	ASSERT_EQ(mesh.vertices.size(), 81u);
	ASSERT_EQ(mesh.indices.size(), size_t{6} * 64);
	for (const auto& vertex: mesh.vertices) {
		const math::vec3d point = mesh.centre + toDouble(vertex);
		EXPECT_NEAR(point.norm(), surface.getSurfaceRadius(point.normalized()), 1e-3);
	}
	// Counter-clockwise seen from above: the first triangle faces out of the planet.
	const auto at = [&mesh](const uint32_t iIndex) -> math::vec3d { return toDouble(mesh.vertices[iIndex]); };
	const math::vec3d normal =
			(at(mesh.indices[1]) - at(mesh.indices[0])) ^ (at(mesh.indices[2]) - at(mesh.indices[0]));
	EXPECT_GT(normal * mesh.centre, 0.0);
	const auto right = buildPlanetPatch(surface, collision, {.face = 2, .x = key.x + 1, .y = key.y});
	for (uint32_t j = 0; j <= 8; ++j) {
		const auto& edge = mesh.vertices[j * 9 + 8];
		const auto& other = right.vertices[j * 9];
		const math::vec3d a = mesh.centre + toDouble(edge);
		const math::vec3d b = right.centre + toDouble(other);
		EXPECT_LT((a - b).norm(), 1e-4);
	}
	const auto corners = getPlanetPatchCorners(surface, collision, key);
	const auto& first = mesh.vertices.front();
	EXPECT_LT((corners[0] - (mesh.centre + toDouble(first))).norm(), 1e-4);
}

TEST_F(PlanetCollisionTest, ARayMeetsTheGroundOfTheHeightFunction) {
	const auto surface = makeSurface();
	const component::PlanetCollision collision;
	const math::vec3d direction = math::vec3d{-0.4, 0.1, 0.9}.normalized();
	const double ground = surface.getSurfaceRadius(direction);
	const auto hit = castRayOnPlanet(surface, collision, direction * (ground + 30.0), direction * -1.0, 100.0);
	ASSERT_TRUE(hit.has_value());
	EXPECT_NEAR(hit->distance, 30.0, 0.5);
	EXPECT_NEAR(hit->point.norm(), surface.getSurfaceRadius(hit->point.normalized()), 1e-6);
	EXPECT_GT(hit->normal * direction, 0.5);
	EXPECT_FALSE(castRayOnPlanet(surface, collision, direction * (ground + 30.0), direction * -1.0, 10.0).has_value());
	EXPECT_FALSE(castRayOnPlanet(surface, collision, direction * (ground + 30.0), direction, 1000.0).has_value());
	EXPECT_FALSE(castRayOnPlanet(surface, collision, direction * (ground - 5.0), direction * -1.0, 100.0).has_value());
	// From far away across the sky, the ray stops on the near side.
	const auto far = castRayOnPlanet(surface, collision, {0.0, 0.0, 5000.0}, {0.0, 0.0, -1.0}, 10000.0);
	ASSERT_TRUE(far.has_value());
	EXPECT_GT(far->point.z(), 900.0);
}

TEST_F(PlanetCollisionTest, ABodyLandsOnTheReliefAndRestsThere) {
	Scene scene;
	auto planet = addPlanet(scene);
	const double ground = groundUnder(planet, {0.0, 2000.0, 0.0});
	auto box = addBox(scene, {0.f, static_cast<float>(ground) + 4.f, 0.f});
	PhysicCommand::init(scene);
	std::vector<PhysicCommand::CollisionEvent> events;
	for (int frame = 0; frame < 240; ++frame) {
		PhysicCommand::frame(scene, makeFrame());
		const auto taken = PhysicCommand::takeCollisionEvents(scene);
		events.insert(events.end(), taken.begin(), taken.end());
	}
	const auto position = translationOf(box);
	EXPECT_NEAR(static_cast<double>(position.y()), groundUnder(planet, {0.0, 2000.0, 0.0}) + 0.5, 0.15);
	EXPECT_LT(PhysicCommand::getVelocity3D(box).norm(), 0.05f);
	EXPECT_FALSE(PhysicCommand::getPlanetPatches(scene, planet).empty());
	EXPECT_TRUE(PhysicCommand::isTouching(scene, box, planet));
	const auto begun = std::ranges::find_if(events, [&](const PhysicCommand::CollisionEvent& iEvent) -> bool {
		return !iEvent.ended && ((iEvent.entityA == box.getUUID() && iEvent.entityB == planet.getUUID()) ||
								 (iEvent.entityB == box.getUUID() && iEvent.entityA == planet.getUUID()));
	});
	EXPECT_NE(begun, events.end());
	PhysicCommand::destroy(scene);
}

TEST_F(PlanetCollisionTest, ARayHitsTheTerrainWithOrWithoutPatches) {
	Scene scene;
	auto planet = addPlanet(scene);
	addBox(scene, {0.f, static_cast<float>(groundUnder(planet, {0.0, 2000.0, 0.0})) + 1.f, 0.f});
	PhysicCommand::init(scene);
	runFrames(scene, 60);
	// Over the body, through its patches.
	const auto under = PhysicCommand::raycast(scene, {3.f, 1100.f, 0.f}, {0.f, -1.f, 0.f}, 500.f);
	ASSERT_TRUE(under.has_value());
	EXPECT_EQ(under->entity, planet.getUUID());
	EXPECT_NEAR(static_cast<double>(under->point.norm()), groundUnder(planet, {3.0, 1100.0, 0.0}), 0.1);
	// Far from any body, from the height function alone.
	const auto away = PhysicCommand::raycast(scene, {1100.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, 500.f);
	ASSERT_TRUE(away.has_value());
	EXPECT_EQ(away->entity, planet.getUUID());
	EXPECT_NEAR(static_cast<double>(away->point.x()), groundUnder(planet, {1100.0, 0.0, 0.0}), 0.05);
	EXPECT_GT(away->normal.x(), 0.5f);
	// Layer 0 left out of the mask: the ground is not looked at.
	EXPECT_FALSE(PhysicCommand::raycast(scene, {1100.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, 500.f, 0b10).has_value());
	PhysicCommand::destroy(scene);
}

TEST_F(PlanetCollisionTest, WithoutCollisionABodyFallsThroughTheGround) {
	Scene scene;
	auto planet = addPlanet(scene);
	planet.getComponent<component::Planet>().collision.enabled = false;
	const double ground = groundUnder(planet, {0.0, 2000.0, 0.0});
	auto box = addBox(scene, {0.f, static_cast<float>(ground) + 2.f, 0.f});
	PhysicCommand::init(scene);
	runFrames(scene, 120);
	EXPECT_LT(static_cast<double>(translationOf(box).y()), ground - 5.0);
	EXPECT_TRUE(PhysicCommand::getPlanetPatches(scene, planet).empty());
	EXPECT_FALSE(PhysicCommand::raycast(scene, {1100.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, 500.f).has_value());
	PhysicCommand::destroy(scene);
}

TEST_F(PlanetCollisionTest, ThePatchesFollowTheirPlanetAndTheWorldOrigin) {
	Scene scene;
	auto planet = addPlanet(scene);
	const double ground = groundUnder(planet, {0.0, 2000.0, 0.0});
	auto box = addBox(scene, {0.f, static_cast<float>(ground) + 1.f, 0.f});
	PhysicCommand::init(scene);
	runFrames(scene, 120);
	const float rest = translationOf(box).y();
	// The planet rises by a metre, a fifth at a time: its patches carry the box up.
	for (int lift = 1; lift <= 5; ++lift) {
		planet.getComponent<component::Transform>().transform.translation().y() = 0.2f * static_cast<float>(lift);
		runFrames(scene, 20);
	}
	runFrames(scene, 60);
	EXPECT_NEAR(translationOf(box).y(), rest + 1.f, 0.1f);
	// The world origin moves: the box stays where it is in the world.
	const math::vec3d before = scene.getEntityWorldPosition(box);
	scene.shiftWorldOrigin({200.0, 50.0, 0.0});
	runFrames(scene, 120);
	EXPECT_LT((scene.getEntityWorldPosition(box) - before).norm(), 0.1);
	EXPECT_LT(PhysicCommand::getVelocity3D(box).norm(), 0.05f);
	PhysicCommand::destroy(scene);
}

TEST_F(PlanetCollisionTest, AGroundMovedFromOutsideMeetsABodyAtTheSpeedOfTheMove) {
	Scene scene;
	auto planet = addPlanet(scene);
	const double ground = groundUnder(planet, {0.0, 2000.0, 0.0});
	auto box = addBox(scene, {0.f, static_cast<float>(ground) + 3.f, 0.f});
	PhysicCommand::init(scene);
	// The planet slides at 200 m/s by its transform, the box flies along it and sinks at 1.5 m/s.
	constexpr float speed = 200.f;
	PhysicCommand::setVelocity3D(box, {speed, -1.5f, 0.f});
	float travelled = 0.f;
	for (int frame = 0; frame < 180; ++frame) {
		travelled += speed * 0.016667f;
		planet.getComponent<component::Transform>().transform.translation().x() = travelled;
		PhysicCommand::frame(scene, makeFrame());
	}
	// Set down without a knock: it rides with its ground, a box resting on top of it.
	const auto velocity = PhysicCommand::getVelocity3D(box);
	EXPECT_NEAR(velocity.x(), speed, 1.f);
	EXPECT_LT(std::abs(velocity.y()), 0.5f);
	// The first move places the ground: the box stays within a step of the planet.
	EXPECT_NEAR(translationOf(box).x() - travelled, 0.f, speed * 0.016667f + 0.5f);
	EXPECT_NEAR(static_cast<double>(translationOf(box).y()), ground + 0.5, 0.3);
	PhysicCommand::destroy(scene);
}

TEST_F(PlanetCollisionTest, TwoRunsBuildTheSamePatchesAndTheSameMotion) {
	const auto run = [](std::vector<PlanetPatchKey>& oPatches) -> math::vec3f {
		Scene scene;
		auto planet = addPlanet(scene);
		const double ground = groundUnder(planet, {150.0, 2000.0, 80.0});
		for (int index = 0; index < 4; ++index)
			addBox(scene, {150.f + static_cast<float>(index) * 1.5f,
						   static_cast<float>(ground) + 6.f + static_cast<float>(index), 80.f});
		auto probe = addBox(scene, {150.f, static_cast<float>(ground) + 12.f, 80.5f});
		PhysicCommand::init(scene);
		runFrames(scene, 180);
		oPatches = PhysicCommand::getPlanetPatches(scene, planet);
		const auto position = translationOf(probe);
		PhysicCommand::destroy(scene);
		return position;
	};
	std::vector<PlanetPatchKey> first;
	std::vector<PlanetPatchKey> second;
	const auto a = run(first);
	const auto b = run(second);
	EXPECT_EQ(first, second);
	EXPECT_EQ(a.x(), b.x());
	EXPECT_EQ(a.y(), b.y());
	EXPECT_EQ(a.z(), b.z());
}

TEST(PlanetCollisionShape, ARayMeetsTheGroundOfAFreeShape) {
	renderer::PlanetSettings settings;
	settings.radius = 500.0;
	settings.heightScale = 0.f;
	settings.detailAmplitude = 0.f;
	settings.seaLevel = 0.f;
	settings.shape.kind = renderer::PlanetShapeKind::Ellipsoid;
	settings.shape.axes = {1.f, 0.4f, 1.f};
	const renderer::PlanetSurface surface{settings, {}, 1};
	const component::PlanetCollision collision;
	// Down the short axis the ground is 200 m from the centre, well inside the sphere of the radius.
	const auto hit = castRayOnPlanet(surface, collision, {0.0, 400.0, 0.0}, {0.0, -1.0, 0.0}, 1000.0);
	ASSERT_TRUE(hit.has_value());
	EXPECT_NEAR(hit->point.y(), 200.0, 1.0);
	const auto patch = buildPlanetPatch(
			surface, collision,
			findPlanetPatch({0.0, 1.0, 0.0}, getPlanetPatchCount(settings.radius, collision.patchSize)));
	ASSERT_FALSE(patch.vertices.empty());
	EXPECT_NEAR(patch.centre.norm(), surface.getBaseRadius(patch.centre.normalized()), 0.5);
}

namespace {

// A unit cube mesh in the temporary folder, for the surface objects.
auto writeCube() -> std::filesystem::path {
	const auto path = std::filesystem::temp_directory_path() / "owl_planet_boulder.obj";
	std::ofstream out{path};
	out << "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\n"
		<< "v -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\n"
		<< "f 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 2 3 7\nf 2 7 6\nf 3 4 8\nf 3 8 7\nf 4 1 5\nf 4 5 "
		   "8\n";
	return path;
}

auto boulderRule(const std::filesystem::path& iMesh) -> renderer::PlanetScatterRule {
	renderer::PlanetScatterRule rule;
	rule.mesh = iMesh.generic_string();
	rule.density = 0.004f;
	rule.maxSlope = 2.f;
	rule.minScale = 4.f;
	rule.maxScale = 4.f;
	rule.distance = 200.f;
	rule.seed = 11;
	rule.collide = true;
	return rule;
}

}// namespace

TEST_F(PlanetCollisionTest, EachCollidingObjectBelongsToOnePatch) {
	auto settings = makeSurface().getSettings();
	settings.scatter = {boulderRule("boulder.obj")};
	const renderer::PlanetSurface surface{settings, {}, 7};
	const component::PlanetCollision collision;
	const math::vec3d site{0.0, surface.getSurfaceRadius({0.0, 1.0, 0.0}), 0.0};
	const auto objects = renderer::findScatterObjects(surface, settings.scatter.front(), site, 60.0);
	ASSERT_FALSE(objects.empty());
	const uint32_t count = getPlanetPatchCount(settings.radius, collision.clamped().patchSize);
	for (const auto& object: objects) {
		const auto inPatch = findPlanetPatchObjects(surface, collision, findPlanetPatch(object.position, count));
		const auto matches = std::ranges::count_if(inPatch, [&](const PlanetPatchObject& iFound) -> bool {
			return (iFound.point.position - object.position).norm() < 1e-9;
		});
		EXPECT_EQ(matches, 1);
	}
	settings.scatter.front().collideScale = 5.f;
	const renderer::PlanetSurface pebbles{settings, {}, 7};
	EXPECT_TRUE(findPlanetPatchObjects(pebbles, collision, findPlanetPatch(objects.front().position, count)).empty());
	settings.scatter.front().collide = false;
	const renderer::PlanetSurface drawnOnly{settings, {}, 7};
	EXPECT_TRUE(findPlanetPatchObjects(drawnOnly, collision, findPlanetPatch(objects.front().position, count)).empty());
}

TEST_F(PlanetCollisionTest, ABodyRestsOnACollidingSurfaceObject) {
	const auto cube = writeCube();
	app::EngineContext context;
	Scene scene;
	scene.setEngineContext(&context);
	auto planet = addPlanet(scene);
	auto& body = planet.getComponent<component::Planet>();
	auto pebbles = boulderRule(cube);
	pebbles.collide = false;
	pebbles.seed += 1;
	body.settings.scatter = {boulderRule(cube), pebbles};
	body.requestSurface(nullptr);
	const math::vec3d site{0.0, groundUnder(planet, {0.0, 1100.0, 0.0}), 0.0};
	const auto objects = component::getPlanetObjects(planet, site, 80.0, {.solid = true, .rules = {}});
	ASSERT_FALSE(objects.empty());
	const auto drawnOnly = component::getPlanetObjects(planet, site, 80.0, {.solid = false, .rules = {1}});
	EXPECT_FALSE(drawnOnly.empty());
	EXPECT_EQ(component::getPlanetObjects(planet, site, 80.0).size(), objects.size() + drawnOnly.size());
	EXPECT_TRUE(component::getPlanetObjects(planet, site, 80.0, {.solid = true, .rules = {1}}).empty());
	const auto& boulder = objects.front();
	EXPECT_NEAR(boulder.radius, 4.0 * std::sqrt(0.75), 1e-3);
	const math::vec3d up = boulder.position.normalized();
	const math::vec3d drop = boulder.position + up * 6.0;
	auto box =
			addBox(scene, {static_cast<float>(drop.x()), static_cast<float>(drop.y()), static_cast<float>(drop.z())});
	PhysicCommand::init(scene);
	runFrames(scene, 240);
	const auto rest = toDouble(translationOf(box));
	// The box stands on the boulder, well above the ground it would rest on without it.
	EXPECT_GT(rest.norm() - groundUnder(planet, rest), 1.8);
	EXPECT_TRUE(PhysicCommand::isTouching(scene, box, planet));
	PhysicCommand::destroy(scene);
	std::error_code error;
	std::filesystem::remove(cube, error);
}

TEST_F(PlanetCollisionTest, ABoxOfAFarRegionRestsOnTheGroundOfItsPlanet) {
	Scene scene;
	const math::vec3d far{3.0e6, 0.0, -1.0e6};
	auto planet = addPlanet(scene);
	planet.addComponent<component::WorldPosition>().position = far;
	scene.syncWorldPositions();
	const auto under = component::getPlanetGround(planet, far + math::vec3d{0.0, 2000.0, 0.0});
	ASSERT_TRUE(under.has_value());
	const double ground = (under->point - far).norm();
	auto box = addBox(scene, {0.f, 0.f, 0.f});
	box.addComponent<component::WorldPosition>().position = far + math::vec3d{0.0, ground + 1.0, 0.0};
	box.addComponent<component::PhysicsRegion>().region = 3;
	scene.syncWorldPositions();
	PhysicCommand::init(scene);
	runFrames(scene, 120);
	EXPECT_EQ(PhysicCommand::getRegion(box), 3u);
	const double rest = (scene.getEntityWorldPosition(box) - far).norm();
	EXPECT_GT(rest, ground);
	EXPECT_LT(rest, ground + 1.0);
	PhysicCommand::destroy(scene);
}
