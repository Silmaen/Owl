/**
 * @file ScatterCullingPass_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <data/geometry/MeshLoader.h>
#include <math/Frustum.h>
#include <math/matrixCreation.h>
#include <renderer/MeshCache.h>
#include <renderer/PlanetScatter.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer3D.h>
#include <renderer/RendererMesh.h>
#include <renderer/gpu/RenderDevice.h>
#include <renderer/utils/ImpostorAtlas.h>
#include <renderer/utils/MeshCullingPass.h>
#include <renderer/utils/ScatterCullingPass.h>
#include <scene/render/ScatterModels.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

using namespace owl;
using namespace owl::renderer;
using utils::ImpostorAtlas;
using utils::ScatterCullingPass;
using utils::ScatterView;

namespace {

// Objects one metre apart on the Z axis, around the centre of their cell.
auto makeCell(const size_t iObjects) -> shared<const PlanetScatterCell> {
	auto cell = mkShared<PlanetScatterCell>();
	const float half = static_cast<float>(iObjects) * 0.5f;
	for (size_t index = 0; index < iObjects; ++index)
		cell->instances.push_back({.offset = {0.f, 0.f, static_cast<float>(index) - half}});
	cell->extent = static_cast<double>(half);
	return cell;
}

// Null backend and a sphere with two reduced levels, drawn under 0.4 and 0.2 of the screen.
class ScatterCulling : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_renderer = mkUniq<Renderer>(gpu::RenderAPI::Type::Null);
		mp_renderer->getDevice().init();
		mp_renderer->get3D().init();
		auto loaded =
				data::geometry::MeshLoader::loadMesh(test::getTestAssetsPath("render_tests") / "meshes" / "sphere.glb");
		const data::geometry::LodSettings lods{.levelCount = 2, .reduction = 0.5f, .screenSize = 0.4f};
		mp_mesh = mkShared<MeshResource>(*mp_renderer, "sphere.glb", loaded, lods);
		loaded.materials.front().alphaMode = data::geometry::MeshMaterial::AlphaMode::Blend;
		mp_blended = mkUniq<MeshResource>(*mp_renderer, "sphere.glb", loaded, lods);
		m_culling.init(mp_renderer->getDevice());
		m_pass.init(mp_renderer->getDevice(), m_culling);
	}

	void TearDown() override {
		m_pass.shutdown();
		m_culling.shutdown();
		mp_mesh.reset();
		mp_blended.reset();
		mp_renderer->get3D().shutdown();
		mp_renderer.reset();
		core::Log::invalidate();
	}

	// An eye looking along -Z, one unit of size filling the screen at one metre.
	[[nodiscard]] auto view() const -> ScatterView {
		return {.depthRow = {0.f, 0.f, -1.f, 0.f},
				.sizeScale = 1.f,
				.reach = 2000.f,
				.fadeReach = 2000.f,
				.mesh = mp_mesh.get()};
	}

	void queueAndCull(const std::vector<ScatterCullingPass::Cell>& iCells) {
		m_pass.clear();
		m_pass.queue(view(), *mp_mesh, 7, iCells);
		// Nothing is chosen without compute, the records are written.
		EXPECT_FALSE(m_pass.cull(math::Frustum::fromViewProjection(math::identity<float, 4>()), false));
	}

	/// The renderer of the test.
	uniq<Renderer> mp_renderer;
	/// The opaque mesh.
	shared<MeshResource> mp_mesh;
	/// The same one, blended.
	uniq<MeshResource> mp_blended;
	/// Holds the occlusion pyramid.
	utils::MeshCullingPass m_culling;
	/// The pass under test.
	ScatterCullingPass m_pass;
};

}// namespace

TEST_F(ScatterCulling, aCellFarEnoughTakesOneLevel) {
	ASSERT_EQ(mp_mesh->getLodCount(), 2u);
	const auto cell = makeCell(40);
	const auto levelsAt = [&](const float iDistance) -> utils::ScatterLevels {
		return utils::getScatterLevels(view(), *cell, {0.f, 0.f, -iDistance}, {0.f, 0.f, iDistance});
	};
	const auto far = levelsAt(1000.f);
	EXPECT_EQ(far.first, 2u);
	EXPECT_EQ(far.last, 2u);
	// The eye inside the cell: every level.
	const auto near = levelsAt(0.f);
	EXPECT_EQ(near.first, 0u);
	EXPECT_EQ(near.last, 2u);
	auto plain = view();
	plain.mesh = nullptr;
	EXPECT_EQ(utils::getScatterLevels(plain, *cell, {0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}).last, 0u);
}

TEST_F(ScatterCulling, theMatricesTakeTheLevelOfEachObject) {
	const auto cell = makeCell(40);
	const auto& geometry = mp_mesh->getGeometry();
	const float radius = (geometry.boundsMax - geometry.boundsMin).norm() * 0.5f;
	const auto pass = view();
	for (const float distance: {21.f, 23.f, 26.f, 60.f, 1900.f}) {
		const math::vec3 centre{0.f, 0.f, -distance};
		const auto levels = utils::getScatterLevels(pass, *cell, centre, centre * -1.f);
		std::array<size_t, 3> expected{};
		for (const auto& object: cell->instances) {
			const float depth = distance - object.offset.z();
			const size_t level = mp_mesh->selectLod(radius * pass.getFade(depth) / depth);
			EXPECT_GE(level, levels.first);
			EXPECT_LE(level, levels.last);
			++expected[level];
		}
		scene::render::ScatterModels models;
		models.addCell(*cell, centre, centre * -1.f);
		models.compute(pass, nullptr);
		for (size_t level = 0; level < expected.size(); ++level)
			EXPECT_EQ(models.getModels()[level].size(), expected[level]) << distance << " m, level " << level;
	}
}

TEST_F(ScatterCulling, theObjectsGoToPagesAndTheEmptyCellsAreLeftOut) {
	queueAndCull({});
	EXPECT_TRUE(m_pass.getPages().empty());
	const math::vec3 centre{0.f, 0.f, -1000.f};
	queueAndCull({{.placed = makeCell(0), .centre = centre, .eye = centre * -1.f},
				  {.placed = nullptr, .centre = centre, .eye = centre * -1.f}});
	EXPECT_TRUE(m_pass.getRules().empty());
	const auto cell = makeCell(130);
	queueAndCull({{.placed = cell, .centre = centre, .eye = centre * -1.f}});
	const auto pages = m_pass.getPages();
	ASSERT_EQ(pages.size(), 3u);
	EXPECT_EQ(pages[1].first, 64u);
	EXPECT_EQ(pages[1].slot, 64u);
	EXPECT_EQ(pages[2].count, 2u);
	EXPECT_EQ(m_pass.getObjectCount(), 130u);
	// The whole cell is at the coarsest level: no command for the others.
	ASSERT_EQ(m_pass.getRules().size(), 1u);
	const auto& rule = m_pass.getRules().front();
	EXPECT_EQ(rule.entityId, 7);
	EXPECT_EQ(rule.levels[0].commandCount, 0u);
	EXPECT_EQ(rule.levels[2].commandCount, m_pass.getDraws().size());
	EXPECT_EQ(m_pass.getDraws().size(), mp_mesh->getSubmeshes().size());
}

TEST_F(ScatterCulling, aCellIsUploadedOnce) {
	const math::vec3 centre{0.f, 0.f, -1000.f};
	const ScatterCullingPass::Cell small{.placed = makeCell(130), .centre = centre, .eye = centre * -1.f};
	for (int pass = 0; pass < 3; ++pass) queueAndCull({small});
	EXPECT_EQ(m_pass.getUploadedCount(), 130u);
	// A buffer too small is replaced, the cells drawn lately going with it.
	const ScatterCullingPass::Cell large{.placed = makeCell(20000), .centre = centre, .eye = centre * -1.f};
	queueAndCull({large});
	EXPECT_EQ(m_pass.getUploadedCount(), 130u + 20130u);
	EXPECT_EQ(m_pass.getPages().front().first, 130u);
	queueAndCull({large, small});
	EXPECT_EQ(m_pass.getUploadedCount(), 130u + 20130u);
	EXPECT_EQ(m_pass.getPages().back().first, 128u);
}

TEST_F(ScatterCulling, blendedMeshesAreLeftToTheCpu) {
	EXPECT_FALSE(m_pass.isGpu());
	EXPECT_TRUE(ScatterCullingPass::canDraw(*mp_mesh));
	EXPECT_FALSE(ScatterCullingPass::canDraw(*mp_blended));
}

TEST_F(ScatterCulling, aCardTakesTheCellOfTheNearestDirection) {
	const auto expectCell = [](const math::vec3& iDirection, const uint32_t iRow, const uint32_t iColumn) -> void {
		const auto cell = ImpostorAtlas::getCell(iDirection);
		EXPECT_EQ(cell.row, iRow);
		EXPECT_EQ(cell.column, iColumn);
	};
	expectCell({0.f, 0.f, 5.f}, 1, 0);
	expectCell({0.1f, 0.3f, 1.f}, 1, 0);
	expectCell({2.f, 0.f, 0.f}, 1, 2);
	expectCell({-2.f, 0.f, 0.f}, 1, 6);
	expectCell({0.f, 1.f, -1.f}, 2, 4);
	expectCell({0.f, -1.f, 1.f}, 0, 0);
	expectCell({0.f, 0.f, 0.f}, 1, 0);
	EXPECT_EQ(ImpostorAtlas::getTile({.row = 2, .column = 3}), 3 + 2 * 65536);
	EXPECT_TRUE(ImpostorAtlas::canCapture(*mp_mesh));
	EXPECT_FALSE(ImpostorAtlas::canCapture(*mp_blended));
}

TEST_F(ScatterCulling, theObjectsPastTheImpostorDistanceAreCards) {
	const ImpostorAtlas atlas{mp_mesh, ImpostorAtlas::getFileParts(*mp_mesh), 16, false};
	auto pass = view();
	pass.impostor = &atlas;
	pass.impostorDistance = 100.f;
	const auto cell = makeCell(40);
	const math::vec3 centre{0.f, 0.f, -100.f};
	scene::render::ScatterModels models;
	models.addCell(*cell, centre, centre * -1.f);
	models.compute(pass, nullptr);
	const auto countModels = [&models]() -> size_t {
		const auto& levels = models.getModels();
		return std::accumulate(levels.begin(), levels.end(), size_t{0},
							   [](const size_t iSum, const auto& iLevel) -> size_t { return iSum + iLevel.size(); });
	};
	// The objects stand from 81 to 120 metres of the eye, the one at 100 metres a card.
	const auto& cards = models.getCards();
	ASSERT_EQ(cards.models.size(), 21u);
	EXPECT_EQ(cards.tiles.size(), 21u);
	EXPECT_EQ(countModels(), 19u);
	// Seen from Z: the front cell of the middle row, the quad as large as the sphere around the mesh.
	EXPECT_EQ(cards.tiles.front(), ImpostorAtlas::getTile({.row = 1, .column = 0}));
	EXPECT_NEAR(cards.models.front()(0, 0), atlas.getRadius(), 1e-4f);
	EXPECT_NEAR(cards.models.front()(1, 1), atlas.getRadius(), 1e-4f);
	EXPECT_NEAR(cards.models.front()(2, 3), -120.f, 1e-3f);
	// Never, without a distance.
	pass.impostorDistance = 0.f;
	models.compute(pass, nullptr);
	EXPECT_TRUE(models.getCards().models.empty());
	EXPECT_EQ(countModels(), 40u);
}

TEST_F(ScatterCulling, theCardsOfARuleTakeOneCommand) {
	mp_renderer->getMesh().init();
	{
		ImpostorAtlas atlas{mp_mesh, ImpostorAtlas::getFileParts(*mp_mesh), 16, false};
		EXPECT_FALSE(atlas.isCaptured());
		atlas.capture(*mp_renderer, true);
		EXPECT_FALSE(atlas.isCaptured());
		atlas.capture(*mp_renderer);
		ASSERT_TRUE(atlas.isCaptured());
		auto pass = view();
		pass.impostor = &atlas;
		pass.impostorDistance = 100.f;
		const auto queueAt = [&](const float iDistance) -> const ScatterCullingPass::Rule& {
			const math::vec3 centre{0.f, 0.f, -iDistance};
			const std::vector<ScatterCullingPass::Cell> cells{
					{.placed = makeCell(40), .centre = centre, .eye = centre * -1.f}};
			m_pass.clear();
			m_pass.queue(pass, *mp_mesh, 7, cells);
			return m_pass.getRules().front();
		};
		const auto& far = queueAt(1000.f);
		EXPECT_FLOAT_EQ(far.boxMax.w(), 100.f);
		EXPECT_EQ(far.card.commandCount, 1u);
		for (const auto& level: far.levels) EXPECT_EQ(level.commandCount, 0u);
		EXPECT_EQ(m_pass.getDraws().size(), 1u);
		// Across the distance: the cards besides the levels the objects may take.
		const auto& across = queueAt(100.f);
		EXPECT_EQ(across.card.commandCount, 1u);
		EXPECT_GT(m_pass.getDraws().size(), 1u);
		EXPECT_EQ(queueAt(50.f).card.commandCount, 0u);
		m_pass.clear();
	}
	mp_renderer->getMesh().shutdown();
}
