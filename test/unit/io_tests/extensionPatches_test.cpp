/**
 * @file extensionPatches_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <data/assets/pack/ExtensionManifest.h>
#include <data/assets/pack/ExtensionPack.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <data/table/DataTable.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::data::assets::pack;
using namespace owl::data::table;

namespace {

auto makeTable() -> DataTable {
	DataTable table;
	table.columns = {{.name = "cost", .type = ColumnType::Integer, .choices = {}, .table = {}},
					 {.name = "damage", .type = ColumnType::Float, .choices = {}, .table = {}},
					 {.name = "label", .type = ColumnType::Text, .choices = {}, .table = {}},
					 {.name = "locked", .type = ColumnType::Bool, .choices = {}, .table = {}}};
	table.rows = {{.key = "arrow", .cells = {int64_t{10}, 2.5, std::string{"Arrow"}, false}},
				  {.key = "cannon", .cells = {int64_t{50}, 8.0, std::string{"Cannon"}, true}}};
	return table;
}

auto cellOf(const DataTable& iTable, const std::string& iRow, const std::string& iColumn) -> CellValue {
	const auto* cell = iTable.getCell(iRow, iColumn);
	return cell != nullptr ? *cell : CellValue{std::string{"<missing>"}};
}

auto manifestOf(const std::string& iId) -> ExtensionManifest {
	return ExtensionManifest{.id = iId,
							 .name = {},
							 .version = {},
							 .kind = ExtensionKind::Data,
							 .loadOrder = 0,
							 .author = {},
							 .description = {},
							 .dependencies = {},
							 .script = {}};
}

class ExtensionPatches : public testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }

	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(ExtensionPatches, TheManifestReaderIgnoresUnknownKeys) {
	const auto manifest = ExtensionManifest::parse("FormatVersion: 1\n"
												   "OwlExtension:\n"
												   "  id: demo.future\n"
												   "  futureKey: {a: 1}\n"
												   "  dependencies:\n"
												   "    - id: base\n"
												   "      version: 1.0\n"
												   "      someday: yes\n",
												   "test");
	ASSERT_TRUE(manifest.has_value());
	EXPECT_EQ(manifest->id, "demo.future");
	ASSERT_EQ(manifest->dependencies.size(), 1u);
	EXPECT_FALSE(manifest->dependencies.front().maxVersion.has_value());
	EXPECT_TRUE(manifest->patches.empty());
	EXPECT_TRUE(manifest->conflicts.empty());
}

TEST_F(ExtensionPatches, PatchesConflictsAndMaxVersionRoundTrip) {
	auto manifest = manifestOf("demo.balance");
	manifest.dependencies = {{.id = "base",
							  .minVersion = *ExtensionVersion::parse("1.0"),
							  .maxVersion = ExtensionVersion::parse("2.5.1")}};
	manifest.conflicts = {"demo.other", "demo.third"};
	manifest.patches = {
			{.resource = "data/towers.owltable",
			 .patch = {.row = "arrow", .field = "cost", .operation = PatchOperation::Multiply, .value = 1.5}},
			{.resource = "data/towers.owltable",
			 .patch = {.row = "arrow", .field = "label", .operation = PatchOperation::Set, .value = std::string{"42"}}},
			{.resource = "data/towers.owltable",
			 .patch = {.row = "cannon", .field = {}, .operation = PatchOperation::Remove, .value = int64_t{0}}},
			{.resource = "data/towers.owltable",
			 .patch = {.row = "ballista", .field = "locked", .operation = PatchOperation::Set, .value = true}}};
	const auto parsed = ExtensionManifest::parse(manifest.serialize(), "roundtrip");
	ASSERT_TRUE(parsed.has_value());
	EXPECT_EQ(*parsed, manifest);
	EXPECT_EQ(std::get<std::string>(parsed->patches[1].patch.value), "42");
}

TEST_F(ExtensionPatches, AnInvalidPatchRefusesTheManifest) {
	const auto parse = [](const std::string& iPatch) -> std::optional<ManifestError> {
		const auto manifest = ExtensionManifest::parse("OwlExtension:\n  id: a\n  patches:\n" + iPatch, "test");
		return manifest ? std::nullopt : std::optional{manifest.error()};
	};
	EXPECT_EQ(parse("    - {resource: t.owltable, row: r, field: f, operation: explode, value: 1}\n"),
			  ManifestError::InvalidPatch);
	EXPECT_EQ(parse("    - {resource: t.owltable, row: r, field: f, operation: set}\n"), ManifestError::InvalidPatch);
	EXPECT_EQ(parse("    - {row: r, field: f, operation: set, value: 1}\n"), ManifestError::InvalidPatch);
	EXPECT_FALSE(parse("    - {resource: t.owltable, row: r, operation: remove}\n").has_value());
}

TEST_F(ExtensionPatches, EveryOperationChangesTheTable) {
	auto table = makeTable();
	EXPECT_TRUE(applyPatch(table,
						   {.row = "arrow", .field = "cost", .operation = PatchOperation::Set, .value = int64_t{12}}));
	EXPECT_EQ(std::get<int64_t>(cellOf(table, "arrow", "cost")), 12);
	EXPECT_TRUE(applyPatch(table,
						   {.row = "arrow", .field = "cost", .operation = PatchOperation::Add, .value = int64_t{3}}));
	EXPECT_EQ(std::get<int64_t>(cellOf(table, "arrow", "cost")), 15);
	EXPECT_TRUE(applyPatch(table,
						   {.row = "arrow", .field = "damage", .operation = PatchOperation::Multiply, .value = 2.0}));
	EXPECT_DOUBLE_EQ(std::get<double>(cellOf(table, "arrow", "damage")), 5.0);
	EXPECT_TRUE(
			applyPatch(table, {.row = "arrow", .field = "cost", .operation = PatchOperation::Multiply, .value = 1.5}));
	EXPECT_EQ(std::get<int64_t>(cellOf(table, "arrow", "cost")), 23);
	EXPECT_TRUE(applyPatch(
			table, {.row = "arrow", .field = "label", .operation = PatchOperation::Add, .value = std::string{"+"}}));
	EXPECT_EQ(std::get<std::string>(cellOf(table, "arrow", "label")), "Arrow+");
	EXPECT_TRUE(applyPatch(table,
						   {.row = "cannon", .field = {}, .operation = PatchOperation::Remove, .value = int64_t{0}}));
	EXPECT_FALSE(table.findRow("cannon").has_value());
	EXPECT_TRUE(applyPatch(
			table, {.row = "ballista", .field = "cost", .operation = PatchOperation::Set, .value = int64_t{90}}));
	EXPECT_EQ(std::get<int64_t>(cellOf(table, "ballista", "cost")), 90);
}

TEST_F(ExtensionPatches, ABadPatchChangesNothing) {
	auto table = makeTable();
	const auto before = table;
	EXPECT_FALSE(applyPatch(
			table, {.row = "arrow", .field = "nothing", .operation = PatchOperation::Set, .value = int64_t{1}}));
	EXPECT_FALSE(applyPatch(
			table, {.row = "missing", .field = "cost", .operation = PatchOperation::Add, .value = int64_t{1}}));
	EXPECT_FALSE(applyPatch(table,
							{.row = "missing", .field = {}, .operation = PatchOperation::Remove, .value = int64_t{0}}));
	EXPECT_FALSE(applyPatch(
			table, {.row = "arrow", .field = "locked", .operation = PatchOperation::Multiply, .value = int64_t{2}}));
	EXPECT_EQ(table, before);
}

TEST_F(ExtensionPatches, ThePatchesOfTwoPacksStackInLoadOrder) {
	auto table = makeTable();
	const auto first = TablePatch{.row = "arrow", .field = "cost", .operation = PatchOperation::Multiply, .value = 2.0};
	const auto second =
			TablePatch{.row = "arrow", .field = "cost", .operation = PatchOperation::Add, .value = int64_t{1}};
	std::ignore = applyPatch(table, first);
	std::ignore = applyPatch(table, second);
	EXPECT_EQ(std::get<int64_t>(cellOf(table, "arrow", "cost")), 21);
}

TEST_F(ExtensionPatches, ADependencyTooNewLeavesThePackOut) {
	auto base = manifestOf("base");
	base.version = *ExtensionVersion::parse("3.0.0");
	auto fits = manifestOf("fits");
	fits.dependencies = {{.id = "base", .minVersion = {}, .maxVersion = ExtensionVersion::parse("3.0.0")}};
	auto tooNew = manifestOf("too.new");
	tooNew.dependencies = {{.id = "base", .minVersion = {}, .maxVersion = ExtensionVersion::parse("2.9.9")}};
	const std::vector manifests{base, fits, tooNew};
	const auto resolution = resolveLoadOrder(manifests);
	EXPECT_EQ(resolution.order.size(), 2u);
	ASSERT_EQ(resolution.issues.size(), 1u);
	EXPECT_EQ(resolution.issues.front().id, "too.new");
	EXPECT_EQ(resolution.issues.front().error, ExtensionLoadError::DependencyTooNew);
}

TEST_F(ExtensionPatches, AConflictingPackIsLeftOut) {
	auto first = manifestOf("first");
	auto second = manifestOf("second");
	second.conflicts = {"first", "absent"};
	const std::vector manifests{first, second};
	const auto resolution = resolveLoadOrder(manifests);
	ASSERT_EQ(resolution.order.size(), 1u);
	EXPECT_EQ(manifests[resolution.order.front()].id, "first");
	ASSERT_EQ(resolution.issues.size(), 1u);
	EXPECT_EQ(resolution.issues.front().error, ExtensionLoadError::Conflict);
	EXPECT_EQ(resolution.issues.front().detail, "first");
	EXPECT_FALSE(describe(ExtensionLoadError::DependencyTooNew).empty());
	EXPECT_FALSE(describe(ExtensionLoadError::Conflict).empty());
	EXPECT_FALSE(describe(ManifestError::InvalidPatch).empty());
}
