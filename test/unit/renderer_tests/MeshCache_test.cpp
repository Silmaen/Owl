/**
 * @file MeshCache_test.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <data/geometry/MeshLoader.h>
#include <renderer/CameraOrtho.h>
#include <renderer/MeshCache.h>
#include <renderer/RenderLayerFactory.h>
#include <renderer/Renderer.h>
#include <renderer/Renderer3D.h>
#include <renderer/RendererMesh.h>
#include <renderer/RendererMeshLayer.h>
#include <renderer/TextureDecoder.h>
#include <renderer/gpu/RenderDevice.h>

#include <cstdint>
#include <filesystem>
#include <span>
#include <tuple>
#include <vector>

using namespace owl;
using namespace owl::renderer;

namespace {

auto cubePath() -> std::filesystem::path {
	return test::getTestAssetsPath("render_tests") / "meshes" / "textured_cube.glb";
}

auto meshFixture(const char* iName) -> std::filesystem::path { return test::getTestAssetsPath("mesh_tests") / iName; }

// Null backend with Renderer3D up, as the scenes of a headless application draw.
class MeshCacheTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_renderer = mkUniq<Renderer>(gpu::RenderAPI::Type::Null);
		mp_renderer->getDevice().init();
		mp_renderer->get3D().init();
		mp_renderer->getMesh().init();
		mp_cache = mkUniq<MeshCache>(*mp_renderer);
	}

	void TearDown() override {
		mp_cache->clear();
		mp_cache.reset();
		mp_renderer->getMesh().shutdown();
		mp_renderer->get3D().shutdown();
		mp_renderer.reset();
		core::Log::invalidate();
	}

	[[nodiscard]] auto rend() const -> Renderer& { return *mp_renderer; }

	/// The renderer of the test, created in SetUp.
	uniq<Renderer> mp_renderer;
	/// Cache under test.
	uniq<MeshCache> mp_cache;
};

}// namespace

TEST_F(MeshCacheTest, geometrySharesTheIdenticalCorners) {
	const auto loaded = data::geometry::MeshLoader::loadMesh(cubePath());
	ASSERT_NE(loaded.mesh, nullptr);
	const auto geometry = MeshGeometry::fromStaticMesh(*loaded.mesh);
	// Four corners per face: the faces do not share a corner (their normals differ).
	EXPECT_EQ(geometry.vertices.size(), 24u);
	EXPECT_EQ(geometry.indices.size(), 36u);
	EXPECT_EQ(geometry.boundsMin, (math::vec3{-0.5f, -0.5f, -0.5f}));
	EXPECT_EQ(geometry.boundsMax, (math::vec3{0.5f, 0.5f, 0.5f}));
	for (const auto& vertex: geometry.vertices) EXPECT_EQ(vertex.textureIndex, 1u);
	EXPECT_EQ(geometry.vertices.front().normal, (math::vec3{0.f, 0.f, 1.f}));
}

TEST_F(MeshCacheTest, geometryWithoutNormalsTakesTheFaceNormal) {
	const auto mesh = data::geometry::MeshLoader::loadStaticMesh(meshFixture("multiple_triangle.obj"));
	ASSERT_NE(mesh, nullptr);
	const auto geometry = MeshGeometry::fromStaticMesh(*mesh);
	// Two coplanar triangles over four positions, no UV: one vertex per position.
	EXPECT_EQ(geometry.vertices.size(), 4u);
	EXPECT_EQ(geometry.indices.size(), 6u);
	for (const auto& vertex: geometry.vertices) {
		EXPECT_EQ(vertex.normal, (math::vec3{0.f, 0.f, 1.f}));
		EXPECT_EQ(vertex.uv, (math::vec2{0.f, 0.f}));
	}
	EXPECT_TRUE(MeshGeometry::fromStaticMesh(data::geometry::StaticMesh{}).isEmpty());
}

TEST_F(MeshCacheTest, raycastFindsTheNearestFace) {
	const auto loaded = data::geometry::MeshLoader::loadMesh(cubePath());
	const auto geometry = MeshGeometry::fromStaticMesh(*loaded.mesh);
	const auto front = geometry.raycast({0.1f, 0.2f, 5.f}, {0.f, 0.f, -2.f});
	ASSERT_TRUE(front.has_value());
	EXPECT_NEAR(front->x(), 0.1f, 1e-5f);
	EXPECT_NEAR(front->y(), 0.2f, 1e-5f);
	EXPECT_NEAR(front->z(), 0.5f, 1e-5f);
	const auto inside = geometry.raycast({0.f, 0.f, 0.f}, {1.f, 0.f, 0.f});
	ASSERT_TRUE(inside.has_value());
	EXPECT_NEAR(inside->x(), 0.5f, 1e-5f);
	EXPECT_FALSE(geometry.raycast({2.f, 2.f, 5.f}, {0.f, 0.f, -1.f}).has_value());
	EXPECT_FALSE(geometry.raycast({0.f, 0.f, 5.f}, {0.f, 0.f, 1.f}).has_value());
}

TEST_F(MeshCacheTest, theTextureScaleSkipsTheTopMipLevelsOfTheImagesLoadedAfterIt) {
	rend().setQuality({.textureScale = 0.5f});
	const auto half = (*mp_cache).get(cubePath());
	ASSERT_NE(half, nullptr);
	ASSERT_NE(half->getBaseColorTexture(), nullptr);
	EXPECT_EQ(half->getBaseColorTexture()->getSize(), (math::vec2ui{4, 4}));
	rend().setQuality({.textureScale = 0.25f});
	mp_cache->clear();
	const auto quarter = (*mp_cache).get(cubePath());
	ASSERT_NE(quarter, nullptr);
	EXPECT_EQ(quarter->getBaseColorTexture()->getSize(), (math::vec2ui{2, 2}));
}

TEST(TextureDecoder, skippingLevelsHalvesTheImageWithABoxFilter) {
	std::vector<uint8_t> pixels{0, 0, 0, 255, 100, 100, 100, 255, 200, 200, 200, 255, 100, 100, 100, 255};
	math::vec2ui size{2, 2};
	skipTopLevels(pixels, size, 4, 1);
	EXPECT_EQ(size, (math::vec2ui{1, 1}));
	EXPECT_EQ(pixels, (std::vector<uint8_t>{100, 100, 100, 255}));
	skipTopLevels(pixels, size, 4, 3);
	EXPECT_EQ(size, (math::vec2ui{1, 1}));
	gpu::TextureLevels levels{.size = {8, 4}, .format = gpu::ImageFormat::Rgba8, .levels = {{1}, {2}, {3}, {4}}};
	skipTopLevels(levels, 2);
	EXPECT_EQ(levels.size, (math::vec2ui{2, 1}));
	EXPECT_EQ(levels.levels.size(), 2u);
	EXPECT_EQ(levels.levels.front(), (std::vector<uint8_t>{3}));
	skipTopLevels(levels, 9);
	EXPECT_EQ(levels.levels.size(), 1u);
}

TEST_F(MeshCacheTest, entitiesOfOneFileShareOneResource) {
	const auto first = (*mp_cache).get(cubePath());
	ASSERT_NE(first, nullptr);
	EXPECT_EQ((*mp_cache).get(cubePath()), first);
	EXPECT_EQ((*mp_cache).find(cubePath()), first);
	EXPECT_EQ((*mp_cache).size(), 1u);
	EXPECT_EQ(first->getFile(), cubePath());
	EXPECT_EQ(first->getGeometry().indices.size(), 36u);
	ASSERT_NE(first->getBaseColorTexture(), nullptr);
	EXPECT_EQ(first->getBaseColorTexture()->getSize(), (math::vec2ui{8, 8}));
	EXPECT_EQ(first->getBaseColorFactor(), (math::vec4{1.f, 1.f, 1.f, 1.f}));
}

TEST_F(MeshCacheTest, missingFilesAreRememberedUntilInvalidated) {
	EXPECT_EQ((*mp_cache).get("meshes/missing.glb"), nullptr);
	EXPECT_EQ((*mp_cache).get("textures/crate.png"), nullptr);
	EXPECT_EQ((*mp_cache).get({}), nullptr);
	EXPECT_EQ((*mp_cache).size(), 2u);
	EXPECT_EQ((*mp_cache).find("meshes/missing.glb"), nullptr);
	EXPECT_EQ((*mp_cache).invalidate("/project/assets/meshes/missing.glb"), 1u);
	EXPECT_EQ((*mp_cache).size(), 1u);
}

TEST_F(MeshCacheTest, invalidatingAFileMakesItsHoldersReload) {
	const auto first = (*mp_cache).get(cubePath());
	ASSERT_NE(first, nullptr);
	EXPECT_FALSE(first->isStale());
	EXPECT_EQ((*mp_cache).invalidate(meshFixture("multiple_triangle.glb")), 0u);
	EXPECT_EQ((*mp_cache).invalidate(cubePath()), 1u);
	EXPECT_TRUE(first->isStale());
	EXPECT_EQ((*mp_cache).find(cubePath()), nullptr);
	const auto second = (*mp_cache).get(cubePath());
	ASSERT_NE(second, nullptr);
	EXPECT_NE(second, first);
	EXPECT_FALSE(second->isStale());
	(*mp_cache).clear();
	EXPECT_TRUE(second->isStale());
	EXPECT_EQ((*mp_cache).size(), 0u);
}

TEST_F(MeshCacheTest, gpuMeshesAreUploadedOncePerPipelineState) {
	const auto resource = (*mp_cache).get(cubePath());
	ASSERT_NE(resource, nullptr);
	const auto opaque = resource->getMesh(false);
	ASSERT_NE(opaque, nullptr);
	EXPECT_EQ(resource->getMesh(false), opaque);
	EXPECT_EQ(opaque->getPipelineState(), Renderer3D::opaqueMeshState);
	const auto blended = resource->getMesh(true);
	ASSERT_NE(blended, nullptr);
	EXPECT_NE(blended, opaque);
	EXPECT_EQ(blended->getPipelineState(), Renderer3D::transparentMeshState);
}

TEST_F(MeshCacheTest, rendererMeshDrawsOpaqueThenBlendedAtTheEnd) {
	const auto resource = (*mp_cache).get(cubePath());
	ASSERT_NE(resource, nullptr);
	const CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	rend().getMesh().beginScene(camera, {});
	const auto model = math::identity<float, 4>();
	rend().getMesh().drawMesh(*resource, model, nullptr, {.entityId = 3}, false);
	rend().getMesh().drawMesh(*resource, model, resource->getBaseColorTexture(), {.entityId = 4}, true);
	rend().getMesh().drawMesh(*resource, model, nullptr, {.tint = {1.f, 1.f, 1.f, 0.5f}, .entityId = 5}, true);
	EXPECT_EQ(rend().getMesh().getStatistics().opaqueDrawCount, 1u);
	EXPECT_EQ(rend().getMesh().getStatistics().transparentDrawCount, 0u);
	rend().getMesh().endScene();
	EXPECT_EQ(rend().getMesh().getStatistics().opaqueDrawCount, 1u);
	EXPECT_EQ(rend().getMesh().getStatistics().transparentDrawCount, 2u);
	EXPECT_NE(rend().get3D().getWhiteTexture(), nullptr);
}

TEST_F(MeshCacheTest, rendererMeshRunsItsCallbackBetweenTheOpaqueAndTheBlendedMeshes) {
	const auto resource = (*mp_cache).get(cubePath());
	ASSERT_NE(resource, nullptr);
	const CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	uint32_t calls = 0;
	uint32_t blendedSeen = 1;
	rend().getMesh().setAfterOpaque([&]() -> void {
		++calls;
		blendedSeen = rend().getMesh().getStatistics().transparentDrawCount;
	});
	rend().getMesh().beginScene(camera, {});
	const auto model = math::identity<float, 4>();
	rend().getMesh().drawMesh(*resource, model, nullptr, {.entityId = 3}, false);
	rend().getMesh().drawMesh(*resource, model, nullptr, {.tint = {1.f, 1.f, 1.f, 0.5f}, .entityId = 5}, true);
	rend().getMesh().endScene();
	EXPECT_EQ(calls, 1u);
	EXPECT_EQ(blendedSeen, 0u);
	// A shadow pass draws no volume nor blended mesh: the callback stays out of it.
	rend().get3D().setShadowPass(true);
	rend().getMesh().beginScene(camera, {});
	rend().getMesh().drawMesh(*resource, model, nullptr, {.entityId = 3}, false);
	rend().getMesh().endScene();
	rend().get3D().setShadowPass(false);
	rend().getMesh().setAfterOpaque({});
	rend().getMesh().beginScene(camera, {});
	rend().getMesh().endScene();
	EXPECT_EQ(calls, 1u);
}

TEST_F(MeshCacheTest, rendererMeshQueuesPolylinesOutsideTheShadowPass) {
	const CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	rend().getMesh().beginScene(camera, {});
	const std::vector<math::vec3d> points{{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {1.0, 1.0, 0.0}};
	PolylineDrawSettings closedLine;
	closedLine.closed = true;
	closedLine.entityId = 7;
	rend().getMesh().drawPolyline(points, closedLine);
	rend().getMesh().drawPolyline(std::span{points}.first(1), {});
	EXPECT_EQ(rend().getMesh().getStatistics().polylineCount, 1u);
	rend().getMesh().endScene();
}

TEST_F(MeshCacheTest, rendererMeshGroupsOpaqueInstancesAndCullsThem) {
	const auto resource = (*mp_cache).get(cubePath());
	ASSERT_NE(resource, nullptr);
	const CameraOrtho camera{-4.f, 4.f, -4.f, 4.f};
	const auto at = [](const float iX) -> math::mat4 {
		auto model = math::identity<float, 4>();
		model(0, 3) = iX;
		return model;
	};
	rend().getMesh().beginScene(camera, {});
	rend().getMesh().drawMesh(*resource, at(0.f), nullptr, {.entityId = 1}, false);
	rend().getMesh().drawMesh(*resource, at(2.f), nullptr, {.entityId = 2}, false);
	rend().getMesh().drawMesh(*resource, at(40.f), nullptr, {.entityId = 3}, false);
	rend().getMesh().drawMesh(*resource, at(-2.f), resource->getBaseColorTexture(), {.entityId = 4}, false);
	rend().getMesh().endScene();
	const auto stats = rend().getMesh().getStatistics();
	EXPECT_EQ(stats.opaqueDrawCount, 4u);
	// One group per texture: the three untextured cubes share one draw.
	EXPECT_EQ(stats.instancedBatchCount, 2u);
	EXPECT_EQ(stats.visibleInstanceCount, 3u);
	// No compute on the Null backend: no pyramid, the culling stays by frustum.
	rend().getMesh().buildOcclusion(rend().get3D().getWhiteTexture(), {4, 4}, camera.getViewProjection());
	rend().getMesh().beginScene(camera, {});
	rend().getMesh().drawMesh(*resource, at(0.f), nullptr, {.entityId = 1}, false);
	rend().getMesh().endScene();
	EXPECT_EQ(rend().getMesh().getStatistics().occlusionLevelCount, 0u);
	rend().getMesh().clearOcclusion();
}

// A shadow pass skips the blended meshes; the depth of a multisampled layer draws them as depth writers.
TEST_F(MeshCacheTest, aBlendedDepthPassDrawsTheBlendedMeshes) {
	const auto resource = (*mp_cache).get(cubePath());
	ASSERT_NE(resource, nullptr);
	const CameraOrtho camera{-4.f, 4.f, -4.f, 4.f};
	const auto model = math::identity<float, 4>();
	const auto drawn = [&](const bool iBlendedDepth, const bool iOnly = false) -> uint32_t {
		rend().get3D().setShadowPass(true);
		rend().get3D().setBlendedDepth(iBlendedDepth);
		rend().get3D().setBlendedDepthOnly(iOnly);
		EXPECT_EQ(rend().get3D().isBlendedDepthOnly(), iOnly);
		EXPECT_EQ(rend().get3D().isBlendedDepth(), iBlendedDepth);
		rend().getMesh().beginScene(camera, {});
		rend().getMesh().drawMesh(*resource, model, nullptr, {.entityId = 1}, true);
		rend().getMesh().endScene();
		rend().get3D().setBlendedDepth(false);
		rend().get3D().setBlendedDepthOnly(false);
		rend().get3D().setShadowPass(false);
		return rend().getMesh().getStatistics().opaqueDrawCount;
	};
	EXPECT_EQ(drawn(false), 0u);
	EXPECT_EQ(drawn(true), 1u);
	// Blended meshes only: an opaque one is skipped.
	rend().get3D().setShadowPass(true);
	rend().get3D().setBlendedDepthOnly(true);
	rend().getMesh().beginScene(camera, {});
	rend().getMesh().drawMesh(*resource, model, nullptr, {.entityId = 1}, false);
	rend().getMesh().endScene();
	rend().get3D().setBlendedDepthOnly(false);
	rend().get3D().setShadowPass(false);
	EXPECT_EQ(rend().getMesh().getStatistics().opaqueDrawCount, 0u);
}

TEST(RendererMeshLayer, registersCreatesAndReadsItsLighting) {
	core::Log::init(core::Log::Level::Off);
	RendererMeshLayer::registerWithFactory();
	EXPECT_TRUE(RenderLayerFactory::hasType("RendererMesh"));
	const auto layer = RenderLayerFactory::create("RendererMesh", "mesh_world");
	ASSERT_NE(layer, nullptr);
	EXPECT_STREQ(layer->getTypeKey(), "RendererMesh");
	EXPECT_EQ(layer->getName(), "mesh_world");
	EXPECT_FALSE(layer->drawsOwnEntities());
	auto* meshLayer = dynamic_cast<RendererMeshLayer*>(layer.get());
	ASSERT_NE(meshLayer, nullptr);
	meshLayer->applyConfig("SunDirection: [0, -1, 0]\nAmbient: [0.5, 0.5, 0.5]");
	EXPECT_EQ(meshLayer->getConfig().sunDirection, (math::vec3{0.f, -1.f, 0.f}));
	EXPECT_EQ(meshLayer->getConfig().ambient, (math::vec3{0.5f, 0.5f, 0.5f}));
	EXPECT_FALSE(meshLayer->getConfig().occlusionCulling);
	meshLayer->applyConfig("OcclusionCulling: true\nOcclusionScale: 4");
	EXPECT_TRUE(meshLayer->getConfig().occlusionCulling);
	EXPECT_FLOAT_EQ(meshLayer->getConfig().occlusionScale, 1.f);
	meshLayer->applyConfig("not: [a map");
	EXPECT_EQ(meshLayer->getConfig().ambient, (math::vec3{0.5f, 0.5f, 0.5f}));
	core::Log::invalidate();
}

TEST_F(MeshCacheTest, everySubmeshKeepsTheMaterialOfItsFile) {
	const auto resource = (*mp_cache).get(meshFixture("two_materials.glb"));
	ASSERT_NE(resource, nullptr);
	ASSERT_EQ(resource->getSubmeshes().size(), 2u);
	const auto& first = resource->getFileMaterial(0);
	const auto& second = resource->getFileMaterial(1);
	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);
	EXPECT_NE(first, second);
	EXPECT_EQ(second->getParameters().alphaMode, AlphaMode::Mask);
	EXPECT_NE(second->getTexture(MaterialMap::Normal), nullptr);
	EXPECT_NE(resource->getSubmeshMesh(0, false), nullptr);
	EXPECT_EQ(resource->getSubmeshMesh(5, false), nullptr);
	EXPECT_NE(resource->getFileMaterial(9), nullptr);
}

TEST_F(MeshCacheTest, aBlendedMaterialQueuesItsSubmeshForTheEnd) {
	const auto resource = (*mp_cache).get(meshFixture("two_materials.glb"));
	ASSERT_NE(resource, nullptr);
	MaterialParameters glass;
	glass.alphaMode = AlphaMode::Blend;
	const Material blended{glass};
	const CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	rend().getMesh().beginScene(camera, {});
	const auto model = math::identity<float, 4>();
	rend().getMesh().drawSubmesh(*resource, 0, model, {.entityId = 1, .material = resource->getFileMaterial(0).get()});
	rend().getMesh().drawSubmesh(*resource, 1, model, {.entityId = 2, .material = &blended});
	EXPECT_EQ(rend().getMesh().getStatistics().opaqueDrawCount, 1u);
	rend().getMesh().endScene();
	EXPECT_EQ(rend().getMesh().getStatistics().transparentDrawCount, 1u);
}

TEST_F(MeshCacheTest, copiesOfASubmeshAreOneInstancedDraw) {
	const auto resource = (*mp_cache).get(meshFixture("two_materials.glb"));
	ASSERT_NE(resource, nullptr);
	MaterialParameters glass;
	glass.alphaMode = AlphaMode::Blend;
	const Material blended{glass};
	const CameraOrtho camera{-1.f, 1.f, -1.f, 1.f};
	const std::vector<math::mat4> models(5, math::identity<float, 4>());
	auto& meshes = rend().getMesh();
	meshes.beginScene(camera, {});
	const auto* opaque = resource->getFileMaterial(0).get();
	meshes.drawSubmesh(*resource, 0, models.front(), {.entityId = 1, .material = opaque});
	meshes.drawSubmeshCopies(*resource, 0, 0, models, {.entityId = 2, .material = opaque});
	meshes.drawSubmeshCopies(*resource, 0, 0, {}, {.entityId = 2, .material = opaque});
	meshes.drawSubmeshCopies(*resource, 1, 0, models, {.entityId = 3, .material = &blended});
	EXPECT_EQ(meshes.getStatistics().opaqueDrawCount, 6u);
	meshes.endScene();
	EXPECT_EQ(meshes.getStatistics().transparentDrawCount, 5u);
	EXPECT_LE(meshes.getStatistics().instancedBatchCount, 2u);
}

TEST_F(MeshCacheTest, theBoundingRadiusFollowsTheGeometry) {
	auto resource = (*mp_cache).setRuntimeMesh(
			"radius", MeshGeometry::fromArrays(std::vector<float>{0.f, 0.f, 0.f, 3.f, 0.f, 0.f, 0.f, 0.f, -4.f}, {},
											   std::vector<uint32_t>{0, 1, 2}));
	ASSERT_NE(resource, nullptr);
	EXPECT_NEAR(resource->getBoundingRadius(), 4.f, 1e-5f);
	resource = (*mp_cache).setRuntimeMesh(
			"radius", MeshGeometry::fromArrays(std::vector<float>{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, -2.f}, {},
											   std::vector<uint32_t>{0, 1, 2}));
	EXPECT_NEAR(resource->getBoundingRadius(), 2.f, 1e-5f);
}

TEST_F(MeshCacheTest, arraysBuildSmoothNormalsAndBounds) {
	const std::vector<float> positions{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, -2.f};
	const std::vector<uint32_t> indices{0, 1, 2, 0, 1, 7};
	const auto geometry = MeshGeometry::fromArrays(positions, {}, indices);
	ASSERT_EQ(geometry.vertices.size(), 3u);
	EXPECT_EQ(geometry.indices.size(), 3u);
	EXPECT_NEAR(geometry.vertices[0].normal.y(), 1.f, 1e-5f);
	EXPECT_NEAR(geometry.boundsMax.x(), 1.f, 1e-6f);
	EXPECT_NEAR(geometry.boundsMin.z(), -2.f, 1e-6f);
}

TEST_F(MeshCacheTest, updateMeshReplacesTheGeometryOfAHandle) {
	const std::vector<Mesh3DVertex> vertices(4);
	const std::vector<uint32_t> triangle{0, 1, 2};
	const auto handle = rend().get3D().createMesh(vertices, triangle);
	ASSERT_NE(handle, nullptr);
	const std::vector<uint32_t> quad{0, 1, 2, 2, 1, 3};
	EXPECT_TRUE(rend().get3D().updateMesh(handle, vertices, quad));
	EXPECT_EQ(handle->getIndexCount(), 6u);
	EXPECT_TRUE(rend().get3D().updateMesh(handle, vertices, {}));
	EXPECT_EQ(handle->getIndexCount(), 0u);
	EXPECT_FALSE(rend().get3D().updateMesh(nullptr, vertices, quad));
}

TEST_F(MeshCacheTest, aRuntimeMeshIsRewrittenInPlace) {
	const std::vector<float> positions{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 1.f, 0.f};
	const auto first =
			mp_cache->setRuntimeMesh("ground", MeshGeometry::fromArrays(positions, {}, std::vector<uint32_t>{0, 1, 2}));
	ASSERT_NE(first, nullptr);
	EXPECT_EQ(mp_cache->get(MeshCache::runtimePath("ground")), first);
	ASSERT_EQ(first->getSubmeshes().size(), 1u);
	const auto mesh = first->getSubmeshMesh(0, false);
	ASSERT_NE(mesh, nullptr);
	const auto second = mp_cache->setRuntimeMesh(
			"ground", MeshGeometry::fromArrays(positions, {}, std::vector<uint32_t>{0, 1, 2, 2, 1, 3}));
	EXPECT_EQ(second, first);
	EXPECT_EQ(first->getSubmeshes()[0].indexCount, 6u);
	EXPECT_EQ(first->getSubmeshMesh(0, false), mesh);
	EXPECT_EQ(mesh->getIndexCount(), 6u);
	EXPECT_FALSE(first->isStale());
}

TEST_F(MeshCacheTest, aRuntimeMeshTakesItsNormalsAndItsSubmeshes) {
	const std::vector<float> positions{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 1.f, 0.f};
	const std::vector<float> normals{0.f, 0.f, 1.f, 1.f, 0.f, 0.f};
	const std::vector<uint32_t> indices{0, 1, 2, 2, 1, 3};
	const auto geometry = MeshGeometry::fromArrays(positions, {}, indices, normals);
	EXPECT_FLOAT_EQ(geometry.vertices[1].normal.x(), 1.f) << "the given normal";
	EXPECT_FLOAT_EQ(geometry.vertices[3].normal.z(), 1.f) << "the smooth normal without one";
	const std::vector<uint32_t> counts{3, 3};
	const auto mesh = mp_cache->setRuntimeMesh("panels", geometry, counts);
	ASSERT_EQ(mesh->getSubmeshes().size(), 2u);
	EXPECT_EQ(mesh->getSubmeshes()[1].firstIndex, 3u);
	EXPECT_EQ(mesh->getSubmeshes()[1].materialIndex, 1u);
	const auto second = mesh->getSubmeshMesh(1, false);
	ASSERT_NE(second, nullptr);
	const std::vector<uint32_t> none;
	std::ignore = mp_cache->setRuntimeMesh("panels", geometry, none);
	EXPECT_EQ(mesh->getSubmeshes().size(), 1u);
}
