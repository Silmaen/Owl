/**
 * @file RenderGraph.h
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "gpu/Framebuffer.h"
#include "gpu/Texture.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::renderer::gpu {
class RenderDevice;
}// namespace owl::renderer::gpu

namespace owl::renderer {

/**
 * @brief
 *  CPU time and draw calls of one render pass, summed over the runs of the graph since it was last taken.
 */
struct OWL_API PassTiming {
	/// Name of the pass, as declared.
	std::string name;
	/// CPU time of the pass in milliseconds: its target binding, its clear and its body.
	double cpuMs{0.0};
	/// Draw calls the pass issued.
	uint64_t drawCalls{0};
};

/**
 * @brief
 *  Frame graph of render passes: each pass declares the targets it reads and writes, the graph derives the order,
 *  drops the passes nothing uses, allocates the transient targets and binds the right framebuffer around each pass.
 *
 * Every target has the engine attachment layout (colour, `RedInteger` entity id, depth). A transient target is
 * linear (`Rgba16F` colour, the HDR scene colour), display (`Surface` colour) or depth (`RedFloat`, a shadow map),
 * sized as the frame unless given a size; it is cleared on its first write of a frame. The imported target is the framebuffer bound when `execute` runs (or the
 * window surface), bound again when the graph returns. A pass reading a target runs after every pass declared
 * before it that writes the target; reading a colour attachment unbinds its framebuffer first, which turns it
 * shader readable.
 */
class OWL_API RenderGraph {
public:
	/**
	 * @brief
	 *  Create the graph of a device.
	 * @param[in,out] ioDevice The device the passes record on.
	 */
	explicit RenderGraph(gpu::RenderDevice& ioDevice);

	~RenderGraph() = default;

	/**
	 * @brief
	 *  Copy constructor (deleted: the graph owns GPU targets).
	 */
	RenderGraph(const RenderGraph&) = delete;

	RenderGraph(RenderGraph&&) = default;

	/**
	 * @brief
	 *  Copy assignment (deleted).
	 * @return This graph.
	 */
	auto operator=(const RenderGraph&) -> RenderGraph& = delete;

	auto operator=(RenderGraph&&) -> RenderGraph& = default;

	/**
	 * @brief
	 *  Colour attachment of a transient target.
	 */
	enum struct TargetFormat : uint8_t {
		Linear,///< `Rgba16F` colour: linear values, beyond 1 allowed.
		Display,///< `Surface` colour: display-encoded values.
		Depth,///< `RedFloat` colour holding a depth (shadow maps), cleared to 1, the far plane.
	};

	/**
	 * @brief
	 *  Handle of a target of the graph.
	 */
	struct Resource {
		/// Index of the target, `invalid` when unset.
		uint32_t index = std::numeric_limits<uint32_t>::max();
		/// Attachment of the target a pass samples through this handle: 0 the colour, `g_depthAttachment` the depth.
		uint32_t attachment = 0;

		/**
		 * @brief
		 *  Check the handle names a target.
		 * @return True when set.
		 */
		[[nodiscard]] auto isValid() const -> bool { return index != std::numeric_limits<uint32_t>::max(); }
	};

	/**
	 * @brief
	 *  What a pass declares while it is added.
	 */
	class OWL_API PassBuilder {
	public:
		/**
		 * @brief
		 *  Declare a target the pass samples or copies from.
		 * @param[in] iResource The target.
		 */
		void read(Resource iResource);

		/**
		 * @brief
		 *  Declare the target the pass draws into (one per pass, the last call wins).
		 * @param[in] iResource The target.
		 */
		void write(Resource iResource);

	private:
		friend class RenderGraph;

		/**
		 * @brief
		 *  Builder filling a pass of a graph.
		 * @param[in,out] ioGraph The graph.
		 * @param[in] iPass Index of the pass.
		 */
		PassBuilder(RenderGraph& ioGraph, uint32_t iPass) : m_graph{ioGraph}, m_pass{iPass} {}

		/// The graph.
		RenderGraph& m_graph;
		/// Index of the pass.
		uint32_t m_pass;
	};

	/**
	 * @brief
	 *  What a pass reaches while it runs.
	 */
	class OWL_API PassContext {
	public:
		/**
		 * @brief
		 *  The framebuffer of a target in this frame.
		 * @param[in] iResource The target.
		 * @return The framebuffer, null for the window surface or an unset target.
		 */
		[[nodiscard]] auto getFramebuffer(Resource iResource) const -> gpu::Framebuffer*;

		/**
		 * @brief
		 *  The attachment of a target its handle names (the colour, or the depth of `getDepth`) as a texture to sample.
		 * @param[in] iResource The target, declared read by the pass.
		 * @return The texture, null when the target cannot be sampled.
		 */
		[[nodiscard]] auto getTexture(Resource iResource) const -> shared<gpu::Texture2D>;

		/**
		 * @brief
		 *  An attachment of a target as a texture to sample.
		 * @param[in] iResource The target, declared read by the pass.
		 * @param[in] iAttachment Index of the attachment, `g_depthAttachment` for the depth.
		 * @return The texture, null when the target cannot be sampled.
		 */
		[[nodiscard]] auto getTexture(Resource iResource, uint32_t iAttachment) const -> shared<gpu::Texture2D>;

		/**
		 * @brief
		 *  Size of the frame.
		 * @return The size, in pixels.
		 */
		[[nodiscard]] auto getSize() const -> const math::vec2ui&;

	private:
		friend class RenderGraph;

		/**
		 * @brief
		 *  Context of a graph run.
		 * @param[in] iGraph The graph.
		 */
		explicit PassContext(const RenderGraph& iGraph) : m_graph{iGraph} {}

		/// The graph.
		const RenderGraph& m_graph;
	};

	/// Setup of a pass kept in a variable: declares its reads and its write.
	using Setup = std::function<void(PassBuilder&)>;
	/// Body of a pass, run with its target bound.
	using Execute = std::function<void(const PassContext&)>;

	/**
	 * @brief
	 *  Remove the passes and the targets of the last frame; the transient framebuffers stay pooled.
	 */
	void reset();

	/**
	 * @brief
	 *  Declare the framebuffer bound when `execute` runs as a target.
	 * @param[in] iName Name of the target.
	 * @return The target.
	 */
	auto importTarget(std::string_view iName) -> Resource;

	/**
	 * @brief
	 *  Declare a framebuffer the caller keeps across frames as a target: never cleared nor pooled, readable without
	 *  a writer in the frame (state carried from the previous frame).
	 * @param[in] iName Name of the target.
	 * @param[in] iFramebuffer The framebuffer, alive while the graph runs.
	 * @return The target.
	 */
	auto importFramebuffer(std::string_view iName, gpu::Framebuffer& iFramebuffer) -> Resource;

	/**
	 * @brief
	 *  Declare a framebuffer the caller keeps across frames (`createTargetFramebuffer`) as a target that behaves like a
	 *  transient one: cleared on its first write of a frame, its writers dropped when nothing reads it, readable
	 *  without a writer in the frame (the content an earlier frame drew, a cached shadow map).
	 * @param[in] iName Name of the target.
	 * @param[in] iFormat Format of its colour attachment (the clear value).
	 * @param[in] iFramebuffer The framebuffer, alive while the graph runs.
	 * @return The target.
	 */
	auto keepTarget(std::string_view iName, TargetFormat iFormat, gpu::Framebuffer& iFramebuffer) -> Resource;

	/**
	 * @brief
	 *  Create a framebuffer with the attachments of a transient target, for `keepTarget`.
	 * @param[in,out] ioDevice The device.
	 * @param[in] iFormat Format of its colour attachment.
	 * @param[in] iSize Its size.
	 * @return The framebuffer, null when it cannot be created.
	 */
	[[nodiscard]] static auto createTargetFramebuffer(gpu::RenderDevice& ioDevice, TargetFormat iFormat,
													  const math::vec2ui& iSize) -> shared<gpu::Framebuffer>;

	/**
	 * @brief
	 *  Declare a transient target, allocated when a kept pass uses it.
	 * @param[in] iName Name of the target.
	 * @param[in] iFormat Format of its colour attachment.
	 * @param[in] iSize Size of the target; zero takes the size of the frame.
	 * @return The target.
	 */
	auto createTarget(std::string_view iName, TargetFormat iFormat, const math::vec2ui& iSize = {0, 0}) -> Resource;

	/// Index of the attachment of the entity ids in every target of the graph.
	static constexpr uint32_t g_entityAttachment = 1;
	/// Index of the depth attachment in every target of the graph (colour, entity ids, depth).
	static constexpr uint32_t g_depthAttachment = 2;

	/**
	 * @brief
	 *  The depth attachment of a target, as a handle a pass reads and samples: reading it orders the pass after the
	 *  writes of the target, its texture is the depth the draws into the target tested and wrote.
	 * @param[in] iTarget The target.
	 * @return The handle of its depth, invalid for an invalid target.
	 */
	[[nodiscard]] static auto getDepth(const Resource iTarget) -> Resource {
		return {.index = iTarget.index, .attachment = g_depthAttachment};
	}

	/**
	 * @brief
	 *  The entity ids of a target, as a handle a pass reads and samples: a 32-bit signed integer texture, for the
	 *  integer samplers of a block (`gpu::BindingType::CombinedImageSamplerInteger`).
	 * @param[in] iTarget The target.
	 * @return The handle of its ids, invalid for an invalid target.
	 */
	[[nodiscard]] static auto getEntityIds(const Resource iTarget) -> Resource {
		return {.index = iTarget.index, .attachment = g_entityAttachment};
	}

	/**
	 * @brief
	 *  Add a pass; `iSetup` runs right away (it is not stored).
	 * @tparam SetupFn Callable taking a `PassBuilder&`.
	 * @param[in] iName Name of the pass (profiling, inspection).
	 * @param[in] iSetup Declares the reads and the write.
	 * @param[in] iExecute Draws, with the written target bound.
	 */
	template<typename SetupFn>
	void addPass(const std::string_view iName, SetupFn&& iSetup, Execute iExecute) {
		PassBuilder builder{*this, beginPass(iName, std::move(iExecute))};
		std::forward<SetupFn>(iSetup)(builder);
	}

	/**
	 * @brief
	 *  Order the passes and drop those whose target nothing uses.
	 * @return False when a pass reads a target no earlier pass writes, or writes none.
	 */
	auto compile() -> bool;

	/**
	 * @brief
	 *  Run the compiled passes.
	 * @param[in] iSize Size of the frame, the size of the transient targets.
	 */
	void execute(const math::vec2ui& iSize);

	/**
	 * @brief
	 *  Names of the passes `compile` kept, in their order.
	 * @return The names.
	 */
	[[nodiscard]] auto getCompiledPasses() const -> std::vector<std::string>;

	/**
	 * @brief
	 *  Time each pass of the runs that follow, until `takePassTimings` takes them.
	 * @param[in] iEnabled True to time the passes; false stops it and drops the timings not taken.
	 */
	void setTimingEnabled(bool iEnabled);

	/**
	 * @brief
	 *  Take the timings of the passes run since the last call, one entry per pass name, in run order.
	 * @return The timings; empty while the timing is off.
	 */
	[[nodiscard]] auto takePassTimings() -> std::vector<PassTiming>;

	/**
	 * @brief
	 *  Number of transient framebuffers held by the pool.
	 * @return The count.
	 */
	[[nodiscard]] auto getPooledTargetCount() const -> size_t { return m_pool.size(); }

	/**
	 * @brief
	 *  Release the pooled framebuffers (before the device goes away).
	 */
	void releasePool() { m_pool.clear(); }

private:
	/// A target of the frame.
	struct Target {
		/// Name of the target.
		std::string name;
		/// Whether it is the framebuffer bound when `execute` runs, or `external`.
		bool imported = false;
		/// Framebuffer kept by the caller across frames (`importFramebuffer`, `keepTarget`), null otherwise.
		gpu::Framebuffer* external = nullptr;
		/// Format of a transient target.
		TargetFormat format = TargetFormat::Linear;
		/// Size of a transient target, zero for the frame size.
		math::vec2ui size{0, 0};
		/// Framebuffer of the frame (null for the window surface).
		gpu::Framebuffer* framebuffer = nullptr;
		/// Whether the target was written in this frame.
		bool written = false;
		/// Last kept pass using the target.
		uint32_t lastUse = 0;
	};

	/// A pass of the frame.
	struct Pass {
		/// Name of the pass.
		std::string name;
		/// Targets read.
		std::vector<uint32_t> reads;
		/// Target written.
		Resource write;
		/// Body.
		Execute execute;
	};

	/// A transient framebuffer kept from frame to frame.
	struct PooledTarget {
		/// The framebuffer.
		shared<gpu::Framebuffer> framebuffer;
		/// Its format.
		TargetFormat format = TargetFormat::Linear;
		/// Whether a target of the running frame holds it.
		bool used = false;
		/// Runs of `execute` since it was last used.
		uint32_t idleRuns = 0;
	};

	/**
	 * @brief
	 *  Open the next pass slot (the slots of the last frame are reused, with their capacity).
	 * @param[in] iName Name of the pass.
	 * @param[in] iExecute Body of the pass.
	 * @return Index of the pass.
	 */
	auto beginPass(std::string_view iName, Execute iExecute) -> uint32_t;

	/**
	 * @brief
	 *  Declare a target in the next free slot (the slots of the last frame are reused, with their capacity).
	 * @param[in] iName Name of the target.
	 * @param[in] iImported Whether it is the bound framebuffer.
	 * @param[in] iFormat Format of a transient target.
	 * @param[in] iSize Size of a transient target, zero for the frame size.
	 * @return The target.
	 */
	auto addTarget(std::string_view iName, bool iImported, TargetFormat iFormat, const math::vec2ui& iSize) -> Resource;

	/**
	 * @brief
	 *  Take a pooled framebuffer of a format and size, or create one.
	 * @param[in] iFormat The format.
	 * @param[in] iSize The size.
	 * @return The framebuffer.
	 */
	auto acquire(TargetFormat iFormat, const math::vec2ui& iSize) -> gpu::Framebuffer*;

	/**
	 * @brief
	 *  Hand a framebuffer back to the pool for the next targets of the frame.
	 * @param[in] iFramebuffer The framebuffer.
	 */
	void release(const gpu::Framebuffer* iFramebuffer);

	/**
	 * @brief
	 *  Check that every pass writes a valid target and reads only targets written before.
	 * @return False when a pass is invalid.
	 */
	[[nodiscard]] auto validatePasses() -> bool;

	/**
	 * @brief
	 *  Keep the passes that write a target a kept pass or the frame needs.
	 */
	void markKeptPasses();

	/**
	 * @brief
	 *  Build the pass dependency edges of the kept passes.
	 */
	void buildDependencies();

	/**
	 * @brief
	 *  Order the kept passes (Kahn's sort, smallest declaration index first) and fill the run order.
	 */
	void sortPasses();

	/**
	 * @brief
	 *  Run one pass: bind its target, execute it and release the targets no longer used.
	 * @param[in] iPosition Position of the pass in the run order.
	 * @param[in] iSize Size of the frame.
	 * @param[in] iContext The pass context.
	 * @param[in,out] ioBound The framebuffer currently bound.
	 */
	void runPass(uint32_t iPosition, const math::vec2ui& iSize, const PassContext& iContext,
				 gpu::Framebuffer*& ioBound);

	/**
	 * @brief
	 *  Add one run of a pass to the timings, merged with the runs of the same name.
	 * @param[in] iName Name of the pass.
	 * @param[in] iMs CPU time of the run in milliseconds.
	 * @param[in] iDraws Draw calls of the run.
	 */
	void addPassTiming(std::string_view iName, double iMs, uint64_t iDraws);

	/// Targets, the first `m_targetCount` belong to the frame.
	std::vector<Target> m_targets;
	/// Number of targets of the frame.
	uint32_t m_targetCount = 0;
	/// Passes in declaration order, the first `m_passCount` belong to the frame.
	std::vector<Pass> m_passes;
	/// Number of passes of the frame.
	uint32_t m_passCount = 0;
	/// Indices of the kept passes, in run order.
	std::vector<uint32_t> m_order;
	/// Transient framebuffers.
	std::vector<PooledTarget> m_pool;
	/// Size of the running frame.
	math::vec2ui m_size{0, 0};

	/// Work arrays of `compile`, kept between frames for their capacity.
	struct CompileScratch {
		/// Per target: written by an earlier pass.
		std::vector<uint8_t> written;
		/// Per target: needed by a kept pass or the frame.
		std::vector<uint8_t> needed;
		/// Per pass: kept.
		std::vector<uint8_t> kept;
		/// Per pass: passes that must run after it.
		std::vector<std::vector<uint32_t>> successors;
		/// Per pass: passes still to run before it.
		std::vector<uint32_t> predecessorCount;
		/// Per target: last pass writing it.
		std::vector<int64_t> lastWriter;
		/// Per target: passes reading it since its last write.
		std::vector<std::vector<uint32_t>> readersSinceWrite;
		/// Passes ready to run.
		std::vector<uint32_t> ready;
	};
	/// Work arrays of `compile`.
	CompileScratch m_scratch;
	/// The device the passes record on.
	gpu::RenderDevice* mp_device = nullptr;
	/// Whether `runPass` times the passes.
	bool m_timingEnabled = false;
	/// Timings of the passes since the last `takePassTimings`, merged by name.
	std::vector<PassTiming> m_timings;
};

}// namespace owl::renderer
