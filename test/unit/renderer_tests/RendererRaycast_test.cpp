/**
 * @file RendererRaycast_test.cpp
 * @author Silmaen
 * @date 04/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <math/Transform.h>
#include <math/YamlSerializers.h>
#include <math/linAlgebra.h>
#include <math/trigonometry.h>
#include <renderer/CameraOrtho.h>
#include <renderer/ClipSpace.h>
#include <renderer/RenderLayerFactory.h>
#include <renderer/Renderer.h>
#include <renderer/RendererRaycast.h>
#include <scene/TilemapAsset.h>
#include <scene/Tileset.h>
#include <scene/component/Tilemap.h>

#include "core/YamlEmitter.h"
#include "renderer/RaycastProjection.h"
#include "renderer/RendererMeshLayer.h"
#include "renderer/RendererParticlesLayer.h"
#include "renderer/RendererRaycastLayer.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>
#include <utility>

using namespace owl;
using owl::renderer::Camera;
using owl::renderer::CameraOrtho;
using owl::renderer::RaycastConfig;
using owl::renderer::RaycastDynamicWallData;
using owl::renderer::RaycastSpriteData;
using owl::renderer::Renderer;
using owl::renderer::RendererMeshLayer;
using owl::renderer::RendererParticlesLayer;
namespace raycast = owl::renderer::raycast;
using owl::renderer::RendererRaycastLayer;
using owl::renderer::RenderLayerFactory;
using owl::scene::TilemapAsset;
using owl::scene::Tileset;
using owl::scene::component::TilemapLayer;

namespace {

// The renderer of the running test.
shared<Renderer> g_renderer;

auto rend() -> Renderer& { return *g_renderer; }

auto makeSpriteTexture() -> shared<owl::renderer::gpu::Texture2D> {
	return owl::renderer::gpu::Texture2D::create(
			rend().getDevice(),
			owl::renderer::gpu::Texture::Specification{.size = {16, 16},
													   .format = owl::renderer::gpu::ImageFormat::Rgba8});
}

/**
 * @brief
 *  Test-only `RaycastConfig` builder.
 *
 * Wraps value-init + per-field assignment so the call sites stay one-line
 * without designated-init lists — clang's `-Wmissing-designated-field-initializers`
 * fires on every omitted field in a partial designated init, even when the
 * struct field has a default member initializer. Tests only care about
 * `fovDegrees` / `maxDistance` / `numRays`; every other field keeps its
 * struct default.
 * @param[in] iFov Horizontal FOV in degrees.
 * @param[in] iMaxDist Max DDA distance in cells.
 * @param[in] iNumRays Number of rays (= screen columns).
 * @return The populated config.
 */
auto makeTestConfig(const float iFov, const float iMaxDist, const uint32_t iNumRays) -> RaycastConfig {
	RaycastConfig cfg;
	cfg.fovDegrees = iFov;
	cfg.maxDistance = iMaxDist;
	cfg.numRays = iNumRays;
	return cfg;
}
}// namespace

namespace {
/// Build a simple `TilemapAsset` filled with a single-row corridor of walls along
/// the +X axis at cellY = 5, 16 cells wide × 16 cells tall, cellSize = 1.
auto makeCorridorTilemap() -> TilemapAsset {
	TilemapAsset tm;
	tm.width = 16;
	tm.height = 16;
	tm.cellSize = 1.f;

	auto tileset = mkShared<Tileset>();
	tileset->columns = 4;
	tileset->rows = 4;
	tileset->tileWidth = 16;
	tileset->tileHeight = 16;
	tileset->tiles.resize(tileset->tileCount());
	tileset->texture = renderer::gpu::Texture2D::create(
			rend().getDevice(),
			renderer::gpu::Texture::Specification{.size = {64, 64}, .format = renderer::gpu::ImageFormat::Rgba8});
	tm.tileset = tileset;

	TilemapLayer layer;
	layer.name = "walls";
	layer.visible = true;
	layer.parallax = math::vec2{1.f, 1.f};
	layer.resize({tm.width, tm.height});
	// Fill the row at y=5 with wall tiles (tile index 1) — that's the one row that
	// will produce hits when the camera looks along +Y from below.
	for (uint32_t x = 0; x < tm.width; ++x) layer.setTile(x, 5u, 1);
	tm.layers.push_back(std::move(layer));
	return tm;
}

/// Initialise the Null backend, the Renderer, Renderer2D, and RendererRaycast.
auto bootRendererStack() -> void {
	core::Log::init(core::Log::Level::Off);
	g_renderer = mkShared<Renderer>(renderer::gpu::RenderAPI::Type::Null);
	rend().init();
}

auto teardownRendererStack() -> void {
	rend().shutdown();
	g_renderer.reset();
	core::Log::invalidate();
}

// Boots the renderer stack for each test and shuts it down even when an assertion ends the test early: a renderer
// left to the static destructors would outlive the descriptor registry it releases from.
class RendererRaycast : public testing::Test {
protected:
	void SetUp() override { bootRendererStack(); }
	void TearDown() override { teardownRendererStack(); }
};

}// namespace

TEST_F(RendererRaycast, factoryRegistersRendererRaycastTypeKey) {
	EXPECT_TRUE(RenderLayerFactory::hasType("RendererRaycast"));
	const auto layer = RenderLayerFactory::create("RendererRaycast", "world");
	ASSERT_NE(layer, nullptr);
	EXPECT_STREQ(layer->getTypeKey(), "RendererRaycast");
	EXPECT_EQ(layer->getName(), "world");
}

TEST_F(RendererRaycast, applyConfigParsesYaml) {
	auto layerBase = RenderLayerFactory::create("RendererRaycast", "world");
	ASSERT_NE(layerBase, nullptr);
	auto* layer = dynamic_cast<RendererRaycastLayer*>(layerBase.get());
	ASSERT_NE(layer, nullptr);

	core::YamlEmitter cfg;
	cfg << core::yaml::BeginMap;
	cfg << core::yaml::Key << "Fov" << core::yaml::Value << 90.f;
	cfg << core::yaml::Key << "MaxDistance" << core::yaml::Value << 32.f;
	cfg << core::yaml::Key << "NumRays" << core::yaml::Value << 320;
	cfg << core::yaml::Key << "CeilingColor" << core::yaml::Value << math::vec4{0.1f, 0.2f, 0.3f, 1.f};
	cfg << core::yaml::Key << "FloorColor" << core::yaml::Value << math::vec4{0.4f, 0.4f, 0.4f, 1.f};
	cfg << core::yaml::EndMap;

	layer->applyConfig(cfg.str());
	const auto& parsed = layer->getConfig();
	EXPECT_FLOAT_EQ(parsed.fovDegrees, 90.f);
	EXPECT_FLOAT_EQ(parsed.maxDistance, 32.f);
	EXPECT_EQ(parsed.numRays, 320u);
	EXPECT_FLOAT_EQ(parsed.ceilingColor.x(), 0.1f);
	EXPECT_FLOAT_EQ(parsed.floorColor.x(), 0.4f);
}

TEST_F(RendererRaycast, setViewportLatchesNonZeroSize) {
	auto layerBase = RenderLayerFactory::create("RendererRaycast", "world");
	auto* layer = dynamic_cast<RendererRaycastLayer*>(layerBase.get());
	ASSERT_NE(layer, nullptr);
	layer->setViewport({800, 600});
	EXPECT_EQ(layer->getViewport().x(), 800u);
	EXPECT_EQ(layer->getViewport().y(), 600u);
	// Zero sizes are ignored to keep a sane fallback when the viewport hasn't
	// been initialised yet.
	layer->setViewport({0, 0});
	EXPECT_EQ(layer->getViewport().x(), 800u);
	EXPECT_EQ(layer->getViewport().y(), 600u);
}

TEST_F(RendererRaycast, drawWithEmptyTilemapDoesNothing) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	const TilemapAsset empty;
	rend().getRaycast().drawTilemapWalls(empty, math::Transform{}, /*iEntityId=*/-1);
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.drawCalls, 0u);
	EXPECT_EQ(stats.stripeCount, 0u);
	EXPECT_EQ(stats.hitCount, 0u);
}

TEST_F(RendererRaycast, missAllRaysWhenSurroundedByEmptyCells) {
	const CameraOrtho cam(0, 800, 0, 600);
	// 4×4 fully empty tilemap, camera at origin pointing +Y. Every ray should miss.
	TilemapAsset tm;
	tm.width = 4;
	tm.height = 4;
	tm.cellSize = 1.f;
	auto tileset = mkShared<Tileset>();
	tileset->columns = 1;
	tileset->rows = 1;
	tileset->tileWidth = 16;
	tileset->tileHeight = 16;
	tileset->tiles.resize(1);
	tileset->texture = renderer::gpu::Texture2D::create(
			rend().getDevice(),
			renderer::gpu::Texture::Specification{.size = {16, 16}, .format = renderer::gpu::ImageFormat::Rgba8});
	tm.tileset = tileset;
	TilemapLayer layer;
	layer.name = "walls";
	layer.resize({tm.width, tm.height});
	tm.layers.push_back(std::move(layer));

	const RaycastConfig config = makeTestConfig(60.f, 8.f, 32);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 1);
	rend().getRaycast().endScene();

	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.drawCalls, 1u);
	EXPECT_EQ(stats.stripeCount, 32u);
	EXPECT_EQ(stats.hitCount, 0u);
	EXPECT_EQ(stats.missCount, 32u);
}

TEST_F(RendererRaycast, hitsWallRowFromBelow) {
	// Camera at world (0, 0), facing +Y. Wall row at cellY=5 in a 16×16 grid centred
	// at world origin → world Y of that row is `(15/2 - 5) * 1 = 2.5`. Looking +Y,
	// every ray within FOV that hits y=2.5 should register a hit.
	const CameraOrtho cam(0, 800, 0, 600);// rotation=0 → forward = +Y in our convention
	const TilemapAsset tm = makeCorridorTilemap();

	const RaycastConfig config = makeTestConfig(60.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 7);
	rend().getRaycast().endScene();

	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.drawCalls, 1u);
	EXPECT_EQ(stats.stripeCount, 64u);
	// All 64 rays cast within ±30° of +Y should reach the row at y=5 within the
	// 16-cell budget — none should miss.
	EXPECT_EQ(stats.hitCount, 64u);
	EXPECT_EQ(stats.missCount, 0u);
}

TEST_F(RendererRaycast, transparentTilesDoNotStopTheRay) {
	// Build a corridor where the wall row at y=5 has tile #1 (opaque) and a transparent
	// pre-wall at y=3 (tile #2 with `transparent = true`). A ray pointing straight at
	// both should register both hits — `hitCount` for one ray is 2 instead of 1.
	const CameraOrtho cam(0, 800, 0, 600);// rotation=0 → forward = +Y
	auto tileset = mkShared<Tileset>();
	tileset->columns = 4;
	tileset->rows = 4;
	tileset->tileWidth = 16;
	tileset->tileHeight = 16;
	tileset->tiles.resize(tileset->tileCount());
	tileset->tiles[1].collidable = true;
	tileset->tiles[2].transparent = true;
	tileset->texture = renderer::gpu::Texture2D::create(
			rend().getDevice(),
			renderer::gpu::Texture::Specification{.size = {64, 64}, .format = renderer::gpu::ImageFormat::Rgba8});

	TilemapAsset tm;
	tm.width = 16;
	tm.height = 16;
	tm.cellSize = 1.f;
	tm.tileset = tileset;
	TilemapLayer layer;
	layer.name = "walls";
	layer.resize({tm.width, tm.height});
	// Cell row Y in a 16x16 tilemap centred at origin maps to world Y = 7.5 - row,
	// so smaller cell-row Y = farther in world space when the camera looks +Y from
	// the origin. The transparent screen has to be the *nearer* cell so the DDA
	// has a chance to walk past it and reach the opaque wall behind.
	for (uint32_t x = 0; x < tm.width; ++x) {
		layer.setTile(x, 5u, 2);// transparent screen (closer, world Y = 2.5)
		layer.setTile(x, 3u, 1);// opaque wall behind it (farther, world Y = 4.5)
	}
	tm.layers.push_back(std::move(layer));

	// Single ray straight ahead so we can count hits exactly.
	const RaycastConfig config = makeTestConfig(60.f, 16.f, 1);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 1);
	rend().getRaycast().endScene();

	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.stripeCount, 1u);
	// Two stripes drawn for that single ray (transparent + opaque).
	EXPECT_EQ(stats.hitCount, 2u);
	EXPECT_EQ(stats.missCount, 0u);
}

TEST_F(RendererRaycast, transparentBudgetCapsTheStack) {
	// 16 transparent tiles in a row, no opaque behind. The DDA should bail at the
	// `kMaxTransparentHits` budget (8) so a pathological scene doesn't blow up.
	const CameraOrtho cam(0, 800, 0, 600);
	auto tileset = mkShared<Tileset>();
	tileset->columns = 4;
	tileset->rows = 4;
	tileset->tileWidth = 16;
	tileset->tileHeight = 16;
	tileset->tiles.resize(tileset->tileCount());
	tileset->tiles[1].transparent = true;
	tileset->texture = renderer::gpu::Texture2D::create(
			rend().getDevice(),
			renderer::gpu::Texture::Specification{.size = {64, 64}, .format = renderer::gpu::ImageFormat::Rgba8});

	TilemapAsset tm;
	tm.width = 16;
	tm.height = 16;
	tm.cellSize = 1.f;
	tm.tileset = tileset;
	TilemapLayer layer;
	layer.name = "walls";
	layer.resize({tm.width, tm.height});
	// 12 transparent rows in front of the camera at y=2..14.
	for (uint32_t y = 2; y < 14; ++y)
		for (uint32_t x = 0; x < tm.width; ++x) layer.setTile(x, y, 1);
	tm.layers.push_back(std::move(layer));

	const RaycastConfig config = makeTestConfig(60.f, 32.f, 1);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 1);
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.stripeCount, 1u);
	// Cap at kMaxTransparentHits = 8 — never more.
	EXPECT_LE(stats.hitCount, 8u);
}

TEST_F(RendererRaycast, opaqueWallStopsRayLikeBeforePR3) {
	// With no transparent tiles the multi-hit path gives one stripe per ray that hit.
	const CameraOrtho cam(0, 800, 0, 600);
	const TilemapAsset tm = makeCorridorTilemap();// row 5 fully opaque
	const RaycastConfig config = makeTestConfig(60.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 1);
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.stripeCount, 64u);
	EXPECT_EQ(stats.hitCount, 64u);// exactly one per ray
}

TEST_F(RendererRaycast, drawSpritesEmptySpanIsNoOp) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawSprites({});
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.spriteCount, 0u);
	EXPECT_EQ(stats.spriteStripeCount, 0u);
}

TEST_F(RendererRaycast, drawSpritesCullsBehindCamera) {
	const CameraOrtho cam(0, 800, 0, 600);// rotation=0 → forward = +Y
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastSpriteData behind{};
	behind.worldPosition = {0.f, -2.f};// camera at origin facing +Y → -2 is behind
	behind.worldSize = {1.f, 1.f};
	behind.texture = makeSpriteTexture();
	std::array sprites{behind};
	rend().getRaycast().drawSprites(std::span<const RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.spriteCount, 0u);
	EXPECT_EQ(stats.spriteStripeCount, 0u);
}

TEST_F(RendererRaycast, drawSpritesEmitsStripesWhenInFront) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastSpriteData front{};
	front.worldPosition = {0.f, 3.f};// 3 cells ahead, no walls anywhere
	front.worldSize = {1.f, 1.f};
	front.texture = makeSpriteTexture();
	std::array sprites{front};
	rend().getRaycast().drawSprites(std::span<const RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.spriteCount, 1u);
	EXPECT_GT(stats.spriteStripeCount, 0u);
	EXPECT_EQ(stats.spriteOccludedCount, 0u);
}

TEST_F(RendererRaycast, drawSpritesOccludedByWall) {
	// Wall row at cellY=5 (worldY=2.5). Place a sprite *behind* the wall
	// (at worldY=4) so all stripes that would land in its column should be
	// occluded — `spriteCount` stays 0 because every column was rejected.
	const CameraOrtho cam(0, 800, 0, 600);
	const TilemapAsset tm = makeCorridorTilemap();
	const RaycastConfig config = makeTestConfig(60.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 1);
	RaycastSpriteData behindWall{};
	behindWall.worldPosition = {0.f, 4.f};
	behindWall.worldSize = {1.f, 1.f};
	behindWall.texture = makeSpriteTexture();
	std::array sprites{behindWall};
	rend().getRaycast().drawSprites(std::span<const RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.spriteCount, 0u);
	EXPECT_EQ(stats.spriteStripeCount, 0u);
	EXPECT_GT(stats.spriteOccludedCount, 0u);
}

TEST_F(RendererRaycast, drawSpritesBeyondMaxDistanceIsCulled) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 5.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastSpriteData far{};
	far.worldPosition = {0.f, 10.f};// 10 > maxDistance 5
	far.worldSize = {1.f, 1.f};
	far.texture = makeSpriteTexture();
	std::array sprites{far};
	rend().getRaycast().drawSprites(std::span<const RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.spriteCount, 0u);
	EXPECT_EQ(stats.spriteStripeCount, 0u);
}

TEST_F(RendererRaycast, drawSpritesWithoutTextureIsSkipped) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastSpriteData noTex{};
	noTex.worldPosition = {0.f, 3.f};
	noTex.worldSize = {1.f, 1.f};
	noTex.texture = nullptr;
	std::array sprites{noTex};
	rend().getRaycast().drawSprites(std::span<const RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.spriteCount, 0u);
	EXPECT_EQ(stats.spriteStripeCount, 0u);
}

TEST_F(RendererRaycast, statsResetClearsAllCounters) {
	const CameraOrtho cam(0, 800, 0, 600);
	const TilemapAsset tm = makeCorridorTilemap();
	const RaycastConfig config = makeTestConfig(60.f, 16.f, 32);
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 0);
	rend().getRaycast().endScene();
	EXPECT_GT(rend().getRaycast().getStats().stripeCount, 0u);
	rend().getRaycast().resetStats();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.drawCalls, 0u);
	EXPECT_EQ(stats.stripeCount, 0u);
	EXPECT_EQ(stats.hitCount, 0u);
	EXPECT_EQ(stats.missCount, 0u);
	EXPECT_EQ(stats.spriteCount, 0u);
	EXPECT_EQ(stats.spriteStripeCount, 0u);
	EXPECT_EQ(stats.spriteOccludedCount, 0u);
	EXPECT_EQ(stats.dynamicWallCount, 0u);
	EXPECT_EQ(stats.dynamicWallStripeCount, 0u);
	EXPECT_EQ(stats.doorCount, 0u);
	EXPECT_EQ(stats.doorStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDynamicWallsEmptySpanIsNoOp) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawDynamicWalls(std::span<const RaycastDynamicWallData>{});
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.dynamicWallCount, 0u);
	EXPECT_EQ(stats.dynamicWallStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDynamicWallsEmitsStripesWhenInFront) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastDynamicWallData door{};
	door.worldCenter = {0.f, 3.f};// 3 cells ahead, 1-cell box, clear FOV
	door.halfExtent = {0.5f, 0.5f};
	door.texture = makeSpriteTexture();
	std::array walls{door};
	rend().getRaycast().drawDynamicWalls(std::span<const RaycastDynamicWallData>(walls.data(), walls.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.dynamicWallCount, 1u);
	EXPECT_GT(stats.dynamicWallStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDynamicWallsOccludedByCloserStaticWall) {
	// Static corridor wall at cellY=5 (worldY=~2.5) blocks every ray; the door
	// sitting at worldY=4 is fully behind and should produce no stripes.
	const CameraOrtho cam(0, 800, 0, 600);
	const TilemapAsset tm = makeCorridorTilemap();
	const RaycastConfig config = makeTestConfig(60.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 1);
	RaycastDynamicWallData door{};
	door.worldCenter = {0.f, 4.f};
	door.halfExtent = {0.5f, 0.5f};
	door.texture = makeSpriteTexture();
	std::array walls{door};
	rend().getRaycast().drawDynamicWalls(std::span<const RaycastDynamicWallData>(walls.data(), walls.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.dynamicWallCount, 0u);
	EXPECT_EQ(stats.dynamicWallStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDynamicWallsBeyondMaxDistanceIsCulled) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 4.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastDynamicWallData door{};
	door.worldCenter = {0.f, 10.f};// 10 > maxDistance 4
	door.halfExtent = {0.5f, 0.5f};
	door.texture = makeSpriteTexture();
	std::array walls{door};
	rend().getRaycast().drawDynamicWalls(std::span<const RaycastDynamicWallData>(walls.data(), walls.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.dynamicWallCount, 0u);
	EXPECT_EQ(stats.dynamicWallStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDynamicWallsWithoutTextureIsSkipped) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	RaycastDynamicWallData door{};
	door.worldCenter = {0.f, 3.f};
	door.halfExtent = {0.5f, 0.5f};
	door.texture = nullptr;
	std::array walls{door};
	rend().getRaycast().drawDynamicWalls(std::span<const RaycastDynamicWallData>(walls.data(), walls.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.dynamicWallCount, 0u);
	EXPECT_EQ(stats.dynamicWallStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDoorsEmptySpanIsNoOp) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawDoors(std::span<const owl::renderer::RaycastDoorData>{});
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.doorCount, 0u);
	EXPECT_EQ(stats.doorStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDoorsClosedShowsLateralsAndPlate) {
	// Closed door (plateOffset = 0) at 3 cells ahead: the plate sits at the cell
	// centre so a ray cast head-on through the cell should hit it. Plus the two
	// laterals are always there, hit by rays at the cell edges.
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 128);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	owl::renderer::RaycastDoorData door{};
	door.cellCenter = {0.f, 3.f};
	door.openingDirection = 2;// East
	door.plateOffset = 0.f;// closed
	door.faceTexture = makeSpriteTexture();
	door.lateralTexture = makeSpriteTexture();
	std::array doors{door};
	rend().getRaycast().drawDoors(std::span<const owl::renderer::RaycastDoorData>(doors.data(), doors.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.doorCount, 1u);
	EXPECT_GT(stats.doorStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDoorsOpenStillRendersLaterals) {
	// Open door (plateOffset = cellSize): the plate is hidden inside the pocket,
	// but the two static laterals are still drawn — so the door must still
	// contribute at least some stripes (just not the plate stripes).
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 128);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	owl::renderer::RaycastDoorData door{};
	door.cellCenter = {0.f, 3.f};
	door.openingDirection = 2;// East
	door.plateOffset = 1.f;// fully open — plate hidden in pocket
	door.faceTexture = makeSpriteTexture();
	door.lateralTexture = makeSpriteTexture();
	std::array doors{door};
	rend().getRaycast().drawDoors(std::span<const owl::renderer::RaycastDoorData>(doors.data(), doors.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.doorCount, 1u);
	EXPECT_GT(stats.doorStripeCount, 0u);
}

TEST_F(RendererRaycast, drawDoorsWithoutTextureIsSkipped) {
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	owl::renderer::RaycastDoorData door{};
	door.cellCenter = {0.f, 3.f};
	door.faceTexture = nullptr;
	door.lateralTexture = nullptr;
	std::array doors{door};
	rend().getRaycast().drawDoors(std::span<const owl::renderer::RaycastDoorData>(doors.data(), doors.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.doorCount, 0u);
	EXPECT_EQ(stats.doorStripeCount, 0u);
}

TEST_F(RendererRaycast, fogDisabledByDefault) {
	// Default config has fogEnd == fogStart == 0 — no fog should be applied.
	// We exercise the path with a wall pass and just verify the renderer
	// doesn't crash and still emits stripes.
	const CameraOrtho cam(0, 800, 0, 600);
	const TilemapAsset tm = makeCorridorTilemap();
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 0);
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_GT(stats.hitCount, 0u);
}

TEST_F(RendererRaycast, fogConfiguredAppliesWithoutCrash) {
	// Configure a fog range that covers the corridor wall depth; the test only
	// verifies the renderer survives the fog math (the actual tint blend is
	// emitted to Renderer2D and isn't directly observable in the stats).
	const CameraOrtho cam(0, 800, 0, 600);
	const TilemapAsset tm = makeCorridorTilemap();
	RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	config.fogColor = {0.f, 0.f, 0.f, 1.f};
	config.fogStart = 1.f;
	config.fogEnd = 8.f;
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	rend().getRaycast().drawTilemapWalls(tm, math::Transform{}, 0);
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_GT(stats.hitCount, 0u);
}

TEST_F(RendererRaycast, backdropTextureEmitsScanlines) {
	// When the config carries floor / ceiling textures the renderer should
	// emit one quad per screen row instead of two solid full-screen quads.
	// `backdropScanlineCount` counts both halves combined.
	const CameraOrtho cam(0, 800, 0, 600);
	auto cfg = makeTestConfig(75.f, 16.f, 64);
	cfg.floorTexture = makeSpriteTexture();
	cfg.ceilingTexture = makeSpriteTexture();
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, cfg);
	// Drawing an empty tilemap still triggers the backdrop emit on first use;
	// route that explicitly via a sprite pass since the empty tilemap fast-path
	// returns before the backdrop is needed.
	owl::renderer::RaycastSpriteData sprite{};
	sprite.worldPosition = {0.f, 3.f};
	sprite.worldSize = {1.f, 1.f};
	sprite.texture = makeSpriteTexture();
	std::array sprites{sprite};
	rend().getRaycast().drawSprites(std::span<const owl::renderer::RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_GT(stats.backdropScanlineCount, 0u);
	// Roughly one scanline per row across both halves (600 = floor + ceiling).
	EXPECT_LE(stats.backdropScanlineCount, 600u);
}

TEST_F(RendererRaycast, backdropFallsBackToSolidWhenNoTexture) {
	// With no textures the backdrop is the original 2-quad solid fill — the
	// scanline counter stays at zero.
	const CameraOrtho cam(0, 800, 0, 600);
	const RaycastConfig config = makeTestConfig(75.f, 16.f, 64);
	rend().getRaycast().resetStats();
	rend().getRaycast().beginScene(cam, {800, 600}, config);
	owl::renderer::RaycastSpriteData sprite{};
	sprite.worldPosition = {0.f, 3.f};
	sprite.worldSize = {1.f, 1.f};
	sprite.texture = makeSpriteTexture();
	std::array sprites{sprite};
	rend().getRaycast().drawSprites(std::span<const owl::renderer::RaycastSpriteData>(sprites.data(), sprites.size()));
	rend().getRaycast().endScene();
	const auto stats = rend().getRaycast().getStats();
	EXPECT_EQ(stats.backdropScanlineCount, 0u);
}

TEST_F(RendererRaycast, projectToViewportFollowsTheSpriteProjection) {
	const auto layer = RenderLayerFactory::create("RendererRaycast", "world");
	ASSERT_NE(layer, nullptr);
	const auto* raycast = dynamic_cast<RendererRaycastLayer*>(layer.get());
	ASSERT_NE(raycast, nullptr);
	// Identity view: the camera stands on the origin and looks along +Y.
	const CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	const math::vec2ui viewport{800, 600};
	const auto ahead = layer->projectToViewport(camera, viewport, {0.f, 2.f, 0.f});
	EXPECT_TRUE(ahead.ahead);
	EXPECT_NEAR(ahead.position.x(), 400.f, 1e-3f);
	EXPECT_NEAR(ahead.position.y(), 300.f, 1e-3f);
	// Half a cell over the horizon at two cells: a quarter of the height above the middle, as a sprite.
	const auto raised = layer->projectToViewport(camera, viewport, {0.f, 2.f, 0.5f});
	EXPECT_NEAR(raised.position.y(), 150.f, 1e-3f);
	const float halfTan = std::tan(math::radians(raycast->getConfig().fovDegrees) * 0.5f);
	const auto right = layer->projectToViewport(camera, viewport, {1.f, 2.f, 0.f});
	EXPECT_NEAR(right.position.x(), 400.f * (1.f + 0.5f / halfTan), 1e-2f);
	const auto behind = layer->projectToViewport(camera, viewport, {1.f, -2.f, 0.f});
	EXPECT_FALSE(behind.ahead);
	EXPECT_GT(behind.position.x(), 400.f);
}

TEST_F(RendererRaycast, particleLayerReadsItsProjection) {
	const auto layer = RenderLayerFactory::create("RendererParticles", "fx");
	ASSERT_NE(layer, nullptr);
	const auto* particles = dynamic_cast<RendererParticlesLayer*>(layer.get());
	ASSERT_NE(particles, nullptr);
	EXPECT_EQ(particles->getProjection(), RendererParticlesLayer::Projection::Scene);
	EXPECT_FLOAT_EQ(particles->getFovDegrees(), 75.f);
	layer->applyConfig("{Projection: raycast, Fov: 60}");
	EXPECT_EQ(particles->getProjection(), RendererParticlesLayer::Projection::Raycast);
	EXPECT_FLOAT_EQ(particles->getFovDegrees(), 60.f);
	layer->applyConfig("{Projection: Scene}");
	EXPECT_EQ(particles->getProjection(), RendererParticlesLayer::Projection::Scene);
	// The scene projection keeps the camera's own view-projection.
	CameraOrtho camera{-2.f, 2.f, -1.f, 1.f};
	camera.setTransform(math::Transform{{1.f, 2.f, 0.5f}, {0.f, 0.f, 0.3f}}());
	const auto viewProjection = layer->getEffectiveViewProjection(camera);
	for (size_t row = 0; row < 4; ++row) {
		for (size_t col = 0; col < 4; ++col)
			EXPECT_FLOAT_EQ(viewProjection(row, col), camera.getViewProjection()(row, col));
	}
}

TEST_F(RendererRaycast, particleLayerProjectsAsTheRaycaster) {
	const auto raycast = RenderLayerFactory::create("RendererRaycast", "world");
	const auto particles = RenderLayerFactory::create("RendererParticles", "fx");
	ASSERT_NE(raycast, nullptr);
	ASSERT_NE(particles, nullptr);
	raycast->applyConfig("{Fov: 66}");
	particles->applyConfig("{Projection: Raycast, Fov: 66}");
	// A player camera of the raycaster: on the map plane, turned, half a cell above the floor.
	CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	camera.setTransform(math::Transform{{3.f, -2.f, 0.5f}, {0.f, 0.f, 0.7f}}());
	const math::vec2ui viewport{960, 540};
	const float forwardX = -std::sin(0.7f);
	const float forwardY = std::cos(0.7f);
	for (const auto& [ahead, side, height]: {std::tuple{2.f, 0.f, 0.f}, std::tuple{1.5f, 0.4f, -0.3f},
											 std::tuple{4.f, -1.f, 0.45f}, std::tuple{0.6f, 0.1f, -0.2f}}) {
		const math::vec3 point{3.f + forwardX * ahead + forwardY * side, -2.f + forwardY * ahead - forwardX * side,
							   height};
		const auto expected = raycast->projectToViewport(camera, viewport, point);
		const auto actual = particles->projectToViewport(camera, viewport, point);
		EXPECT_TRUE(actual.ahead);
		EXPECT_NEAR(actual.position.x(), expected.position.x(), 0.05f);
		EXPECT_NEAR(actual.position.y(), expected.position.y(), 0.05f);
	}
	// Behind the eye: not ahead, as for the raycaster.
	const auto behind = particles->projectToViewport(camera, viewport, {3.f - forwardX, -2.f - forwardY, 0.f});
	EXPECT_FALSE(behind.ahead);
}

TEST_F(RendererRaycast, meshLayerReadsItsProjectionAndProjectsAsTheRaycaster) {
	const auto layer = RenderLayerFactory::create("RendererMesh", "props");
	ASSERT_NE(layer, nullptr);
	const auto* mesh = dynamic_cast<RendererMeshLayer*>(layer.get());
	ASSERT_NE(mesh, nullptr);
	EXPECT_EQ(mesh->getProjection(), RendererMeshLayer::Projection::Scene);
	layer->applyConfig("{Projection: RAYCAST, Fov: 66}");
	EXPECT_EQ(mesh->getProjection(), RendererMeshLayer::Projection::Raycast);
	EXPECT_FLOAT_EQ(mesh->getFovDegrees(), 66.f);
	const auto raycast = RenderLayerFactory::create("RendererRaycast", "world");
	ASSERT_NE(raycast, nullptr);
	raycast->applyConfig("{Fov: 66}");
	CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	camera.setTransform(math::Transform{{1.f, 4.f, 0.5f}, {0.f, 0.f, -0.4f}}());
	const math::vec2ui viewport{800, 600};
	const math::vec3 point{1.f - std::sin(-0.4f) * 3.f, 4.f + std::cos(-0.4f) * 3.f, 0.2f};
	const auto expected = raycast->projectToViewport(camera, viewport, point);
	const auto actual = layer->projectToViewport(camera, viewport, point);
	EXPECT_TRUE(actual.ahead);
	EXPECT_NEAR(actual.position.x(), expected.position.x(), 0.05f);
	EXPECT_NEAR(actual.position.y(), expected.position.y(), 0.05f);
}

TEST_F(RendererRaycast, meshLayerPerspectiveFramesTheGroundPlaneAsTheOrthographicCamera) {
	const auto layer = RenderLayerFactory::create("RendererMesh", "backdrop");
	ASSERT_NE(layer, nullptr);
	const auto* mesh = dynamic_cast<RendererMeshLayer*>(layer.get());
	ASSERT_NE(mesh, nullptr);
	layer->applyConfig("{Projection: perspective, Fov: 50}");
	EXPECT_EQ(mesh->getProjection(), RendererMeshLayer::Projection::Perspective);
	CameraOrtho camera{-8.f, 8.f, -4.5f, 4.5f};
	camera.setTransform(math::Transform{{3.f, -2.f, 5.f}, {0.f, 0.f, 0.f}}());
	const auto viewProjection = layer->getEffectiveViewProjection(camera);
	const auto toNdc = [](const math::mat4& iMatrix, const math::vec3& iPoint) -> math::vec2 {
		const math::vec4 clip = iMatrix * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
		return {clip.x() / clip.w(), clip.y() / clip.w()};
	};
	for (const math::vec3 point: {math::vec3{3.f, -2.f, 0.f}, math::vec3{9.f, 1.f, 0.f}, math::vec3{-4.f, -6.f, 0.f}}) {
		const auto expected = toNdc(camera.getViewProjection(), point);
		const auto actual = toNdc(viewProjection, point);
		EXPECT_NEAR(actual.x(), expected.x(), 1e-4f);
		EXPECT_NEAR(actual.y(), expected.y(), 1e-4f);
	}
	const auto deep = toNdc(viewProjection, {9.f, 1.f, -6.f});
	const auto ground = toNdc(viewProjection, {9.f, 1.f, 0.f});
	EXPECT_LT(deep.x(), ground.x());
	EXPECT_LT(deep.y(), ground.y());
	const Camera perspective{math::perspectiveReversedZ(1.f, 1.5f, 0.1f, 100.f)};
	const auto same = RendererMeshLayer::makePerspectiveCamera(perspective, 50.f);
	EXPECT_FLOAT_EQ(same.getProjection()(1, 1), perspective.getProjection()(1, 1));
}

TEST_F(RendererRaycast, wallDepthIsTheDepthOfAMeshAtTheSameDistance) {
	EXPECT_FLOAT_EQ(raycast::deviceDepth(raycast::g_near), owl::renderer::g_nearDepth);
	EXPECT_FLOAT_EQ(raycast::deviceDepth(raycast::g_far), owl::renderer::g_farDepth);
	EXPECT_FLOAT_EQ(raycast::deviceDepth(0.f), owl::renderer::g_nearDepth);
	EXPECT_GT(raycast::deviceDepth(1.f), raycast::deviceDepth(2.f));
	CameraOrtho player{-1.f, 1.f, -1.f, 1.f};
	player.setTransform(math::Transform{{-2.f, 3.f, 0.5f}, {0.f, 0.f, 1.1f}}());
	const auto camera = raycast::makeCamera(player, 75.f);
	const math::vec2 forward{-std::sin(1.1f), std::cos(1.1f)};
	for (const float distance: {0.5f, 1.f, 3.f, 12.f, 60.f}) {
		const math::vec4 point{-2.f + forward.x() * distance, 3.f + forward.y() * distance, 0.3f, 1.f};
		const math::vec4 clip = camera.getViewProjection() * point;
		EXPECT_NEAR(clip.z() / clip.w(), raycast::deviceDepth(distance), 1e-5f) << distance;
	}
}
