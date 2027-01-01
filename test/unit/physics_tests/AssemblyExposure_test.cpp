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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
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

namespace {

// Whole pixel counts of each part, from a plain loop over every triangle of the raster.
struct PixelCounts {
	/// Size of one pixel in square metres.
	double pixelArea = 0.0;
	/// Pixels where the part is the nearest one.
	std::vector<uint64_t> seen;
	/// Pixels where the part drew at least once.
	std::vector<uint64_t> covered;
};

auto pixelCounts(const std::vector<math::vec3f>& iVertices, const std::vector<ExposureTriangle>& iTriangles,
				 const size_t iParts) -> PixelCounts {
	constexpr double pixels = ExposureRaster::resolution;
	constexpr double infinity = std::numeric_limits<double>::infinity();
	constexpr double minArea = 1e-9;
	constexpr double tolerance = 1e-7;
	constexpr uint32_t none = std::numeric_limits<uint32_t>::max();
	// Looking along +Z, the projection is (x, y) with the depth z.
	std::vector<math::vec3d> points;
	math::vec2d lowest{infinity, infinity};
	math::vec2d highest{-infinity, -infinity};
	for (const auto& vertex: iVertices) {
		const math::vec3d point{static_cast<double>(vertex.x()), static_cast<double>(vertex.y()),
								static_cast<double>(vertex.z())};
		points.push_back(point);
		lowest = {std::min(lowest.x(), point.x()), std::min(lowest.y(), point.y())};
		highest = {std::max(highest.x(), point.x()), std::max(highest.y(), point.y())};
	}
	const math::vec2d size = highest - lowest;
	PixelCounts result;
	result.pixelArea = size.x() * size.y() / (pixels * pixels);
	for (auto& point: points)
		point = {(point.x() - lowest.x()) / size.x() * pixels, (point.y() - lowest.y()) / size.y() * pixels, point.z()};
	const size_t cells = ExposureRaster::resolution * ExposureRaster::resolution;
	std::vector<double> depth(cells, infinity);
	std::vector<uint32_t> owner(cells, none);
	std::vector<uint32_t> stamp(cells, none);
	result.seen.assign(iParts, 0);
	result.covered.assign(iParts, 0);
	for (const auto& triangle: iTriangles) {
		const auto& a = points[triangle.vertices[0]];
		auto b = points[triangle.vertices[1]];
		auto c = points[triangle.vertices[2]];
		const auto rowMin = std::min({a.y(), b.y(), c.y()});
		const auto rowMax = std::max({a.y(), b.y(), c.y()});
		const auto columnMin = std::min({a.x(), b.x(), c.x()});
		const auto columnMax = std::max({a.x(), b.x(), c.x()});
		const int64_t last = ExposureRaster::resolution - 1;
		const auto row0 = std::max(static_cast<int64_t>(std::ceil(rowMin - 0.5)), int64_t{0});
		const auto row1 = std::min(static_cast<int64_t>(std::floor(rowMax - 0.5)), last);
		const auto column0 = std::max(static_cast<int64_t>(std::ceil(columnMin - 0.5)), int64_t{0});
		const auto column1 = std::min(static_cast<int64_t>(std::floor(columnMax - 0.5)), last);
		double area = (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
		if (std::abs(area) < minArea)
			continue;
		if (area < 0.0) {
			std::swap(b, c);
			area = -area;
		}
		for (int64_t row = row0; row <= row1; ++row) {
			const double y = static_cast<double>(row) + 0.5;
			for (int64_t column = column0; column <= column1; ++column) {
				const double x = static_cast<double>(column) + 0.5;
				const double weightA = (c.x() - b.x()) * (y - b.y()) - (c.y() - b.y()) * (x - b.x());
				const double weightB = (a.x() - c.x()) * (y - c.y()) - (a.y() - c.y()) * (x - c.x());
				const double weightC = (b.x() - a.x()) * (y - a.y()) - (b.y() - a.y()) * (x - a.x());
				if (weightA < -tolerance || weightB < -tolerance || weightC < -tolerance)
					continue;
				const auto pixel = static_cast<size_t>(row) * ExposureRaster::resolution + static_cast<size_t>(column);
				if (stamp[pixel] != triangle.part) {
					stamp[pixel] = triangle.part;
					++result.covered[triangle.part];
				}
				const double pixelDepth = (weightA * a.z() + weightB * b.z() + weightC * c.z()) / area;
				if (pixelDepth < depth[pixel]) {
					depth[pixel] = pixelDepth;
					owner[pixel] = triangle.part;
				}
			}
		}
	}
	for (const auto part: owner)
		if (part != none)
			++result.seen[part];
	return result;
}

}// namespace

TEST(ExposureRaster, TheRasterMatchesAPlainPixelLoop) {
	std::vector<math::vec3f> vertices;
	std::vector<ExposureTriangle> triangles;
	const auto addTriangle = [&](const std::array<math::vec3f, 3>& iCorners, const uint32_t iPart) -> void {
		const auto first = static_cast<uint32_t>(vertices.size());
		vertices.insert(vertices.end(), iCorners.begin(), iCorners.end());
		triangles.push_back({.vertices = {first, first + 1, first + 2}, .part = iPart});
	};
	// Part 0: a plate behind everything, covering the whole raster.
	addTriangle({math::vec3f{-1.f, -1.f, 10.f}, math::vec3f{11.f, -1.f, 10.f}, math::vec3f{11.f, 11.f, 10.f}}, 0);
	addTriangle({math::vec3f{-1.f, -1.f, 10.f}, math::vec3f{11.f, 11.f, 10.f}, math::vec3f{-1.f, 11.f, 10.f}}, 0);
	// Part 1: a tiny triangle, an edge-on one, a thin sliver, and one at the depth of part 2.
	addTriangle({math::vec3f{5.f, 5.f, 1.f}, math::vec3f{5.01f, 5.f, 1.f}, math::vec3f{5.f, 5.01f, 1.f}}, 1);
	addTriangle({math::vec3f{2.f, 2.f, 3.f}, math::vec3f{4.f, 4.f, 3.f}, math::vec3f{6.f, 6.f, 3.f}}, 1);
	addTriangle({math::vec3f{2.f, 2.f, 3.f}, math::vec3f{4.f, 4.0001f, 3.f}, math::vec3f{6.f, 6.f, 3.f}}, 1);
	addTriangle({math::vec3f{-1.f, -1.f, 1.f}, math::vec3f{12.f, -1.f, 1.f}, math::vec3f{-1.f, 12.f, 1.f}}, 1);
	// Part 2: same depth as part 1 over its middle, one of them given clockwise.
	addTriangle({math::vec3f{3.f, 1.f, 1.f}, math::vec3f{9.f, 1.f, 1.f}, math::vec3f{3.f, 9.f, 1.f}}, 2);
	addTriangle({math::vec3f{9.f, 9.f, 2.f}, math::vec3f{1.f, 9.f, 2.f}, math::vec3f{9.f, 1.f, 2.f}}, 2);
	// Part 3: pseudo-random triangles at half-unit depths, so that depths tie.
	uint32_t state = 12345u;
	const auto random = [&state]() -> float {
		state = state * 1664525u + 1013904223u;
		return static_cast<float>(state >> 8) / static_cast<float>(1u << 24);
	};
	for (uint32_t index = 0; index < 20; ++index) {
		const float x = random() * 10.f;
		const float y = random() * 10.f;
		const float z = std::floor(random() * 4.f) * 0.5f;
		const float reach = random() * 6.f;
		addTriangle({math::vec3f{x, y, z}, math::vec3f{x + reach, y, z}, math::vec3f{x, y + reach, z}}, 3);
	}
	constexpr size_t parts = 4;
	ExposureRaster raster;
	std::vector<PartArea> areas;
	raster.measure(vertices, triangles, parts, {0.0, 0.0, 1.0}, nullptr, areas);
	const auto expected = pixelCounts(vertices, triangles, parts);
	ASSERT_EQ(areas.size(), parts);
	uint64_t total = 0;
	for (size_t part = 0; part < parts; ++part) {
		EXPECT_EQ(static_cast<uint64_t>(std::llround(areas[part].area / expected.pixelArea)), expected.seen[part]);
		EXPECT_EQ(static_cast<uint64_t>(std::llround(areas[part].silhouette / expected.pixelArea)),
				  expected.covered[part]);
		total += expected.seen[part];
	}
	EXPECT_GT(total, 0u);
}
