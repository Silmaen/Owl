/**
 * @file assetLibrary_test.cpp
 * @author Silmaen
 * @date 22/01/2025
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/Application.h>
#include <data/assets/AssetReference.h>
#include <data/assets/AssetSearchPaths.h>
#include <renderer/Renderer.h>
#include <renderer/TextureDecoder.h>
#include <renderer/gpu/RenderDevice.h>
#include <renderer/gpu/Texture.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace owl::core;
using namespace owl::app;
using namespace owl::renderer;
using namespace owl::renderer::gpu;

namespace {

auto makeTexture(const RenderDevice& iDevice, const uint32_t iSide) -> owl::shared<Texture2D> {
	return Texture2D::create(iDevice, Texture::Specification{.size = {iSide, iSide}, .format = ImageFormat::Rgba8});
}

void writeImage(const std::filesystem::path& iPath, const uint32_t iSide) {
	std::filesystem::create_directories(iPath.parent_path());
	const std::vector<uint8_t> pixels(static_cast<size_t>(iSide) * iSide * 4, 0x80);
	ASSERT_TRUE(writeImagePng(iPath, {iSide, iSide}, pixels));
}

}// namespace

TEST(AssetLibrary, DummyTexture) {
	Log::init(Log::Level::Off);
	const AppParams params{.name = "super boby",
						   .renderer = gpu::RenderAPI::Type::Null,
						   .hasGui = false,
						   .isDummy = true};
	auto app = owl::mkShared<Application>(params);
	{
		const auto lists = app->getRenderer().getTextureLibrary().list();
		EXPECT_GT(lists.size(), 0);
	}
	Application::invalidate();
	app.reset();
	Log::invalidate();
}

TEST(AssetLibrary, RemoveClearAndSize) {
	Log::init(Log::Level::Off);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	{
		Renderer::TextureLibrary lib;
		EXPECT_EQ(lib.size(), 0);
		auto small = makeTexture(renderer.getDevice(), 2);
		auto big = makeTexture(renderer.getDevice(), 8);
		auto other = makeTexture(renderer.getDevice(), 4);
		lib.add("small", small);
		lib.add("big", big);
		lib.add("other", other);
		EXPECT_EQ(lib.size(), 3);

		EXPECT_TRUE(lib.remove("small"));
		EXPECT_FALSE(lib.remove("small"));
		EXPECT_FALSE(lib.exists("small"));
		EXPECT_EQ(lib.size(), 2);
		EXPECT_EQ(small->getSize().x(), 2);

		const auto removed = lib.removeIf([](const std::string&, const owl::shared<Texture2D>& iTexture) -> bool {
			return iTexture->getSize().x() > 4;
		});
		EXPECT_EQ(removed, 1);
		EXPECT_FALSE(lib.exists("big"));
		EXPECT_TRUE(lib.exists("other"));

		lib.clear();
		EXPECT_EQ(lib.size(), 0);
		EXPECT_FALSE(lib.exists("other"));
	}
	Log::invalidate();
}

TEST(AssetLibrary, IsInDirectory) {
	const auto root = std::filesystem::temp_directory_path() / "owl_is_in_directory";
	EXPECT_TRUE(owl::data::assets::isInDirectory(root / "textures" / "a.png", root));
	EXPECT_TRUE(owl::data::assets::isInDirectory(root / "x" / ".." / "a.png", root));
	EXPECT_FALSE(owl::data::assets::isInDirectory(root / ".." / "a.png", root));
	EXPECT_FALSE(owl::data::assets::isInDirectory(root.parent_path() / "owl_is_in_directory_other" / "a.png", root));
	EXPECT_FALSE(owl::data::assets::isInDirectory({}, root));
	EXPECT_FALSE(owl::data::assets::isInDirectory(root / "a.png", {}));
}

TEST(AssetLibrary, ProjectSwitchReadsTheNewTextureOfTheSameName) {
	Log::init(Log::Level::Off);
	const AppParams params{.name = "project switch",
						   .renderer = gpu::RenderAPI::Type::Null,
						   .hasGui = false,
						   .isDummy = true};
	auto app = owl::mkShared<Application>(params);
	const auto root = std::filesystem::temp_directory_path() / "owl_project_switch_test";
	std::filesystem::remove_all(root);
	const auto first = root / "first";
	const auto second = root / "second";
	writeImage(first / "textures" / "same.png", 2);
	writeImage(second / "textures" / "same.png", 4);
	const std::string name = "nam:textures/same.png";
	auto& library = app->getRenderer().getTextureLibrary();
	auto kept = makeTexture(app->getRenderer().getDevice(), 1);
	library.add("kept", kept);

	app->addAssetDirectory({.title = "first", .assetsPath = first});
	const auto fromFirst = Texture2D::createFromSerializedForDeserialize(app->getRenderer(), name);
	ASSERT_NE(fromFirst, nullptr);
	EXPECT_EQ(fromFirst->getSize().x(), 2);
	EXPECT_EQ(Texture2D::createFromSerializedForDeserialize(app->getRenderer(), name), fromFirst);

	app->removeAssetDirectory(first);
	EXPECT_FALSE(library.exists(name));
	EXPECT_TRUE(library.exists("kept"));

	app->addAssetDirectory({.title = "second", .assetsPath = second});
	const auto fromSecond = Texture2D::createFromSerializedForDeserialize(app->getRenderer(), name);
	ASSERT_NE(fromSecond, nullptr);
	EXPECT_NE(fromSecond, fromFirst);
	EXPECT_EQ(fromSecond->getSize().x(), 4);
	EXPECT_TRUE(owl::data::assets::isInDirectory(fromSecond->getPath(), second));
	EXPECT_EQ(app->unloadAssetsFrom(second), 1);
	EXPECT_EQ(app->unloadAssetsFrom({}), 0);

	app->removeAssetDirectory(second);
	library.clear();
	std::filesystem::remove_all(root);
	Application::invalidate();
	app.reset();
	Log::invalidate();
}

TEST(AssetLibrary, GuidReferenceFollowsARenameAndAppliesImportSettings) {
	Log::init(Log::Level::Off);
	const AppParams params{.name = "guid reference",
						   .renderer = gpu::RenderAPI::Type::Null,
						   .hasGui = false,
						   .isDummy = true};
	auto app = owl::mkShared<Application>(params);
	const auto root = std::filesystem::temp_directory_path() / "owl_guid_reference_test";
	std::filesystem::remove_all(root);
	writeImage(root / "textures" / "hero.png", 2);
	app->addAssetDirectory({.title = "project", .assetsPath = root}, true);
	auto& registry = app->getAssetRegistry();
	const auto guid = registry.findGuid("textures/hero.png");
	ASSERT_TRUE(guid);
	auto meta = registry.find(*guid)->meta;
	meta.texture.nearest = true;
	ASSERT_TRUE(registry.setMeta(meta));

	auto& library = app->getRenderer().getTextureLibrary();
	const auto texture = Texture2D::createFromSerializedForDeserialize(app->getRenderer(), "nam:textures/hero.png");
	ASSERT_NE(texture, nullptr);
	EXPECT_EQ(texture->getFilterMode(), FilterMode::Nearest);
	const auto reference = texture->getSerializeString();
	EXPECT_EQ(reference, owl::data::assets::formatReference(*guid, "textures/hero.png"));
	EXPECT_EQ(Texture2D::createFromSerializedForDeserialize(app->getRenderer(), reference), texture);

	ASSERT_TRUE(registry.moveFile(root / "textures" / "hero.png", root / "sprites" / "player.png"));
	library.clear();
	const auto moved = Texture2D::createFromSerializedForDeserialize(app->getRenderer(), reference);
	ASSERT_NE(moved, nullptr);
	EXPECT_TRUE(owl::data::assets::isInDirectory(moved->getPath(), root / "sprites"));
	EXPECT_EQ(moved->getSerializeString(), owl::data::assets::formatReference(*guid, "sprites/player.png"));
	EXPECT_EQ(owl::data::assets::toAssetPath(reference), "sprites/player.png");

	app->removeAssetDirectory(root);
	library.clear();
	std::filesystem::remove_all(root);
	Application::invalidate();
	app.reset();
	Log::invalidate();
}
