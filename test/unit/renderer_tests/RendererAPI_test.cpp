/**
 * @file RendererAPI_test.cpp
 * @author Silmaen
 * @date 03/08/2023
 * Copyright (c) 2023 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <renderer/gpu/Framebuffer.h>
#include <renderer/gpu/GraphContext.h>
#include <renderer/gpu/RenderAPI.h>
#include <renderer/gpu/RenderDevice.h>
#include <renderer/gpu/Shader.h>
#include <renderer/gpu/Texture.h>
#include <renderer/gpu/UniformBuffer.h>

#include <filesystem>

using namespace owl::renderer;
using namespace owl::renderer::gpu;

TEST(RenderAPI, RenderComamand) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	const RenderDevice unknown{RenderAPI::Type{255}};
	EXPECT_EQ(unknown.getState(), RenderAPI::State::Error);
	owl::renderer::Renderer renderer{RenderAPI::Type::Null};
	EXPECT_EQ(renderer.getDevice().getState(), RenderAPI::State::Created);
	EXPECT_EQ(renderer.getDevice().getApi(), RenderAPI::Type::Null);
	renderer.getDevice().setClearColor({.4f, .4f, .4f, 1.f});
	renderer.getDevice().clear();
	renderer.getDevice().init();
	EXPECT_EQ(renderer.getDevice().getState(), RenderAPI::State::Ready);
	renderer.getDevice().setViewport(1, 1, 45, 65);
	renderer.getDevice().bindTextures({});
	renderer.getDevice().beginFrame();
	renderer.getDevice().endFrame();
	owl::core::Log::invalidate();
}

TEST(RenderAPI, badCreation) {
	// bad Type value
	owl::core::Log::init(owl::core::Log::Level::Off);
	const owl::uniq<RenderAPI> api = RenderAPI::create(RenderAPI::Type{255});
	const auto gf = GraphContext::create(RenderAPI::Type{255}, nullptr);
	const RenderDevice device{RenderAPI::Type{255}};
	const auto fb = Framebuffer::create(device, {});
	const auto ub = UniformBuffer::create(device, 0, 0, "Renderer2D");
	const auto tex = Texture2D::create(device, std::filesystem::path());
	const auto tex2 = Texture2D::create(device, Texture2D::Specification{.size = {1, 1}});
	const auto shader = Shader::create(device, std::filesystem::path());
	const auto shader2 = Shader::create(device, "bob2");
	EXPECT_TRUE(api == nullptr);
	EXPECT_TRUE(gf == nullptr);
	EXPECT_TRUE(fb == nullptr);
	EXPECT_TRUE(ub == nullptr);
	EXPECT_TRUE(tex == nullptr);
	EXPECT_TRUE(tex2 == nullptr);
	EXPECT_TRUE(shader == nullptr);
	EXPECT_TRUE(shader2 == nullptr);
	owl::core::Log::invalidate();
}

TEST(RenderAPI, creation) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	const auto api = RenderAPI::create(RenderAPI::Type::Null);
	ASSERT_TRUE(api);
	EXPECT_EQ(api->getState(), RenderAPI::State::Created);
	api->init();
	EXPECT_EQ(api->getState(), RenderAPI::State::Ready);
	EXPECT_EQ(api->getApi(), RenderAPI::Type::Null);
	owl::core::Log::invalidate();
}
