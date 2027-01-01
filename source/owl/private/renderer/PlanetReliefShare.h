/**
 * @file PlanetReliefShare.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <tuple>

namespace owl::renderer {

class PlanetSurface;

namespace gpu {
class RenderDevice;
class Texture2D;
}// namespace gpu

/**
 * @brief
 *  The relief maps the planet terrains share: one by device, surface object and side.
 *
 * It keeps neither a map, a surface nor a bake alive: each belongs to the terrains. Used from the render thread only.
 */
class OWL_API PlanetReliefShare final {
public:
	/**
	 * @brief
	 *  A relief map.
	 */
	struct Key {
		/// Device the map is on.
		const gpu::RenderDevice* device = nullptr;
		/// Surface the map is baked from.
		shared<const PlanetSurface> surface;
		/// Texels along a face.
		uint32_t side = 0;
	};

	/**
	 * @brief
	 *  The registry of the terrains.
	 * @return The registry.
	 */
	[[nodiscard]] static auto get() -> PlanetReliefShare&;

	/**
	 * @brief
	 *  Find a map a terrain holds.
	 * @param[in] iKey The map.
	 * @return The map, or nullptr when no terrain holds it.
	 */
	[[nodiscard]] auto find(const Key& iKey) const -> shared<gpu::Texture2D>;

	/**
	 * @brief
	 *  Tell whether a terrain bakes a map.
	 * @param[in] iKey The map.
	 * @return True while the token of its bake lives.
	 */
	[[nodiscard]] auto isBaking(const Key& iKey) const -> bool;

	/**
	 * @brief
	 *  Declare the bake of a map.
	 * @param[in] iKey The map.
	 * @return The token the terrain holds until its map is published; the bake is given up when the token dies.
	 */
	[[nodiscard]] auto startBake(const Key& iKey) -> shared<void>;

	/**
	 * @brief
	 *  Share a map.
	 * @param[in] iKey The map.
	 * @param[in] iTexture Its texture.
	 */
	void publish(const Key& iKey, const shared<gpu::Texture2D>& iTexture);

	/**
	 * @brief
	 *  Number of entries kept, the dead ones not yet dropped included.
	 * @return The number of entries.
	 */
	[[nodiscard]] auto getEntryCount() const -> size_t { return m_entries.size(); }

private:
	/**
	 * @brief
	 *  What is known of a map.
	 */
	struct Entry {
		/// Surface of the key: a new surface may take the address of a dead one.
		weak<const PlanetSurface> surface;
		/// The map.
		weak<gpu::Texture2D> texture;
		/// Token of its bake.
		weak<void> bake;
	};

	/// Device, address of the surface and side.
	using Index = std::tuple<const gpu::RenderDevice*, const PlanetSurface*, uint32_t>;

	/**
	 * @brief
	 *  The entry of a map.
	 * @param[in] iKey The map.
	 * @return The entry, or nullptr when there is none for this very surface.
	 */
	[[nodiscard]] auto findEntry(const Key& iKey) const -> const Entry*;

	/**
	 * @brief
	 *  The entry of a map, made when missing, after the dead entries are dropped.
	 * @param[in] iKey The map.
	 * @return The entry.
	 */
	auto makeEntry(const Key& iKey) -> Entry&;

	/// The entries.
	std::map<Index, Entry> m_entries;
};

}// namespace owl::renderer
