/**
 * @file MotionTable.h
 * @author Silmaen
 * @date 02/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/matrices.h"
#include "math/matrixCreation.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace owl::renderer {

/**
 * @brief
 *  The rigid motion of the drawn entities from the previous frame to this one, found by the entity id of a pixel: the
 *  temporal anti-aliasing fetches its history through it.
 *
 *  A frame records the drawn pose of each entity relative to the eye, in double: a shift of the floating origin or a
 *  body drawn at a reduced scale changes nothing to what the two frames compare. Only what moved in the world gets a
 *  motion; an entity still in the world, seen for the first time or absent from the previous frame has none. `build`
 *  packs a hash table of the ids and the motions for the GPU, in the layout `post_process/temporal_aa.slang` reads.
 */
class OWL_API MotionTable final {
public:
	/// Bits of an entity id naming its slot, the others its version (the split of the 32-bit `entt::entity`).
	static constexpr uint32_t g_slotMask = 0xFFFFF;
	/// Slots of the hash table probed for an id, in the build as in the shader.
	static constexpr uint32_t g_maxProbes = 32;
	/// Bit of a motion index marking an entity the scene shows through.
	static constexpr int32_t g_seeThroughBit = 1 << 30;
	/// Words of a motion: the three rows of its matrix.
	static constexpr size_t g_motionWords = 3;

	/**
	 * @brief
	 *  Where a body is drawn, its scale included.
	 */
	struct Pose {
		/// Image of the X axis of the body, in world axes.
		math::vec3d axisX{1.0, 0.0, 0.0};
		/// Image of the Y axis.
		math::vec3d axisY{0.0, 1.0, 0.0};
		/// Image of the Z axis.
		math::vec3d axisZ{0.0, 0.0, 1.0};
		/// Position of the body from the eye.
		math::vec3d position{0.0, 0.0, 0.0};
	};

	/**
	 * @brief
	 *  How the points of an entity moved.
	 */
	struct Motion {
		/// Matrix taking a point of the frame, relative to its eye, to the previous frame, relative to the eye of then.
		math::mat4 toPrevious = math::identity<float, 4>();
		/// Whether the scene shows through the entity: what its pixels hold may move otherwise.
		bool seeThrough = false;
	};

	/**
	 * @brief
	 *  Pose of a model matrix.
	 * @param[in] iModel The matrix a body is drawn with.
	 * @param[in] iEye Position of the eye in the space of the matrix.
	 * @return The pose.
	 */
	[[nodiscard]] static auto toPose(const math::mat4& iModel, const math::vec3d& iEye) -> Pose;

	/**
	 * @brief
	 *  Motion of a body between two poses, each relative to the eye of its frame.
	 * @param[in] iPrevious The pose in the previous frame.
	 * @param[in] iCurrent The pose in the frame.
	 * @return The matrix from the frame to the previous one, nothing for a flat or null pose.
	 */
	[[nodiscard]] static auto getMotion(const Pose& iPrevious, const Pose& iCurrent) -> std::optional<math::mat4>;

	/**
	 * @brief
	 *  Start a frame: the poses of the last one become the previous ones.
	 * @param[in] iEye Position of the eye in the world, in double (floating origin included).
	 */
	void beginFrame(const math::vec3d& iEye);

	/**
	 * @brief
	 *  Record the pose an entity is drawn with; the first record of a frame counts.
	 * @param[in] iEntity Id the entity writes, its handle; -1 is ignored.
	 * @param[in] iPose Its pose, relative to the eye of the frame.
	 * @param[in] iSeeThrough Whether the scene shows through the entity.
	 * @return True when the entity moved in the world and got a motion.
	 */
	auto record(int32_t iEntity, const Pose& iPose, bool iSeeThrough = false) -> bool;

	/**
	 * @brief
	 *  Give another id the motion of the last entity `record` found moving: the parts drawn as one body.
	 * @param[in] iEntity The id.
	 */
	void share(int32_t iEntity);

	/**
	 * @brief
	 *  Pack the motions of the frame: the slots of the hash table, two (id, motion index) pairs a word, then
	 *  `g_motionWords` words a motion.
	 * @return The words, valid until the next call; empty when nothing moved.
	 */
	auto build() -> std::span<const math::vec4i>;

	/**
	 * @brief
	 *  Shift of the hash of an id (`id * 0x9E3779B1`) down to its slot in the last built table.
	 * @return The shift, in bits.
	 */
	[[nodiscard]] auto getHashShift() const -> uint32_t { return m_hashShift; }

	/**
	 * @brief
	 *  Word of the first motion in the last built table, half its count of slots.
	 * @return The index.
	 */
	[[nodiscard]] auto getFirstMotionWord() const -> uint32_t { return m_firstMotionWord; }

	/**
	 * @brief
	 *  Look an id up in the last built table, as the shader does.
	 * @param[in] iEntity The id.
	 * @return Its motion, nothing for an entity without one.
	 */
	[[nodiscard]] auto find(int32_t iEntity) const -> std::optional<Motion>;

	/**
	 * @brief
	 *  Get the number of motions of the frame, shared ids not counted.
	 * @return The count.
	 */
	[[nodiscard]] auto getMotionCount() const -> size_t { return m_motions.size(); }

	/**
	 * @brief
	 *  Forget every pose and release their memory.
	 */
	void clear();

private:
	/// Last pose of the entity of a slot.
	struct Entry {
		/// Id of the entity, version included.
		int32_t entity = -1;
		/// Frame of the pose, 0 for none.
		uint64_t frame = 0;
		/// The pose.
		Pose pose;
	};
	/// Id of an entity with a motion.
	struct Key {
		/// The id.
		int32_t entity = -1;
		/// Index of its motion, with `g_seeThroughBit`.
		int32_t motion = -1;
	};
	/**
	 * @brief
	 *  Check whether an entity moved in the world between the previous frame and this one.
	 * @param[in] iPrevious Its pose in the previous frame.
	 * @param[in] iCurrent Its pose in the frame.
	 * @return True when it did, beyond the rounding of the positions.
	 */
	[[nodiscard]] auto hasMoved(const Pose& iPrevious, const Pose& iCurrent) const -> bool;
	/**
	 * @brief
	 *  Fill the hash table with the keys of the frame.
	 * @param[in] iSlots Number of slots, a power of two.
	 * @return False when an id found no slot within `g_maxProbes`.
	 */
	auto fillTable(uint32_t iSlots) -> bool;

	/// Poses by entity slot.
	std::vector<Entry> m_entries;
	/// Ids with a motion in the frame.
	std::vector<Key> m_keys;
	/// Motions of the frame.
	std::vector<math::mat4> m_motions;
	/// The last built table.
	std::vector<math::vec4i> m_words;
	/// Eye of the frame.
	math::vec3d m_eye{0.0, 0.0, 0.0};
	/// Eye of the previous frame.
	math::vec3d m_previousEye{0.0, 0.0, 0.0};
	/// Index of the frame, 0 before the first.
	uint64_t m_frame = 0;
	/// Shift of the hash in the last built table.
	uint32_t m_hashShift = 0;
	/// Word of the first motion in the last built table.
	uint32_t m_firstMotionWord = 0;
};

}// namespace owl::renderer
