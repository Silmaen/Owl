/**
 * @file Shader.cpp
 * @author Silmaen
 * @date 07/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "app/Application.h"
#include "data/assets/AssetSearchPaths.h"
#include "null/Shader.h"
#include "platform/FileUtils.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/Shader.h"
#include "renderer/utils/shaderFileUtils.h"
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
#include "opengl/Shader.h"
#endif
#include "vulkan/Shader.h"
#endif
#if OWL_WITH_WEBGPU
#include "webgpu/Shader.h"
#endif

#include <magic_enum/magic_enum.hpp>

#include <format>

namespace owl::renderer::gpu {

auto Shader::create(const RenderDevice& iDevice, const Specification& iShaderName) -> shared<Shader> {
	auto shaderDir = std::filesystem::path{"shaders"};
	if (!iShaderName.shaderName.renderer.empty()) {
		shaderDir /= iShaderName.shaderName.renderer;
	}
	shaderDir /= iShaderName.shaderName.name;
	if (iDevice.requireInit()) {
		const auto result = Renderer::TextureLibrary::find(std::format("{}.slang", shaderDir.string()));
		if (!result.has_value()) {
			OWL_CORE_ERROR("Shader: Cannot load shader '{}', its asset is not found.", iShaderName.shaderName.name)
			return nullptr;
		}
		shaderDir = result.value().parent_path() / iShaderName.shaderName.name;
	}
	return create(iDevice, shaderDir);
}

namespace {

auto collectShaderSources(const std::filesystem::path& iFile, const std::string& iName, const std::string& iShaderName,
						  std::vector<std::filesystem::path>& oSources) -> bool {
	// Try to find as a .slang file first
	const auto slangPath = std::filesystem::path(iFile.string() + ".slang");
	if ((exists(slangPath) && is_regular_file(slangPath)) || data::assets::isPackedAsset(slangPath)) {
		oSources = {slangPath};
	} else if (exists(iFile) && is_regular_file(iFile)) {
		oSources = {iFile};
	} else if (is_directory(iFile)) {
		for (const auto& f: std::filesystem::directory_iterator(iFile)) {
			if (f.path().stem() != iName)
				continue;
			oSources.push_back(f);
		}
		if (oSources.empty()) {
			OWL_CORE_ERROR("Shader: Cannot find shader '{}' in directory '{}'.", iShaderName, iFile.string())
			return false;
		}
	} else {
		if (exists(iFile.parent_path())) {
			for (const auto& f: std::filesystem::directory_iterator(iFile.parent_path())) {
				if (f.path().stem() != iName)
					continue;
				oSources.push_back(f);
			}
		}
		if (oSources.empty()) {
			OWL_CORE_ERROR("Shader: Cannot find shader '{}' for '{}'.", iShaderName, iFile.string())
			return false;
		}
	}
	return true;
}

}// namespace

auto Shader::create(const RenderDevice& iDevice, const std::filesystem::path& iFile) -> shared<Shader> {
	std::vector<std::filesystem::path> sources;
	auto name = iFile.stem().string();
	auto renderer = iFile.parent_path().filename().string();
	auto shad = composeName({.name = name, .renderer = renderer});
	if (iDevice.requireInit() && !collectShaderSources(iFile, name, shad, sources))
		return nullptr;
	OWL_CORE_TRACE("Shader: Creating shader '{}' for renderer '{}' ({} API).", name, renderer,
				   magic_enum::enum_name(iDevice.getApi()))
	shared<Shader> shader = nullptr;
	switch (iDevice.getApi()) {
#if OWL_WITH_WEBGPU
		case RenderAPI::Type::WebGpu:
			shader = mkShared<webgpu::Shader>(name, renderer);
			break;
#else
		case RenderAPI::Type::WebGpu:
#endif
		case RenderAPI::Type::Null:
			shader = mkShared<null::Shader>(name, renderer, sources);
			break;
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
		case RenderAPI::Type::OpenGL:
			shader = mkShared<opengl::Shader>(name, renderer, sources);
			break;
#else
		case RenderAPI::Type::OpenGL:
			break;// No OpenGL backend on Android
#endif
		case RenderAPI::Type::Vulkan:
			shader = mkShared<vulkan::Shader>(name, renderer, sources);
			break;
#else
		case RenderAPI::Type::OpenGL:
		case RenderAPI::Type::Vulkan:
			break;// GPU backends not built (no Vulkan nor OpenGL in this build)
#endif
	}
	if (shader) {
		if (sources.size() == 1)
			shader->m_sourcePath = sources.front();
		else if (const auto slang = std::filesystem::path(iFile.string() + ".slang"); is_regular_file(slang))
			shader->m_sourcePath = slang;
		else if (iFile.extension() == ".slang" && is_regular_file(iFile))
			shader->m_sourcePath = iFile;
	}
	return shader;
}

auto Shader::createFromSource(const RenderDevice& iDevice, const std::string& iShaderName, const std::string& iRenderer,
							  [[maybe_unused]] const std::string& iSlangSource) -> shared<Shader> {
	switch (iDevice.getApi()) {
#if OWL_WITH_WEBGPU
		case RenderAPI::Type::WebGpu:
			// No compiler on the Web: the baked stages of the shader of that name.
			return mkShared<webgpu::Shader>(iShaderName, iRenderer);
#else
		case RenderAPI::Type::WebGpu:
#endif
		case RenderAPI::Type::Null:
			return mkShared<null::Shader>(iShaderName, iRenderer, std::vector<std::filesystem::path>{});
#if OWL_WITH_NATIVE_GPU
#if OWL_WITH_DESKTOP
		case RenderAPI::Type::OpenGL:
			return mkShared<opengl::Shader>(iShaderName, iRenderer, iSlangSource);
#else
		case RenderAPI::Type::OpenGL:
			break;// No OpenGL backend on Android
#endif
		case RenderAPI::Type::Vulkan:
			return mkShared<vulkan::Shader>(iShaderName, iRenderer, iSlangSource);
#else
		case RenderAPI::Type::OpenGL:
		case RenderAPI::Type::Vulkan:
			break;
#endif
	}
	OWL_CORE_WARN("Shader: Cannot create '{}' from a source without a render backend.", iShaderName)
	return nullptr;
}

Shader::~Shader() = default;

auto Shader::reload() -> bool {
	OWL_PROFILE_FUNCTION()

	if (m_sourcePath.empty() || !std::filesystem::is_regular_file(m_sourcePath)) {
		OWL_CORE_ERROR("Shader: Cannot reload '{}', source file '{}' not found.", getFullName(), m_sourcePath.string())
		return false;
	}
#if OWL_WITH_NATIVE_GPU
	const auto source = renderer::utils::readShaderSource(m_sourcePath);
#else
	const auto source = platform::fileToString(m_sourcePath);
#endif
	if (!recompile(source)) {
		OWL_CORE_ERROR("Shader: Reload of '{}' failed ({}), the previous version stays in use.", getFullName(),
					   m_sourcePath.string())
		return false;
	}
	++m_generation;
	onRecompiled();
	OWL_CORE_DEBUG("Shader: '{}' reloaded from '{}'.", getFullName(), m_sourcePath.string())
	return true;
}

auto Shader::decomposeName(const std::string& iFullName) -> ShaderName {
	ShaderName result;
	auto pos = iFullName.find('#');
	if (pos == std::string::npos) {
		result.name = iFullName;
		result.renderer = "";
	} else {
		result.renderer = iFullName.substr(0, pos);
		result.name = iFullName.substr(pos + 1);
		if (result.name.empty()) {
			OWL_CORE_ERROR("Shader: Cannot decompose the shader name '{}'.", iFullName)
			result.renderer = "";
		}
	}
	return result;
}

auto Shader::composeName(const ShaderName& iNames) -> std::string {
	if (iNames.renderer.empty())
		return iNames.name;
	return std::format("{}#{}", iNames.renderer, iNames.name);
}

}// namespace owl::renderer::gpu
