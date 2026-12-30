/**
 * @file PlanetTerrainShader_test.cpp
 * @author Silmaen
 * @date 15/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <renderer/MaterialGraph.h>
#if OWL_WITH_RENDER
#include <renderer/utils/shaderFileUtils.h>
#endif

#include <cstddef>
#include <filesystem>
#include <string>

using namespace owl;
using namespace owl::renderer;

#if OWL_WITH_RENDER
namespace {

auto findRoot() -> std::filesystem::path {
	auto cwd = std::filesystem::current_path();
	if (std::filesystem::exists(cwd / "CMakeLists.txt") && std::filesystem::exists(cwd / "engine_assets"))
		return cwd;
	return test::getRootPath();
}

}// namespace

TEST(PlanetTerrainShader, ThePlanetBlocksCompileIntoTheMeshShaderOnEveryTarget) {
	OWL_REQUIRE_SHADER_COMPILER;
	core::Log::init(core::Log::Level::Off);
	const auto shaders = findRoot() / "engine_assets" / "shaders";
	for (const auto* const block: {"planet_terrain.slangh", "planet_ramp.slangh"}) {
		MaterialProgram program;
		program.code = utils::readShaderSource(shaders / "planet" / block);
		ASSERT_FALSE(program.code.empty()) << block;
		program.key = "test";
		const auto source =
				insertMaterialProgram(utils::readShaderSource(shaders / "renderer3D" / "mesh3d.slang"), program);
		ASSERT_TRUE(source.has_value()) << block;
		for (const auto target: {utils::ShaderTarget::Vulkan, utils::ShaderTarget::OpenGl}) {
			const auto result = utils::compileShader(*source, "mesh3d_material_planet_test", target);
			EXPECT_TRUE(result.success) << block;
			EXPECT_EQ(result.spirvData.size(), 2u) << block;
		}
	}
	core::Log::invalidate();
}
TEST(PlanetTerrainShader, TheContinuousAtmosphereShellTestsTheDepthOfItsRay) {
	OWL_REQUIRE_SHADER_COMPILER;
	core::Log::init(core::Log::Level::Off);
	const auto source =
			utils::readShaderSource(findRoot() / "engine_assets" / "shaders" / "planet" / "planet_atmosphere.slang");
	ASSERT_FALSE(source.empty());
	for (const auto target: {utils::ShaderTarget::Vulkan, utils::ShaderTarget::OpenGl}) {
		const auto result = utils::compileShader(source, "planet_atmosphere_test", target);
		ASSERT_TRUE(result.success);
		const auto fragment = result.spirvData.find(gpu::ShaderType::Fragment);
		ASSERT_NE(fragment, result.spirvData.end());
		// OpExecutionMode (3 words, opcode 16) with DepthReplacing (12): the fragment writes its depth.
		const auto& words = fragment->second;
		bool replacing = false;
		for (size_t index = 0; index + 2 < words.size(); ++index)
			replacing = replacing || (words[index] == ((3u << 16u) | 16u) && words[index + 2] == 12u);
		EXPECT_TRUE(replacing);
	}
	core::Log::invalidate();
}
#endif
