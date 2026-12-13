/**
 * @file GraphContext.cpp
 * @author Silmaen
 * @date 07/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "core/Macros.h"
#include "core/external/opengl46.h"

#include "GpuProfiler.h"
#include "GraphContext.h"

#include <cstdint>
#include <string_view>

#ifdef OWL_PLATFORM_LINUX
#include <dlfcn.h>
#endif

namespace owl::renderer::gpu::opengl {

namespace {

#ifdef OWL_PLATFORM_LINUX
// GLFW unloads the GL library at glfwTerminate, and Mesa's driver with it, before LeakSanitizer runs.
void keepGlLibrariesLoaded() {
	for (const char* library: {"libGL.so.1", "libGLX.so.0", "libOpenGL.so.0", "libEGL.so.1"})
		dlopen(library, RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE);
}
#endif

// On OpenGL 4.5, the count variant of the indirect draws comes from GL_ARB_indirect_parameters, same entry point.
void loadIndirectCountExtension() {
	if (glad_glMultiDrawElementsIndirectCount != nullptr)
		return;
	GLint count = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &count);
	for (GLint i = 0; i < count; ++i) {
		const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
		if (name == nullptr || std::string_view{name} != "GL_ARB_indirect_parameters")
			continue;

		OWL_DIAG_PUSH
		OWL_DIAG_DISABLE_CLANG17("-Wcast-function-type-strict")
		glad_glMultiDrawElementsIndirectCount = reinterpret_cast<PFNGLMULTIDRAWELEMENTSINDIRECTCOUNTPROC>(
				glfwGetProcAddress("glMultiDrawElementsIndirectCountARB"));
		OWL_DIAG_POP

		OWL_CORE_DEBUG("OpenGL: Indirect count draws through GL_ARB_indirect_parameters.")
		return;
	}
}

}// namespace

GraphContext::GraphContext(GLFWwindow* ioWindow) : mp_windowHandle(ioWindow) {
	OWL_CORE_ASSERT(ioWindow, "Windows handle is nullptr")
}

void GraphContext::init() {
	OWL_PROFILE_FUNCTION()

	glfwMakeContextCurrent(mp_windowHandle);
#ifdef OWL_PLATFORM_LINUX
	keepGlLibrariesLoaded();
#endif
#ifdef OLD_GLAD
	version = gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress));
#else
	m_version = gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress));
#endif
	OWL_CORE_ASSERT(m_version, "Failed to initialize GLAD for OpenGL")
	loadIndirectCountExtension();
	GpuProfiler::init();
	OWL_CORE_DEBUG("OpenGL: Graphics context initiated.")
	OWL_CORE_INFO("OpenGL: Device information.")
	OWL_CORE_INFO("OpenGL: Vendor: {}.", reinterpret_cast<const char*>(glGetString(GL_VENDOR)))
	OWL_CORE_INFO("OpenGL: Renderer: {}.", reinterpret_cast<const char*>(glGetString(GL_RENDERER)))
	OWL_CORE_INFO("OpenGL: Version: {}.", reinterpret_cast<const char*>(glGetString(GL_VERSION)))
	int32_t textureUnits = 0;
	glGetIntegerv(GL_MAX_TEXTURE_UNITS, &textureUnits);
	OWL_CORE_DEBUG("OpenGL: Max texture slots per shader: {}.", textureUnits)
	int32_t combinedTextureUnits = 0;
	glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &combinedTextureUnits);
	int32_t vertexSsbo = 0;
	int32_t fragmentSsbo = 0;
	int32_t combinedSsbo = 0;
	glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &vertexSsbo);
	glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &fragmentSsbo);
	glGetIntegerv(GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS, &combinedSsbo);
	OWL_CORE_DEBUG("OpenGL: Combined texture image units: {}.", combinedTextureUnits)
	OWL_CORE_DEBUG("OpenGL: Shader storage blocks: vertex={}, fragment={}, combined={}.", vertexSsbo, fragmentSsbo,
				   combinedSsbo)
}

void GraphContext::swapBuffers() {
	OWL_PROFILE_FUNCTION()

	glfwSwapBuffers(mp_windowHandle);
	GpuProfiler::collect();
}

auto GraphContext::getVersion() const -> Version {
#ifdef OLD_GLAD
	return {.major = GLVersion.major, .minor = GLVersion.minor};
#else
	return {.major = GLAD_VERSION_MAJOR(m_version), .minor = GLAD_VERSION_MINOR(m_version)};
#endif
}

}// namespace owl::renderer::gpu::opengl
