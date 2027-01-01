/**
 * @file AssemblyExposure_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/task/Scheduler.h>
#include <physics/AssemblyExposure.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::physics;
using namespace owl::scene;

namespace {

auto addBox(Scene& ioScene, const std::string& iName, const math::vec3f& iPosition, const math::vec3f& iSize)
		-> Entity {
	auto entity = ioScene.createEntity(iName);
	entity.getComponent<component::Transform>().transform.translation() = iPosition;
	auto& [body] = entity.addComponent<component::PhysicBody>();
	body.type = SceneBody::BodyType::Dynamic;
	body.dimension = SceneBody::Dimension::Space;
	body.colliderSize = iSize;
	return entity;
}

auto addPart(Scene& ioScene, const Entity& iRoot, const math::vec3f& iPosition, const math::vec3f& iSize) -> Entity {
	auto part = addBox(ioScene, "part", iPosition, iSize);
	part.getComponent<component::PhysicBody>().body.part = true;
	ioScene.setParent(part, iRoot);
	return part;
}

class AssemblyExposureTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		OWL_REQUIRE_MODULE(PHYSICS);
	}

	void TearDown() override { core::Log::invalidate(); }
};

using Areas = std::vector<PhysicCommand::PartExposure>;

}// namespace

TEST_F(AssemblyExposureTest, ABoxShowsTheFaceTurnedToTheWind) {
	Scene scene;
	const auto box = addBox(scene, "box", {5.f, 1.f, 0.f}, {1.f, 2.f, 3.f});
	PhysicCommand::init(scene);
	Areas areas;
	PhysicCommand::readExposedAreas(box, {10.f, 0.f, 0.f}, areas);
	ASSERT_EQ(areas.size(), 1u);
	EXPECT_EQ(areas.front().part, box);
	EXPECT_NEAR(areas.front().area, 6.f, 0.05f);
	EXPECT_NEAR(areas.front().silhouette, 6.f, 0.05f);
	PhysicCommand::readExposedAreas(box, {0.f, -1.f, 0.f}, areas);
	EXPECT_NEAR(areas.front().area, 3.f, 0.05f);
	PhysicCommand::readExposedAreas(box, {0.f, 0.f, 1.f}, areas);
	EXPECT_NEAR(areas.front().area, 2.f, 0.05f);
	PhysicCommand::readExposedAreas(box, {0.f, 0.f, 0.f}, areas);
	EXPECT_TRUE(areas.empty());
}

TEST_F(AssemblyExposureTest, TheDirectionIsReadInTheFrameOfTheRoot) {
	Scene scene;
	auto box = addBox(scene, "box", {0.f, 0.f, 0.f}, {1.f, 2.f, 3.f});
	box.getComponent<component::Transform>().transform.rotation() = {0.f, std::numbers::pi_v<float> * 0.5f, 0.f};
	PhysicCommand::init(scene);
	Areas areas;
	PhysicCommand::readExposedAreas(box, {1.f, 0.f, 0.f}, areas);
	ASSERT_EQ(areas.size(), 1u);
	EXPECT_NEAR(areas.front().area, 2.f, 0.05f);
}

TEST_F(AssemblyExposureTest, AShieldHidesWhatIsBehindIt) {
	Scene scene;
	const auto root = addBox(scene, "root", {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
	const auto shield = addPart(scene, root, {-2.f, 0.f, 0.f}, {0.1f, 2.f, 2.f});
	PhysicCommand::init(scene);
	Areas areas;
	PhysicCommand::readExposedAreas(shield, {1.f, 0.f, 0.f}, areas);
	ASSERT_EQ(areas.size(), 2u);
	EXPECT_EQ(areas[0].part, root);
	EXPECT_EQ(areas[1].part, shield);
	EXPECT_FLOAT_EQ(areas[0].area, 0.f);
	EXPECT_NEAR(areas[0].silhouette, 1.f, 0.1f);
	EXPECT_NEAR(areas[1].area, 4.f, 0.05f);
	PhysicCommand::readExposedAreas(root, {-1.f, 0.f, 0.f}, areas);
	EXPECT_NEAR(areas[0].area, 1.f, 0.1f);
	EXPECT_NEAR(areas[0].area + areas[1].area, 4.f, 0.05f);
	// The part detached hides nothing any more.
	PhysicCommand::detach(shield);
	PhysicCommand::readExposedAreas(root, {1.f, 0.f, 0.f}, areas);
	ASSERT_EQ(areas.size(), 1u);
	EXPECT_NEAR(areas[0].area, 1.f, 0.05f);
}

TEST_F(AssemblyExposureTest, RoundShapesShowADisc) {
	Scene scene;
	auto ball = addBox(scene, "ball", {0.f, 0.f, 0.f}, {2.f, 2.f, 2.f});
	ball.getComponent<component::PhysicBody>().body.shape = SceneBody::Shape::Sphere;
	auto capsule = addBox(scene, "capsule", {10.f, 0.f, 0.f}, {2.f, 5.f, 2.f});
	capsule.getComponent<component::PhysicBody>().body.shape = SceneBody::Shape::Capsule;
	PhysicCommand::init(scene);
	constexpr float disc = std::numbers::pi_v<float>;
	Areas areas;
	PhysicCommand::readExposedAreas(ball, {0.f, 0.f, 1.f}, areas);
	ASSERT_EQ(areas.size(), 1u);
	EXPECT_NEAR(areas.front().area, disc, 0.08f);
	PhysicCommand::readExposedAreas(capsule, {0.f, 0.f, 1.f}, areas);
	ASSERT_EQ(areas.size(), 1u);
	EXPECT_NEAR(areas.front().area, disc + 6.f, 0.15f);
}

TEST_F(AssemblyExposureTest, TheAreasAreKeptUntilTheAssemblyOrTheDirectionChanges) {
	Scene scene;
	const auto root = addBox(scene, "root", {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
	auto part = addPart(scene, root, {0.f, 2.f, 0.f}, {1.f, 1.f, 1.f});
	const std::array parts{static_cast<entt::entity>(part)};
	AssemblyExposure exposure;
	ExposureRaster raster;
	const auto measure = [&](const math::vec3d& iDirection) -> uint64_t {
		exposure.update(scene, static_cast<entt::entity>(root), parts);
		EXPECT_EQ(exposure.getAreas(iDirection, raster, nullptr).size(), 2u);
		return exposure.getRasterCount();
	};
	EXPECT_EQ(measure({1.0, 0.0, 0.0}), 1u);
	EXPECT_EQ(measure({2.0, 0.0, 0.01}), 1u);
	EXPECT_EQ(measure({1.0, 0.0, 0.2}), 2u);
	EXPECT_EQ(measure({1.0, 0.0, 0.0}), 2u);
	part.getComponent<component::Transform>().transform.translation() = {0.f, 3.f, 0.f};
	EXPECT_EQ(measure({1.0, 0.0, 0.0}), 3u);
	part.getComponent<component::PhysicBody>().body.colliderSize = {1.f, 2.f, 1.f};
	EXPECT_EQ(measure({1.0, 0.0, 0.0}), 4u);
	EXPECT_NEAR(exposure.getAreas({1.0, 0.0, 0.0}, raster, nullptr)[1].area, 2.0, 0.1);
}

TEST(ExposureRaster, TheWorkersGiveTheSameAreas) {
	// Rows of thin overlapping triangles, more than the raster keeps for one thread, in eight parts.
	constexpr uint32_t count = ExposureRaster::workerTriangles + 1000;
	constexpr uint32_t parts = 8;
	std::vector<math::vec3f> vertices;
	std::vector<ExposureTriangle> triangles;
	for (uint32_t index = 0; index < count; ++index) {
		const auto x = static_cast<float>(index % 157) * 0.1f;
		const auto y = static_cast<float>(index % 211) * 0.1f;
		const auto z = static_cast<float>(index % 17);
		vertices.emplace_back(x, y, z);
		vertices.emplace_back(x + 0.7f, y + 0.1f, z);
		vertices.emplace_back(x + 0.2f, y + 0.6f, z);
		triangles.push_back(
				{.vertices = {index * 3, index * 3 + 1, index * 3 + 2}, .part = index / (count / parts + 1)});
	}
	core::task::Scheduler scheduler;
	ExposureRaster raster;
	std::vector<PartArea> alone;
	std::vector<PartArea> shared;
	raster.measure(vertices, triangles, parts, {0.0, 0.0, 1.0}, nullptr, alone);
	raster.measure(vertices, triangles, parts, {0.0, 0.0, 1.0}, &scheduler, shared);
	ASSERT_EQ(alone.size(), parts);
	ASSERT_EQ(shared.size(), parts);
	double total = 0.0;
	for (size_t part = 0; part < parts; ++part) {
		EXPECT_DOUBLE_EQ(alone[part].area, shared[part].area);
		EXPECT_DOUBLE_EQ(alone[part].silhouette, shared[part].silhouette);
		total += alone[part].area;
	}
	EXPECT_GT(total, 0.0);
}
