/**
 * @file ClipSpace.cpp
 * @author Silmaen
 * @date 22/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Camera.h"
#include "renderer/ClipSpace.h"
#include "renderer/gpu/RenderDevice.h"

#include <cstddef>

namespace owl::renderer {

auto getClipSpace(const gpu::RenderDevice& iDevice) -> ClipSpace {
	return iDevice.getApi() == gpu::RenderAPI::Type::Vulkan ? ClipSpace::Vulkan : ClipSpace::OpenGl;
}

auto toClipSpace(const math::mat4& iProjection, const ClipSpace iClipSpace) -> math::mat4 {
	math::mat4 projection = iProjection;
	if (iClipSpace == ClipSpace::Vulkan) {
		for (size_t column = 0; column < 4; ++column) projection(1, column) = -projection(1, column);
	}
	return projection;
}

auto toDeviceClipSpace(const gpu::RenderDevice& iDevice, const math::mat4& iMatrix) -> math::mat4 {
	return toClipSpace(iMatrix, getClipSpace(iDevice));
}

auto toDeviceClipSpace(const gpu::RenderDevice& iDevice, const Camera& iCamera, const math::mat4& iMatrix)
		-> math::mat4 {
	return iCamera.isCubeFace() ? iMatrix : toDeviceClipSpace(iDevice, iMatrix);
}

auto cameraRelativeView(const math::mat4& iView) -> math::mat4 {
	math::mat4 view = iView;
	view(0, 3) = 0.f;
	view(1, 3) = 0.f;
	view(2, 3) = 0.f;
	return view;
}

}// namespace owl::renderer
