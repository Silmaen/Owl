/**
 * @file imgui.h
 * @author Silmaen
 * @date 12/12/2022
 * Copyright (c) 2022 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#if defined(OWL_PLATFORM_ANDROID)
#include <backends/imgui_impl_android.h>
#include <backends/imgui_impl_vulkan.h>
#elif defined(OWL_PLATFORM_WEB)
#include <backends/imgui_impl_glfw.h>
#define IMGUI_IMPL_WEBGPU_BACKEND_DAWN
#include <backends/imgui_impl_wgpu.h>
#else
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl2.h>
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_vulkan.h>
#endif
#include <imgui.h>
