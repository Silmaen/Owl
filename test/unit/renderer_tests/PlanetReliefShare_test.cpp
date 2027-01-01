/**
 * @file PlanetReliefShare_test.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/PlanetReliefShare.h>
#include <renderer/PlanetTerrain.h>
#include <renderer/Renderer.h>
#include <renderer/gpu/RenderDevice.h>
#include <renderer/gpu/Texture.h>

#include <cstdint>

using namespace owl;
using namespace owl::renderer;

namespace {

class PlanetReliefShareTest : public testing::Test {
protected:
	[[nodiscard]] auto keyOf(const shared<const PlanetSurface>& iSurface, const uint32_t iSide) const
			-> PlanetReliefShare::Key {
		return {.device = &m_renderer.getDevice(), .surface = iSurface, .side = iSide};
	}

	[[nodiscard]] static auto makeSurface() -> shared<const PlanetSurface> {
		return mkShared<const PlanetSurface>(PlanetSettings{}, PlanetHeightMap{}, 3);
	}

	[[nodiscard]] auto makeMap() -> shared<gpu::Texture2D> {
		return gpu::Texture2D::create(m_renderer.getDevice(), gpu::Texture2D::Specification{.size = {3, 2}});
	}

	Renderer m_renderer{gpu::RenderAPI::Type::Null};
	PlanetReliefShare m_share;
};

}// namespace

TEST_F(PlanetReliefShareTest, AMapIsFoundForItsSurfaceAndSideOnly) {
	const auto surface = makeSurface();
	const auto map = makeMap();
	ASSERT_NE(map, nullptr);
	m_share.publish(keyOf(surface, 192), map);
	EXPECT_EQ(m_share.find(keyOf(surface, 192)), map);
	EXPECT_EQ(m_share.find(keyOf(surface, 64)), nullptr);
	EXPECT_EQ(m_share.find(keyOf(makeSurface(), 192)), nullptr);
}

TEST_F(PlanetReliefShareTest, ABakeIsGivenUpWithItsToken) {
	const auto surface = makeSurface();
	EXPECT_FALSE(m_share.isBaking(keyOf(surface, 192)));
	auto token = m_share.startBake(keyOf(surface, 192));
	EXPECT_TRUE(m_share.isBaking(keyOf(surface, 192)));
	EXPECT_FALSE(m_share.isBaking(keyOf(surface, 64)));
	token.reset();
	EXPECT_FALSE(m_share.isBaking(keyOf(surface, 192)));
}

TEST_F(PlanetReliefShareTest, NothingIsKeptAlive) {
	auto surface = makeSurface();
	auto map = makeMap();
	m_share.publish(keyOf(surface, 192), map);
	const weak<gpu::Texture2D> watched = map;
	map.reset();
	EXPECT_TRUE(watched.expired());
	EXPECT_EQ(m_share.find(keyOf(surface, 192)), nullptr);
	const weak<const PlanetSurface> watchedSurface = surface;
	surface.reset();
	EXPECT_TRUE(watchedSurface.expired());
	// The dead entry goes when another one comes.
	const auto other = makeSurface();
	const auto token = m_share.startBake(keyOf(other, 192));
	EXPECT_EQ(m_share.getEntryCount(), 1u);
}
