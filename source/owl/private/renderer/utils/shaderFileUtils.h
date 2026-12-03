/**
 * @file shaderFileUtils.h
 * @author Silmaen
 * @date 06/02/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "renderer/gpu/Shader.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/**
 * @brief
 *  Namespace gathering utility functions used across different renderers.
 */
namespace owl::renderer::utils {

/// Shader formats a Slang source compiles to, one per target platform of a game.
enum struct ShaderTarget : uint8_t {
	/// SPIR-V 1.6 with `BACKEND_VULKAN`, for the desktop Vulkan backend.
	Vulkan,
	/// SPIR-V for `GL_ARB_gl_spirv` (`glsl_450` profile) with `BACKEND_OPENGL`.
	OpenGl,
	/// SPIR-V 1.3 with `BACKEND_VULKAN`, for Vulkan 1.1 Android devices.
	VulkanAndroid,
	/// WGSL with `BACKEND_WEBGPU`, for the browser.
	WebGpu,
};

/// Target of the Vulkan backend of the running platform: SPIR-V 1.3 on Android, 1.6 elsewhere.
#ifdef OWL_PLATFORM_ANDROID
constexpr ShaderTarget g_VulkanTarget = ShaderTarget::VulkanAndroid;
#else
constexpr ShaderTarget g_VulkanTarget = ShaderTarget::Vulkan;
#endif

/**
 * @brief
 *  Folder of a target under `shaders/<renderer>/spirv/` and in the shader cache, also its name in the logs.
 * @param[in] iTarget Shader target.
 * @return `vulkan`, `opengl`, `vulkan_android` or `webgpu`.
 */
OWL_API auto getShaderTargetFolder(ShaderTarget iTarget) -> std::string;

/**
 * @brief
 *  Find a shader target by its folder name.
 * @param[in] iFolder Folder name (`getShaderTargetFolder`).
 * @return The target, or nothing for an unknown name.
 */
OWL_API auto parseShaderTarget(std::string_view iFolder) -> std::optional<ShaderTarget>;

/**
 * @brief
 *  Slang profile of a target.
 * @param[in] iTarget Shader target.
 * @return `spirv_1_6`, `glsl_450`, `spirv_1_3` or `wgsl`.
 */
OWL_API auto getShaderTargetProfile(ShaderTarget iTarget) -> std::string_view;

/**
 * @brief
 *  Preprocessor macro a target defines to 1 for the shaders.
 * @param[in] iTarget Shader target.
 * @return `BACKEND_VULKAN` (both Vulkan targets), `BACKEND_OPENGL` or `BACKEND_WEBGPU`.
 */
OWL_API auto getShaderTargetMacro(ShaderTarget iTarget) -> std::string_view;

/**
 * @brief
 *  Get the on-disk cache directory used for compiled SPIR-V binaries.
 * @param[in] iRenderer Engine renderer name (e.g. "vulkan", "opengl").
 * @param[in] iRendererApi Specific backend API qualifier (e.g. "1.4", "4.5").
 * @return Absolute path under the working directory.
 */
OWL_API auto getCacheDirectory(const std::string& iRenderer, const std::string& iRendererApi) -> std::filesystem::path;

/**
 * @brief
 *  Create the shader cache directory when it does not yet exist.
 * @param[in] iRenderer Engine renderer name.
 * @param[in] iRendererApi Specific backend API qualifier.
 */
OWL_API void createCacheDirectoryIfNeeded(const std::string& iRenderer, const std::string& iRendererApi);

/**
 * @brief
 *  Compute the cached SPIR-V file path for a given shader stage.
 * @param[in] iShaderName Logical shader name (without extension).
 * @param[in] iRenderer Engine renderer name.
 * @param[in] iRendererApi Specific backend API qualifier.
 * @param[in] iType Shader stage (vertex / fragment / ...).
 * @return Absolute path to the cache file.
 */
OWL_API auto getShaderCachedPath(const std::string& iShaderName, const std::string& iRenderer,
								 const std::string& iRendererApi, const gpu::ShaderType& iType)
		-> std::filesystem::path;

/**
 * @brief
 *  Resolve the source shader file path.
 * @param[in] iShaderName Logical shader name.
 * @param[in] iRenderer Engine renderer name.
 * @param[in] iRendererApi Specific backend API qualifier.
 * @param[in] iType Shader stage.
 * @return Absolute path to the source file (looked up via the texture/asset library).
 */
OWL_API auto getShaderPath(const std::string& iShaderName, const std::string& iRenderer,
						   const std::string& iRendererApi, const gpu::ShaderType& iType) -> std::filesystem::path;

/**
 * @brief
 *  Build the assets-relative path of a shader file (used for pack lookups).
 * @param[in] iShaderName Logical shader name.
 * @param[in] iRenderer Engine renderer name.
 * @param[in] iRendererApi Specific backend API qualifier.
 * @param[in] iType Shader stage.
 * @return Relative path under `shaders/<renderer>/<api>/`.
 */
OWL_API auto getRelativeShaderPath(const std::string& iShaderName, const std::string& iRenderer,
								   const std::string& iRendererApi, const gpu::ShaderType& iType)
		-> std::filesystem::path;

/**
 * @brief
 *  Get the source file extension for a given shader stage.
 * @param[in] iStage Shader stage.
 * @return File extension including the leading dot.
 */
OWL_API auto getExtension(const gpu::ShaderType& iStage) -> std::string;

/**
 * @brief
 *  Get the cache file extension for a given shader stage.
 * @param[in] iStage Shader stage.
 * @return Cache extension including the leading dot.
 */
OWL_API auto getCacheExtension(const gpu::ShaderType& iStage) -> std::string;

/**
 * @brief
 *  Read a cached SPIR-V binary from disk.
 * @param[in] iFile Path to the cached `.spv` file.
 * @return The SPIR-V word stream (empty on read error).
 */
OWL_API auto readCachedShader(const std::filesystem::path& iFile) -> std::vector<uint32_t>;

/**
 * @brief
 *  Write a SPIR-V binary to the cache.
 * @param[in] iFile Destination cache file.
 * @param[in] iData The SPIR-V word stream to persist.
 * @return True on success.
 */
OWL_API auto writeCachedShader(const std::filesystem::path& iFile, const std::vector<uint32_t>& iData) -> bool;

struct ShaderReflectionData {
	struct UniformBuffer {
		std::string name;
		uint32_t binding = 0;
		size_t size = 0;
		size_t memberCount = 0;
	};
	struct SampledImage {
		std::string name;
		uint32_t binding = 0;
		uint32_t descriptorCount = 0;
	};
	std::vector<UniformBuffer> uniformBuffers;
	std::vector<SampledImage> sampledImages;
};

OWL_API auto shaderReflect(const std::string& iShaderName, const std::string& iRenderer,
						   const std::string& iRendererApi, gpu::ShaderType iStage,
						   const std::vector<uint32_t>& iShaderData) -> ShaderReflectionData;

/**
 * @brief
 *  Hash of a shader cache key, kept beside a stored SPIR-V as `<file>.hash`.
 *
 * FNV-1a over 64 bits, so that the host that bakes a game and the runner that reads it agree whatever their standard
 * library (`std::hash` differs between libstdc++ and libc++: Android, MinGW).
 * @param[in] iSource The cache key (`getShaderCacheKey`).
 * @return The hash, in decimal.
 */
OWL_API auto computeShaderHash(const std::string& iSource) -> std::string;

/**
 * @brief
 *  Build the cache key of a Slang shader: everything that changes the compiled output.
 *  Pass it to `isShaderCacheValid` / `writeShaderHash` instead of the bare source. The Slang version comes from the
 *  build, so that a runner without the compiler checks the keys of its baked shaders.
 * @param[in] iSource Slang source.
 * @param[in] iModuleName Shader name (the module path inside the asset tree).
 * @param[in] iTarget Target format (selects the profile and the `BACKEND_*` macro).
 * @return The key: target, module, Slang version, macros, profile and source.
 */
OWL_API auto getShaderCacheKey(const std::string& iSource, const std::string& iModuleName, ShaderTarget iTarget)
		-> std::string;

/**
 * @brief
 *  Make Slang's SPIR-V valid for `GL_ARB_gl_spirv`: the Vulkan-only `InstanceIndex` / `VertexIndex` built-ins become
 *  the OpenGL `InstanceId` / `VertexId` (`gl_InstanceID`, `gl_VertexID`). Slang subtracts the base instance / vertex
 *  from them, which is exact as long as draws use a zero base, as every Owl draw does. The fragment origin
 *  `OriginUpperLeft` becomes `OriginLowerLeft`, the OpenGL window origin the GLSL path has: `SV_Position` then counts
 *  rows from the bottom, like the rows of an OpenGL texture.
 * @param[in,out] ioSpirv SPIR-V words, patched in place.
 * @return Number of decorations and execution modes changed.
 */
OWL_API auto remapBuiltinsForOpenGl(std::vector<uint32_t>& ioSpirv) -> uint32_t;

/**
 * @brief
 *  Translate an OpenGL SPIR-V module (`compileShader(..., ShaderTarget::OpenGl)`) into GLSL 4.50 core source, for OpenGL
 *  drivers without `GL_ARB_gl_spirv`. Bindings and locations are kept, so the reflection of the SPIR-V applies.
 * @param[in] iSpirv SPIR-V words of one entry point.
 * @param[in] iName Shader name, for the logs.
 * @return The GLSL source, or nothing when the translation fails.
 */
OWL_API auto crossCompileToGlsl(const std::vector<uint32_t>& iSpirv, const std::string& iName)
		-> std::optional<std::string>;

/**
 * @brief
 *  Check whether the cached binary still matches the current source hash.
 * @param[in] iCachedPath Path to the cache file.
 * @param[in] iSource Current shader source.
 * @return True when the cache is up-to-date.
 */
OWL_API auto isShaderCacheValid(const std::filesystem::path& iCachedPath, const std::string& iSource) -> bool;

/**
 * @brief
 *  Persist the source hash next to the cached binary so future reads can validate it.
 * @param[in] iCachedPath Path to the cache file.
 * @param[in] iSource Current shader source whose hash is written.
 */
OWL_API void writeShaderHash(const std::filesystem::path& iCachedPath, const std::string& iSource);

/**
 * @brief
 *  Path of a stage compiled at build time, relative to an asset folder.
 * @param[in] iShaderName Shader name (file stem of the Slang source).
 * @param[in] iRenderer Renderer folder (`renderer2D`, `bitonic_sort`...).
 * @param[in] iRendererApi Target folder (`getShaderTargetFolder` of a SPIR-V target).
 * @param[in] iType Shader stage.
 * @return `shaders/<renderer>/spirv/<api>/<name>.<stage>.spv`, with its `.hash` next to it.
 */
OWL_API auto getPrecompiledShaderPath(const std::string& iShaderName, const std::string& iRenderer,
									  const std::string& iRendererApi, const gpu::ShaderType& iType)
		-> std::filesystem::path;

/// SPIR-V per stage, as the backends consume it.
using SpirvStages = std::unordered_map<gpu::ShaderType, std::vector<uint32_t>>;

/**
 * @brief
 *  Check that a word stream is a well-formed SPIR-V module, before a driver reads it.
 *
 *  The header (magic number, non-zero id bound), instructions that fill the stream exactly and end with
 *  `OpFunctionEnd`, the `OpMemoryModel` and an `OpEntryPoint` of the expected stage. Catches truncated, garbled, foreign or misplaced files: a driver given
 *  invalid SPIR-V is in undefined behaviour (Mesa can crash on the next pipeline), so it must not see them. What only
 *  the driver can judge (types, capabilities) is caught at module or pipeline creation.
 * @param[in] iSpirv SPIR-V words.
 * @param[in] iStage Stage the module must have an entry point for, or `ShaderType::None` to accept any.
 * @return Why the module is rejected, or nothing when it is well formed.
 */
OWL_API auto checkSpirv(const std::vector<uint32_t>& iSpirv, gpu::ShaderType iStage = gpu::ShaderType::None)
		-> std::optional<std::string>;

/// SPIR-V of a shader and where it comes from.
struct LoadedSpirv {
	/// SPIR-V per stage.
	SpirvStages stages;
	/// Folder of the stored stages that were read, empty when they were just compiled from the Slang source.
	std::filesystem::path origin;
};

/**
 * @brief
 *  Get the SPIR-V of a shader without compiling it when its output is already known.
 *
 *  In order: the cache of the working directory, the stages compiled at build time (`getPrecompiledShaderPath` in an
 *  asset folder), then a Slang compilation whose output goes to that cache. Stored stages are used only when their
 *  hash matches `getShaderCacheKey` of the current source and `checkSpirv` accepts them, so an edited source (hot
 *  reload), another Slang version or a damaged file is compiled again; every rejected file is logged with its reason.
 *  The cache comes first so that a stored output a driver refused (`recompileSpirv`) stays replaced. Without a shader
 *  compiler (`hasShaderCompiler`, the runner of an exported game), a shader without usable stored stages fails with
 *  an error that names it.
 * @param[in] iSource Slang source of the shader.
 * @param[in] iShaderName Shader name (Slang module name).
 * @param[in] iRenderer Renderer folder of the shader.
 * @param[in] iTarget SPIR-V target of the running backend.
 * @param[in] iStages Stages that must all be found for a stored output to be used.
 * @return The SPIR-V per stage and its origin, or `std::nullopt` when the compilation fails.
 */
OWL_API auto loadOrCompileSpirv(const std::string& iSource, const std::string& iShaderName,
								const std::string& iRenderer, ShaderTarget iTarget,
								const std::vector<gpu::ShaderType>& iStages) -> std::optional<LoadedSpirv>;

/**
 * @brief
 *  Compile a shader again after a driver refused its stored SPIR-V, and put the result in the cache.
 *
 *  Logs the rejected folder, the reason and the outcome. SPIR-V that was just compiled (empty origin) is not
 *  compiled again: the same output would be refused the same way, and without a shader compiler nothing is.
 * @param[in] iSource Slang source of the shader.
 * @param[in] iShaderName Shader name (Slang module name).
 * @param[in] iRenderer Renderer folder of the shader.
 * @param[in] iTarget SPIR-V target of the running backend.
 * @param[in] iOrigin `LoadedSpirv::origin` of the refused SPIR-V.
 * @param[in] iReason What refused it, for the log.
 * @return The new SPIR-V (empty origin), or `std::nullopt` when nothing better can be produced.
 */
OWL_API auto recompileSpirv(const std::string& iSource, const std::string& iShaderName, const std::string& iRenderer,
							ShaderTarget iTarget, const std::filesystem::path& iOrigin, std::string_view iReason)
		-> std::optional<LoadedSpirv>;

/// WGSL source per stage, as the WebGPU target produces it.
using WgslStages = std::unordered_map<gpu::ShaderType, std::string>;

/// Output of `compileShader`.
struct SlangCompilationResult {
	/// SPIR-V of every entry point found (`vertexMain`, `fragmentMain`, `computeMain`), for the SPIR-V targets.
	SpirvStages spirvData;
	/// WGSL of every entry point found, for `ShaderTarget::WebGpu`.
	WgslStages wgslData;
	/// True when the module loaded and at least one entry point compiled.
	bool success = false;
};

/**
 * @brief
 *  Read a shader source and expand its `#include "name.slangh"` lines, looked up next to the file then in the
 *  `common` folder beside its renderer folder (`shaders/common/`); an included file may include others, each at most
 *  once. The cache key of the SPIR-V hashes the expanded text, so an edited include rebuilds its shaders.
 * @param[in] iFile Path of the shader source.
 * @return The expanded source, empty when the file cannot be read (an include not found is logged and left out).
 */
OWL_API auto readShaderSource(const std::filesystem::path& iFile) -> std::string;

/// A Slang compiler: source, module name and target in, code per stage out.
using ShaderCompiler = std::function<SlangCompilationResult(const std::string& iSource, const std::string& iModuleName,
															ShaderTarget iTarget)>;

/**
 * @brief
 *  Install the Slang compiler. The `OwlShaderCompiler` library installs it in every program it is linked into (Owl
 *  Nest, `OwlShaderBake`, the tests); the runner of an exported game links none and reads baked shaders only.
 * @param[in] iCompiler The compiler, or an empty function to remove it.
 * @return The compiler installed before, so that a caller (a test) can put it back.
 */
OWL_API auto setShaderCompiler(ShaderCompiler iCompiler) -> ShaderCompiler;

/**
 * @brief
 *  Tell whether a shader compiler is installed.
 * @return True in Owl Nest, the build tools and the tests; false in the runner of an exported game.
 */
OWL_API auto hasShaderCompiler() -> bool;

/**
 * @brief
 *  Compile a Slang source for a target, one module per entry point, through the installed compiler.
 * @param[in] iSource Slang source.
 * @param[in] iModuleName Slang module name.
 * @param[in] iTarget Target format.
 * @return The code per stage and the success flag; a failure, logged, when no compiler is installed.
 */
OWL_API auto compileShader(const std::string& iSource, const std::string& iModuleName, ShaderTarget iTarget)
		-> SlangCompilationResult;

/**
 * @brief
 *  Path of a WGSL stage compiled ahead of time, relative to an asset folder.
 * @param[in] iShaderName Shader name (file stem of the Slang source).
 * @param[in] iRenderer Renderer folder.
 * @param[in] iType Shader stage.
 * @return `shaders/<renderer>/wgsl/<name>.<stage>.wgsl`, with its `.hash` next to it.
 */
OWL_API auto getPrecompiledWgslPath(const std::string& iShaderName, const std::string& iRenderer,
									const gpu::ShaderType& iType) -> std::filesystem::path;

}// namespace owl::renderer::utils
