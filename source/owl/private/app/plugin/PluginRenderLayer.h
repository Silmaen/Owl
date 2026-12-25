/**
 * @file PluginRenderLayer.h
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "app/plugin/PluginApi.h"
#include "core/Core.h"
#include "renderer/RenderLayer.h"

#include <cstdint>
#include <string>
#include <vector>

/**
 * @brief
 *  The draw context a render layer of a plugin receives: the renderer of the frame and the name of the layer.
 */
struct OwlDrawContext {
	/// The renderer the layer draws with.
	owl::renderer::Renderer* renderer = nullptr;
	/// Name of the layer.
	const std::string* layerName = nullptr;
};

namespace owl::app::plugin {

class PluginRenderLayer;

/**
 * @brief
 *  A render layer family a plugin registered: its callbacks and the layers of it alive in the render stacks.
 */
struct PluginLayerFamily {
	/// Type key of the family.
	std::string type;
	/// The callbacks of the plugin; `type` points at the member above.
	OwlRenderLayerDesc desc{};
	/// False once the plugin unloads: the layers then draw nothing.
	bool alive = true;
	/// The layers of the family alive in the render stacks.
	std::vector<PluginRenderLayer*> layers;

	/**
	 * @brief
	 *  Destroy the state of every layer of the family and stop calling the plugin (before it unloads).
	 */
	void release();
};

/**
 * @brief
 *  A render layer of a plugin in a render stack: a world-space `Renderer2D` pass whose content the plugin draws.
 */
class PluginRenderLayer final : public renderer::RenderLayer {
public:
	PluginRenderLayer(const PluginRenderLayer&) = delete;

	PluginRenderLayer(PluginRenderLayer&&) = delete;

	auto operator=(const PluginRenderLayer&) -> PluginRenderLayer& = delete;

	auto operator=(PluginRenderLayer&&) -> PluginRenderLayer& = delete;

	/**
	 * @brief
	 *  Create a layer of a family; the plugin creates its state.
	 * @param[in] iFamily The family.
	 * @param[in] iName Name of the layer in the stack.
	 */
	PluginRenderLayer(const shared<PluginLayerFamily>& iFamily, std::string iName);

	~PluginRenderLayer() override;

	/**
	 * @brief
	 *  Name of the layer in the stack.
	 * @return The name.
	 */
	[[nodiscard]] auto getName() const -> const std::string& override { return m_name; }

	/**
	 * @brief
	 *  Type key of the family.
	 * @return The type key.
	 */
	[[nodiscard]] auto getTypeKey() const -> const char* override { return mp_family->type.c_str(); }

	/**
	 * @brief
	 *  Bind the camera of the frame to `Renderer2D`.
	 * @param[in,out] ioRenderer The renderer.
	 * @param[in] iCamera The camera.
	 */
	void onBeginFrame(renderer::Renderer& ioRenderer, const renderer::Camera& iCamera) override;

	/**
	 * @brief
	 *  Let the plugin draw.
	 * @param[in,out] ioRenderer The renderer.
	 * @param[in,out] ioScene The scene drawn.
	 */
	void onRender(renderer::Renderer& ioRenderer, scene::Scene& ioScene) override;

	/**
	 * @brief
	 *  Flush `Renderer2D`.
	 * @param[in,out] ioRenderer The renderer.
	 */
	void onEndFrame(renderer::Renderer& ioRenderer) override;

	/**
	 * @brief
	 *  Give the configuration to the plugin.
	 * @param[in] iConfig YAML text of the configuration map.
	 */
	void applyConfig(const std::string& iConfig) override;

	/**
	 * @brief
	 *  Destroy the state of the plugin (it unloads): the layer then draws nothing.
	 */
	void release();

	/**
	 * @brief
	 *  Number of `onRender` calls that reached the plugin.
	 * @return The count.
	 */
	[[nodiscard]] auto getRenderCount() const -> uint64_t { return m_renderCount; }

private:
	/// The family.
	shared<PluginLayerFamily> mp_family;
	/// Name of the layer in the stack.
	std::string m_name;
	/// State the plugin created for the layer.
	void* mp_instance = nullptr;
	/// Number of `onRender` calls that reached the plugin.
	uint64_t m_renderCount = 0;
};

}// namespace owl::app::plugin
