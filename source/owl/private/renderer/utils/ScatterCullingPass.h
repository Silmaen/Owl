/**
 * @file ScatterCullingPass.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/Frustum.h"
#include "math/vectors.h"
#include "renderer/PlanetScatter.h"
#include "renderer/Renderer3D.h"
#include "renderer/gpu/ComputeShader.h"
#include "renderer/gpu/StorageBuffer.h"
#include "renderer/utils/MeshCullingPass.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace owl::renderer {
class Material;
class MeshResource;
}// namespace owl::renderer

namespace owl::renderer::gpu {
class RenderDevice;
}// namespace owl::renderer::gpu

namespace owl::renderer::utils {

class ImpostorAtlas;

/**
 * @brief
 *  What the scattered objects of a rule share in a pass.
 */
struct OWL_API ScatterView {
	/// World axes of the planet, in single precision.
	math::vec3 axisX{1.f, 0.f, 0.f};
	/// Second axis.
	math::vec3 axisY{0.f, 1.f, 0.f};
	/// Third axis.
	math::vec3 axisZ{0.f, 0.f, 1.f};
	/// Last row of the view-projection of the levels of detail, giving the depth of a point.
	math::vec4 depthRow{0.f, 0.f, 0.f, 1.f};
	/// Screen size of a unit sphere at depth 1, the quality bias included.
	float sizeScale = 0.f;
	/// Distance the objects are drawn up to in this pass, in metres.
	float reach = 0.f;
	/// Distance of the rule, over the last tenth of which the objects shrink, in metres.
	float fadeReach = 0.f;
	/// Smallest scale of an object.
	float minScale = 1.f;
	/// Largest scale of an object.
	float maxScale = 1.f;
	/// The mesh of the rule, giving the levels of detail.
	const MeshResource* mesh = nullptr;
	/// The captured atlas of the mesh, null to draw no card.
	const ImpostorAtlas* impostor = nullptr;
	/// Distance past which an object is a card of `impostor`, in metres, 0 for never.
	float impostorDistance = 0.f;

	/**
	 * @brief
	 *  Distance past which the objects are cards.
	 * @return The distance, the largest number without cards.
	 */
	[[nodiscard]] auto getCardDistance() const -> float;

	/**
	 * @brief
	 *  Size of an object at a distance of the eye: whole, then shrinking to nothing over the last tenth of its reach.
	 * @param[in] iDistance The distance, in metres.
	 * @return The factor of its scale, from 0 to 1.
	 */
	[[nodiscard]] auto getFade(float iDistance) const -> float;
};

/**
 * @brief
 *  Levels of detail the objects of a cell may take, both included, and whether some are meshes or cards.
 */
struct ScatterLevels {
	/// The finest.
	size_t first = 0;
	/// The coarsest, equal to `first` when the whole cell shares one level.
	size_t last = 0;
	/// Whether some objects may be drawn with the mesh.
	bool meshes = true;
	/// Whether some objects may be drawn as cards of the impostor atlas.
	bool cards = false;
};

/**
 * @brief
 *  Find the levels of detail the objects of a cell may take, from the ball around them: one for a cell far enough.
 * @param[in] iView What the objects share.
 * @param[in] iCell The cell.
 * @param[in] iCentre Its centre, from the view origin, on the world axes.
 * @param[in] iEye The eye from its centre, in the planet frame.
 * @return The levels, 0 alone for a mesh without levels of detail.
 */
[[nodiscard]] OWL_API auto getScatterLevels(const ScatterView& iView, const PlanetScatterCell& iCell,
											const math::vec3& iCentre, const math::vec3& iEye) -> ScatterLevels;

/**
 * @brief
 *  Compute pass choosing and placing the scattered objects of the planets.
 *
 * The objects of a cell are uploaded once, in the frame of their planet, in one buffer shared by every cell. A pass
 * then sends the pose of the planets and, per page of 64 objects, the place of their cell from the view origin (made in
 * double precision by the caller): `scatter_culling.slang` tests the reach, the frustum and the occlusion pyramid of
 * the `MeshCullingPass`, picks the level of detail, writes the matrices and fills one indirect command per submesh and
 * level, plus one for the cards of the objects past the impostor distance. `mesh3d` draws them as any instance.
 *
 * Without GPU compute the records are still built and written (Null backend) but nothing is chosen: `isGpu` tells the
 * scene to compute the matrices on the CPU (`scene::render::ScatterModels`).
 */
class ScatterCullingPass final {
public:
	/// Most levels of detail of a mesh, the full one included.
	static constexpr size_t g_maxLevels = 8;
	/// Objects of a page, one workgroup.
	static constexpr uint32_t g_pageObjects = 64;
	/// Workgroups of a row of the dispatch.
	static constexpr uint32_t g_dispatchRow = 1024;

	/**
	 * @brief
	 *  A level of detail of a rule (std430, 16 bytes).
	 */
	struct Level {
		/// Screen size under which it is drawn.
		float screenSize = 1.f;
		/// First entry of its objects in the visible list.
		uint32_t visibleBase = 0;
		/// First command.
		uint32_t firstCommand = 0;
		/// Commands, one per drawn submesh.
		uint32_t commandCount = 0;
	};

	/**
	 * @brief
	 *  A rule of a planet (std430, 256 bytes).
	 */
	struct Rule {
		/// xyz: world X axis of the planet; w: reach of the pass.
		math::vec4 axisX;
		/// xyz: world Y axis of the planet; w: reach of the rule.
		math::vec4 axisY;
		/// xyz: world Z axis of the planet; w: radius of the mesh.
		math::vec4 axisZ;
		/// Depth of a point in the view of the levels of detail.
		math::vec4 depthRow;
		/// xyz: min corner of the mesh; w: screen size of a unit sphere at depth 1.
		math::vec4 boxMin;
		/// xyz: max corner of the mesh; w: distance past which an object is a card.
		math::vec4 boxMax;
		/// The levels of detail.
		std::array<Level, g_maxLevels> levels{};
		/// The cards of the impostor atlas: one command, no screen size.
		Level card{};
		/// Entity id written for picking.
		int32_t entityId = -1;
		/// Padding.
		std::array<uint32_t, 3> pad{};
	};

	/**
	 * @brief
	 *  Some objects of a cell, handled by one workgroup (std430, 64 bytes).
	 */
	struct Page {
		/// xyz: centre of the cell, from the view origin, on the world axes; w unused.
		math::vec4 centre;
		/// xyz: the eye from that centre, in the planet frame; w unused.
		math::vec4 eye;
		/// First object, in the cell until `cull` makes it the one in the buffer.
		uint32_t first = 0;
		/// Objects, `g_pageObjects` at most.
		uint32_t count = 0;
		/// Rule of the objects.
		uint32_t rule = 0;
		/// First instance written.
		uint32_t slot = 0;
		/// Finest level of detail they may take.
		uint32_t firstLevel = 0;
		/// Coarsest level of detail they may take.
		uint32_t lastLevel = 0;
		/// Padding.
		std::array<uint32_t, 2> pad{};
	};

	/**
	 * @brief
	 *  A cell to draw.
	 */
	struct Cell {
		/// The placed objects.
		shared<const PlanetScatterCell> placed;
		/// Centre of the cell, from the view origin, on the world axes.
		math::vec3 centre;
		/// The eye from that centre, in the planet frame.
		math::vec3 eye;
	};

	/**
	 * @brief
	 *  What a command draws.
	 */
	struct Draw {
		/// The submesh at its level of detail.
		Renderer3D::MeshHandle mesh;
		/// Its material.
		const Material* material = nullptr;
		/// First entry of its objects in the visible list.
		uint32_t visibleBase = 0;
	};

	ScatterCullingPass() = default;
	/**
	 * @brief
	 *  Not copyable.
	 */
	ScatterCullingPass(const ScatterCullingPass&) = delete;
	/**
	 * @brief
	 *  Not movable.
	 */
	ScatterCullingPass(ScatterCullingPass&&) = delete;
	/**
	 * @brief
	 *  Not copyable.
	 * @return This pass.
	 */
	auto operator=(const ScatterCullingPass&) -> ScatterCullingPass& = delete;
	/**
	 * @brief
	 *  Not movable.
	 * @return This pass.
	 */
	auto operator=(ScatterCullingPass&&) -> ScatterCullingPass& = delete;
	~ScatterCullingPass() = default;

	/**
	 * @brief
	 *  Create the compute shader (with a GPU backend).
	 * @param[in,out] ioDevice The device the pass runs on (kept until `shutdown`).
	 * @param[in] iCulling The initialised culling pass whose occlusion pyramid is read, alive until `shutdown`.
	 */
	OWL_API void init(gpu::RenderDevice& ioDevice, const MeshCullingPass& iCulling);

	/**
	 * @brief
	 *  Release the shader, the buffers and the queue.
	 */
	OWL_API void shutdown();

	/**
	 * @brief
	 *  Check whether the objects can be chosen on the GPU.
	 * @return True with a compute shader.
	 */
	[[nodiscard]] auto isGpu() const -> bool { return m_shader != nullptr; }

	/**
	 * @brief
	 *  Check whether the pass can draw a mesh: opaque (blended copies are sorted one by one), `g_maxLevels` at most.
	 * @param[in] iMesh The mesh.
	 * @return True when `queue` takes it.
	 */
	[[nodiscard]] OWL_API static auto canDraw(const MeshResource& iMesh) -> bool;

	/**
	 * @brief
	 *  Forget the queued rules, at the start of a pass, keeping the uploaded objects and the memory.
	 */
	OWL_API void clear();

	/**
	 * @brief
	 *  Queue the objects of a rule.
	 * @param[in] iView What the objects share.
	 * @param[in,out] ioMesh The mesh of the rule (`canDraw`), its materials alive until the draws.
	 * @param[in] iEntityId Entity id written for picking.
	 * @param[in] iCells The cells in view.
	 */
	OWL_API void queue(const ScatterView& iView, MeshResource& ioMesh, int32_t iEntityId, std::span<const Cell> iCells);

	/**
	 * @brief
	 *  Upload the objects that are not yet, then choose and place the queued ones.
	 * @param[in] iFrustum The frustum of the pass.
	 * @param[in] iOcclusion True to test them against the occlusion pyramid too.
	 * @return True when the draws (`getDraws`) can be issued.
	 */
	OWL_API auto cull(const math::Frustum& iFrustum, bool iOcclusion) -> bool;

	/**
	 * @brief
	 *  Get what the commands draw.
	 * @return One draw per command.
	 */
	[[nodiscard]] auto getDraws() const -> std::span<const Draw> { return m_draws; }

	/**
	 * @brief
	 *  Get the queued pages.
	 * @return The pages.
	 */
	[[nodiscard]] auto getPages() const -> std::span<const Page> { return m_pages; }

	/**
	 * @brief
	 *  Get the queued rules.
	 * @return The rules.
	 */
	[[nodiscard]] auto getRules() const -> std::span<const Rule> { return m_rules; }

	/**
	 * @brief
	 *  Get the number of queued objects, those out of reach or view included.
	 * @return The count.
	 */
	[[nodiscard]] auto getObjectCount() const -> uint32_t { return m_objectCount; }

	/**
	 * @brief
	 *  Get the number of objects sent to the GPU since `init`.
	 * @return The count: it stays still while the same cells are drawn.
	 */
	[[nodiscard]] auto getUploadedCount() const -> uint64_t { return m_uploadedCount; }

	/**
	 * @brief
	 *  Get the indirect commands of the last `cull`.
	 * @return The command buffer.
	 */
	[[nodiscard]] auto getCommandBuffer() const -> const shared<gpu::StorageBuffer>& { return m_commandBuffer.buffer; }

	/**
	 * @brief
	 *  Get the instances of the last `cull`.
	 * @return The `MeshInstance` buffer.
	 */
	[[nodiscard]] auto getInstanceBuffer() const -> const shared<gpu::StorageBuffer>& {
		return m_instanceBuffer.buffer;
	}

	/**
	 * @brief
	 *  Get the visible list of the last `cull`.
	 * @return The visible buffer.
	 */
	[[nodiscard]] auto getVisibleBuffer() const -> const shared<gpu::StorageBuffer>& { return m_visibleBuffer.buffer; }

private:
	/// A buffer grown on demand.
	struct GrownBuffer {
		/// The buffer.
		shared<gpu::StorageBuffer> buffer;
		/// Elements it holds.
		size_t capacity = 0;
	};
	/// Where the objects of a cell are in the object buffer.
	struct Range {
		/// The cell, expired when its address may hold another one.
		weak<const PlanetScatterCell> cell;
		/// First object.
		uint32_t first = 0;
		/// Objects.
		uint32_t count = 0;
		/// Pass that last drew it.
		uint64_t lastUsed = 0;
	};
	/// A queued cell and its first page.
	struct QueuedCell {
		/// The placed objects.
		shared<const PlanetScatterCell> placed;
		/// Its first page; the next cell starts where its pages end.
		size_t firstPage = 0;
	};

	/**
	 * @brief
	 *  Find the objects of a cell in the buffer.
	 * @param[in] iCell The cell.
	 * @return Their range, null when they are not uploaded.
	 */
	[[nodiscard]] auto findRange(const PlanetScatterCell& iCell) -> Range*;

	/**
	 * @brief
	 *  Give a cell its range and add its objects to the ones to upload.
	 * @param[in] iCell The cell.
	 */
	void append(const shared<const PlanetScatterCell>& iCell);

	/**
	 * @brief
	 *  Start a new object buffer with room for some more objects, keeping the cells drawn lately.
	 * @param[in] iMissing Objects to make room for.
	 * @return False when the buffer could not be created.
	 */
	auto rebuild(uint32_t iMissing) -> bool;

	/**
	 * @brief
	 *  Upload the queued cells that are not yet and point the pages at their objects.
	 * @return False when the object buffer could not be created.
	 */
	auto upload() -> bool;

	/**
	 * @brief
	 *  Grow a buffer.
	 * @param[in,out] ioBuffer The buffer.
	 * @param[in] iCount Elements needed.
	 * @param[in] iElementSize Size of an element, in bytes.
	 * @param[in] iBinding Its binding.
	 * @param[in] iPersistent True for a buffer only the GPU writes.
	 * @return False when it could not be created.
	 */
	auto reserve(GrownBuffer& ioBuffer, size_t iCount, size_t iElementSize, uint32_t iBinding, bool iPersistent) const
			-> bool;

	/// The device the pass runs on.
	gpu::RenderDevice* mp_device = nullptr;
	/// The culling pass holding the occlusion pyramid.
	const MeshCullingPass* mp_culling = nullptr;
	/// Compute shader, null without GPU compute.
	shared<gpu::ComputeShader> m_shader;
	/// Objects of the cells, written once.
	shared<gpu::StorageBuffer> m_objects;
	/// Objects the buffer holds.
	uint32_t m_objectCapacity = 0;
	/// Objects written in the buffer, the forgotten ones included.
	uint32_t m_objectEnd = 0;
	/// Objects waiting for their upload, at the end of the written ones.
	std::vector<PlanetScatterInstance> m_staging;
	/// Ranges of the uploaded cells.
	std::unordered_map<const PlanetScatterCell*, Range> m_ranges;
	/// Passes so far.
	uint64_t m_clock = 0;
	/// Objects sent to the GPU so far.
	uint64_t m_uploadedCount = 0;
	/// Pages (input).
	GrownBuffer m_pageBuffer;
	/// Rules (input).
	GrownBuffer m_ruleBuffer;
	/// Frustum, page count and pyramid (input).
	GrownBuffer m_paramBuffer;
	/// Indirect commands (output: instance counts).
	GrownBuffer m_commandBuffer;
	/// Visible instance indices (output).
	GrownBuffer m_visibleBuffer;
	/// Instances (output).
	GrownBuffer m_instanceBuffer;
	/// Cells of the pass.
	std::vector<QueuedCell> m_cells;
	/// Pages of the pass.
	std::vector<Page> m_pages;
	/// Rules of the pass.
	std::vector<Rule> m_rules;
	/// Commands of the pass, instance counts at 0.
	std::vector<MeshCullingPass::DrawCommand> m_commandHost;
	/// What the commands draw.
	std::vector<Draw> m_draws;
	/// Objects of the pass.
	uint32_t m_objectCount = 0;
	/// Entries of the visible list.
	uint32_t m_visibleCount = 0;
};

}// namespace owl::renderer::utils
