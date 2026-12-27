/**
 * @file Texture_test.cpp
 * @author Silmaen
 * @date 08/01/2025
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include "renderer/gpu/Texture.h"
#include "renderer/gpu/null/Texture.h"

#include "renderer/gpu/RenderDevice.h"

#include <string>

using namespace owl::renderer;
using namespace owl::renderer::gpu;

TEST(TextureSpecifications, stringDefinition) {
	Texture::Specification spec{.size = {15, 156}, .format = ImageFormat::R8, .generateMips = true};
	{
		const null::Texture2D tex(spec);
		EXPECT_STREQ(tex.getSerializeString().c_str(), "spec:15:156:R8:true");
	}
	spec.size = {0, 0};
	{
		const null::Texture2D tex(spec);
		EXPECT_STREQ(tex.getSerializeString().c_str(), "emp:");
	}
}

TEST(TextureSpecifications, PixelSize) {
	Texture::Specification spec{.size = {15, 156}, .format = ImageFormat::R8, .generateMips = true};
	EXPECT_EQ(spec.getPixelSize(), 1);
	spec.format = ImageFormat::None;
	EXPECT_EQ(spec.getPixelSize(), 0);
	spec.format = ImageFormat::Rgb8;
	EXPECT_EQ(spec.getPixelSize(), 3);
	spec.format = ImageFormat::Rgba8;
	EXPECT_EQ(spec.getPixelSize(), 4);
	spec.format = ImageFormat::Rgba32F;
	EXPECT_EQ(spec.getPixelSize(), 16);
}

// Round-trip Specification::toString/fromString — covers the parsing branches.
TEST(TextureSpecifications, FromStringRoundTrip) {
	const Texture::Specification spec{.size = {640, 480}, .format = ImageFormat::Rgba8, .generateMips = false};
	const std::string serialized = spec.toString();
	Texture::Specification parsed;
	EXPECT_TRUE(parsed.fromString(serialized));
	EXPECT_EQ(parsed.size.x(), 640u);
	EXPECT_EQ(parsed.size.y(), 480u);
	EXPECT_EQ(parsed.format, ImageFormat::Rgba8);
	EXPECT_FALSE(parsed.generateMips);

	// Unknown enum name → falls back to Rgb8.
	EXPECT_TRUE(parsed.fromString("32:32:NoSuchFormat:true"));
	EXPECT_EQ(parsed.format, ImageFormat::Rgb8);
	EXPECT_TRUE(parsed.generateMips);

	// A size that is not a number is refused and leaves the specification as it was.
	EXPECT_FALSE(parsed.fromString("32:-1:Rgba8:false"));
	EXPECT_FALSE(parsed.fromString("4x:32"));
	EXPECT_EQ(parsed.size.x(), 32u);
	EXPECT_TRUE(parsed.generateMips);
}

TEST(TextureSpecifications, MipmapsAreOffByDefault) {
	const Texture::Specification spec{.size = {256, 64}};
	EXPECT_FALSE(spec.generateMips);
	EXPECT_EQ(spec.getMipLevelCount(), 1u);
	Texture::Specification parsed;
	parsed.generateMips = true;
	EXPECT_TRUE(parsed.fromString("32:32:Rgba8"));
	EXPECT_FALSE(parsed.generateMips);
}

TEST(TextureSpecifications, MipLevelCountCoversTheFullChain) {
	Texture::Specification spec{.size = {256, 64}, .generateMips = true};
	EXPECT_EQ(spec.getMipLevelCount(), 9u);
	spec.size = {300, 17};
	EXPECT_EQ(spec.getMipLevelCount(), 9u);
	spec.size = {1, 1};
	EXPECT_EQ(spec.getMipLevelCount(), 1u);
	spec.size = {0, 0};
	EXPECT_EQ(spec.getMipLevelCount(), 1u);
	spec.size = {256, 64};
	spec.filterMode = FilterMode::Nearest;
	EXPECT_EQ(spec.getMipLevelCount(), 1u);
	spec.filterMode = FilterMode::PixelArt;
	EXPECT_EQ(spec.getMipLevelCount(), 1u);
}

// Texture2D::createFromSerialized with no API initialised still handles the
// short / unknown-prefix cases and returns nullptr.
TEST(Texture, CreateFromSerializedShortAndUnknown) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	const RenderDevice device{RenderAPI::Type::Null};
	EXPECT_EQ(Texture2D::createFromSerialized(device, ""), nullptr);
	EXPECT_EQ(Texture2D::createFromSerialized(device, "ab"), nullptr);
	EXPECT_EQ(Texture2D::createFromSerialized(device, "xxx:foo"), nullptr);
	owl::core::Log::invalidate();
}

TEST(Texture, CreateFromString) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	// The test checks the textures without a render API: a device on an unknown API.
	const RenderDevice unknown{RenderAPI::Type{255}};
	{
		const auto tex = Texture2D::createFromSerialized(unknown, "");
		EXPECT_EQ(tex, nullptr);
	}
	{
		const auto tex = Texture2D::createFromSerialized(unknown, "superbob");
		EXPECT_EQ(tex, nullptr);
	}
	{
		// unitilialized renderer
		const auto tex = Texture2D::createFromSerialized(unknown, "emp:");
		EXPECT_EQ(tex, nullptr);
	}
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	{
		const auto tex = Texture2D::createFromSerialized(renderer.getDevice(), "emp:");
		EXPECT_FALSE(tex->isLoaded());
	}
	{
		const auto tex = Texture2D::createFromSerialized(renderer.getDevice(), "siz:15:156:R8:true");
		EXPECT_EQ(tex->getSpecification().format, ImageFormat::R8);
	}
	// A size that is not a number (an untrusted asset) is refused, never thrown.
	for (const std::string bad: {"siz:", "siz:;ilterMo", "siz:12", "siz:12:x:R8:true", "siz:99999999999:1:R8:true"}) {
		const auto tex = Texture2D::createFromSerialized(renderer.getDevice(), bad);
		EXPECT_EQ(tex, nullptr) << bad;
	}
	{
		const auto tex = Texture2D::createFromSerialized(renderer.getDevice(), "nam:bob");
		EXPECT_EQ(tex, nullptr);
	}
	{
		const auto tex = Texture2D::createFromSerialized(renderer.getDevice(), "pat:bob");
		EXPECT_EQ(tex, nullptr);
	}
	owl::core::Log::invalidate();
}

TEST(Texture, backendIdIsTheComparedIdentity) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	{
		const auto first = Texture2D::create(renderer.getDevice(), Texture2D::Specification{.size = {2, 2}});
		const auto second = Texture2D::create(renderer.getDevice(), Texture2D::Specification{.size = {4, 4}});
		EXPECT_EQ(first->getBackendId(), first->getRendererId());
		EXPECT_EQ(*first == *second, first->getBackendId() == second->getBackendId());
	}
	owl::core::Log::invalidate();
}
