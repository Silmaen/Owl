/**
 * @file ScatterModels_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/task/Scheduler.h>
#include <renderer/PlanetScatter.h>
#include <scene/render/ScatterModels.h>

#include <cstddef>
#include <vector>

using namespace owl;

namespace {

// Cells on a row, their objects one metre apart.
auto makeCells(const size_t iCells, const size_t iObjects) -> std::vector<renderer::PlanetScatterCell> {
	std::vector<renderer::PlanetScatterCell> cells(iCells);
	for (auto& cell: cells)
		for (size_t index = 0; index < iObjects; ++index)
			cell.instances.push_back({.offset = {static_cast<float>(index), 0.f, 0.f}});
	return cells;
}

void addCells(scene::render::ScatterModels& ioModels, const std::vector<renderer::PlanetScatterCell>& iCells) {
	ioModels.clear();
	for (size_t index = 0; index < iCells.size(); ++index) {
		const math::vec3 centre{0.f, static_cast<float>(index), 0.f};
		ioModels.addCell(iCells[index], centre, centre * -1.f);
	}
}

}// namespace

TEST(ScatterModels, keepsTheObjectsWithinReachAndShrinksTheLast) {
	const auto cells = makeCells(1, 20);
	scene::render::ScatterModels models;
	addCells(models, cells);
	models.compute({.reach = 10.f, .fadeReach = 10.f}, nullptr);
	const auto& drawn = models.getModels().front();
	// The one at ten metres has shrunk to nothing.
	ASSERT_EQ(drawn.size(), 10u);
	EXPECT_FLOAT_EQ(drawn[3](0, 3), 3.f);
	EXPECT_FLOAT_EQ(drawn[3](0, 0), 1.f);
	models.compute({.reach = 9.5f, .fadeReach = 9.5f}, nullptr);
	EXPECT_NEAR(models.getModels().front().back()(1, 1), 0.5f / 0.95f, 1e-4f);
	models.clear();
	models.compute({.reach = 10.f, .fadeReach = 10.f}, nullptr);
	EXPECT_TRUE(models.getModels().front().empty());
}

TEST(ScatterModels, aTurnedPlanetTurnsItsObjectsAndAnEmptyCellDrawsNothing) {
	std::vector<renderer::PlanetScatterCell> cells(2);
	cells[1].instances.push_back({.offset = {3.f, 0.f, 0.f}});
	// The planet turned a quarter about Z, its cell fifty metres away.
	const scene::render::ScatterView view{.axisX = {0.f, 1.f, 0.f},
										  .axisY = {-1.f, 0.f, 0.f},
										  .reach = 100.f,
										  .fadeReach = 100.f};
	scene::render::ScatterModels models;
	for (const auto& cell: cells) models.addCell(cell, {50.f, 0.f, 0.f}, {0.f, 50.f, 0.f});
	models.compute(view, nullptr);
	ASSERT_EQ(models.getModels().front().size(), 1u);
	const auto& model = models.getModels().front().front();
	EXPECT_FLOAT_EQ(model(0, 3), 50.f);
	EXPECT_FLOAT_EQ(model(1, 3), 3.f);
	EXPECT_FLOAT_EQ(model(1, 0), 1.f);
	EXPECT_FLOAT_EQ(model(0, 1), -1.f);
}

TEST(ScatterModels, aShorterReachOfThePassCutsTheOneOfTheRule) {
	const auto cells = makeCells(1, 20);
	scene::render::ScatterModels models;
	addCells(models, cells);
	models.compute({.reach = 5.f, .fadeReach = 20.f}, nullptr);
	EXPECT_EQ(models.getModels().front().size(), 5u);
	EXPECT_FLOAT_EQ(models.getModels().front().back()(0, 0), 1.f);
}

TEST(ScatterModels, theWorkersGiveTheSameMatricesInTheSameOrder) {
	const auto cells = makeCells(40, 300);
	ASSERT_GE(cells.size() * 300, scene::render::ScatterModels::g_parallelObjects);
	const scene::render::ScatterView view{.reach = 200.f, .fadeReach = 250.f};
	scene::render::ScatterModels serial;
	addCells(serial, cells);
	serial.compute(view, nullptr);
	core::task::Scheduler scheduler;
	scene::render::ScatterModels shared;
	for (int pass = 0; pass < 2; ++pass) {
		addCells(shared, cells);
		shared.compute(view, &scheduler);
		ASSERT_EQ(shared.getModels().front().size(), serial.getModels().front().size());
		EXPECT_TRUE(shared.getModels() == serial.getModels());
	}
}
