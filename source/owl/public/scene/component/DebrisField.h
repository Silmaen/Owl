/**
 * @file DebrisField.h
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "ComponentTraits.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "core/Serializer.h"
#include "core/UUID.h"
#include "math/vectors.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace owl::scene::component {

/// Most objects a debris field places in one cell.
constexpr uint32_t g_debrisMaxPerCell = 4096;
/// Most points of the density profile of a ring.
constexpr size_t g_debrisMaxProfile = 32;

/**
 * @brief
 *  Copies of a mesh laid in a volume around the eye: the blocks of a planet ring, the rocks of an asteroid field.
 *
 * The volume is cut into cells (`cellSize` metres); each cell is filled from the seed and its key, so the objects stand
 * at the same places on every run, and only the cells within `distance` of the eye are filled and drawn. The shape
 * stands in the frame of the entity (its world position in double and its rotation): a ring lies in its XZ plane
 * around its Y axis. The objects of a ring with `orbit` circle the axis at the Kepler speed of their radius.
 */
struct OWL_API DebrisField {
	/**
	 * @brief
	 *  Shape of the volume.
	 */
	enum struct Shape : uint8_t {
		Ring,///< Between `innerRadius` and `outerRadius` from the Y axis, `thickness` across the XZ plane.
		Box,///< A box of `size` centred on the entity.
		Sphere,///< A ball of `outerRadius`, hollow inside `innerRadius`.
	};

	/// Mesh asset path (written as a `gid:` reference); empty draws nothing.
	std::string mesh;
	/// Shape of the volume.
	Shape shape = Shape::Ring;
	/// Inner radius of the ring or of the hollow of the ball, in metres.
	double innerRadius = 1000.0;
	/// Outer radius of the ring or of the ball, in metres.
	double outerRadius = 2000.0;
	/// Thickness of the ring across its plane, in metres.
	float thickness = 50.f;
	/// Size of the box, in metres.
	math::vec3 size{1000.f, 1000.f, 1000.f};
	/// Density of the ring from its inner to its outer edge, multiplying `density` (evenly spaced); empty for 1.
	std::vector<float> profile;
	/// Objects per cubic metre.
	float density = 1e-5f;
	/// Side of a cell, in metres.
	float cellSize = 200.f;
	/// Distance from the eye within which the objects are placed and drawn, in metres.
	float distance = 1500.f;
	/// Smallest scale of an object.
	float minScale = 0.5f;
	/// Largest scale of an object.
	float maxScale = 4.f;
	/// Exponent of the power law of the scales (0 for uniform, higher for more small objects).
	float sizeExponent = 2.f;
	/// Seed of the placement.
	uint64_t seed = 0;
	/// Whether the objects of a ring circle its axis at the Kepler speed of their radius.
	bool orbit = true;
	/// Whether the orbit of a ring runs on `time` instead of the rails clock of the scene.
	bool ownClock = false;
	/**
	 * @brief
	 *  Time of the orbit clock with `ownClock`, in seconds: a script writes it on each tick (`entity.set_field`) and
	 *  the rows are drawn between the values of the last two ticks.
	 */
	double time = 0.0;
	/**
	 * @brief
	 *  Gravitational parameter of the body the ring circles, in m³/s²; 0 takes the one of a `GravitySource` of the
	 *  entity or of its parent.
	 */
	double gravitationalParameter = 0.0;
	/// Distance between two wakes of a ring, across them, in metres; 0 for an even ring.
	double wakeLength = 0.0;
	/// Angle of the wakes to the direction of the orbit, in degrees (positive leans outwards ahead).
	float wakeTilt = 20.f;
	/// Share of the density the wakes gather, from 0 (even) to 1 (empty between them).
	float wakeContrast = 0.f;
	/// Entity (a moon) about which a ring is lifted out of its plane; 0 for none.
	core::UUID liftEntity{0};
	/// Height of the lift at the place of the moon, in metres (negative lowers).
	float liftHeight = 0.f;
	/// Distance across the ring from the radius of the moon at which the lift falls to about a third, in metres.
	float liftWidth = 500.f;
	/// Distance along the orbit from the moon at which the lift falls to about a third, in metres.
	float liftLength = 5000.f;

	/**
	 * @brief
	 *  Copy with every field brought into its accepted range.
	 * @return The clamped field.
	 */
	[[nodiscard]] auto clamped() const -> DebrisField;

	OWL_DIAG_PUSH
	OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
	/**
	 * @brief
	 *  Field-wise comparison.
	 * @param[in] iOther The field to compare with.
	 * @return True when all fields are equal.
	 */
	auto operator==(const DebrisField& iOther) const -> bool = default;
	OWL_DIAG_POP

	/**
	 * @brief
	 *  Name of the component.
	 * @return The name.
	 */
	static auto name() -> const char* { return "Debris Field"; }

	/**
	 * @brief
	 *  Key of the component in the scene files.
	 * @return The key.
	 */
	static auto key() -> const char* { return "DebrisField"; }

	/**
	 * @brief
	 *  Entity references of the component.
	 * @return The moon of the lift.
	 */
	static constexpr auto entityRefs() -> EntityRefs<DebrisField, 1> { return {&DebrisField::liftEntity}; }

	/**
	 * @brief
	 *  Write the component.
	 * @param[in] iOut Serializer to write into.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read the component; missing keys keep their defaults.
	 * @param[in] iNode Serializer to read from.
	 */
	void deserialize(const core::Serializer& iNode);
};

/**
 * @brief
 *  The orbit clock of a field with `ownClock` as it is drawn: the values of `time` at the last two ticks, blended by
 *  the fraction of a tick, as the poses of the physics bodies and the angle of a `Spin` are.
 */
struct OWL_API DebrisClock {
	/// The time at the tick before the last one, in seconds.
	double previous = 0.0;
	/// The time at the last tick, in seconds.
	double current = 0.0;
	/// The tick the current time was read at.
	uint64_t tick = 0;
	/// Whether a time was read.
	bool started = false;

	/**
	 * @brief
	 *  Read the time of the field: at a new tick the current time becomes the previous one; within the same tick a new
	 *  time is a jump, drawn at once.
	 * @param[in] iTime The `time` of the field, in seconds.
	 * @param[in] iTick The count of ticks of the scene.
	 */
	void update(double iTime, uint64_t iTick);

	/**
	 * @brief
	 *  The time drawn at a fraction of a tick after the last one.
	 * @param[in] iAlpha The fraction, 0 at the tick before the last one and 1 at the last one.
	 * @return The time, in seconds.
	 */
	[[nodiscard]] auto at(double iAlpha) const -> double;
};

/**
 * @brief
 *  A cell of a debris field: a ring row, sector and layer, or the column, row and layer of a grid.
 */
struct OWL_API DebrisCellKey {
	/// Ring: index of the row from the inner radius; grid: column.
	int32_t a = 0;
	/// Ring: index of the sector of the row; grid: row.
	int32_t b = 0;
	/// Layer across the plane of the ring, or along Z of the grid.
	int32_t c = 0;

	/**
	 * @brief
	 *  The key as one number.
	 * @return The packed key.
	 */
	[[nodiscard]] auto packed() const -> uint64_t;

	/**
	 * @brief
	 *  Comparison operator.
	 * @param[in] iOther The other key.
	 * @return True when both keys are the same.
	 */
	auto operator==(const DebrisCellKey& iOther) const -> bool = default;
};

/**
 * @brief
 *  An object of a debris field, in the frame of the field (for a ring, where it stands at time 0).
 */
struct OWL_API DebrisObject {
	/// Position, in metres.
	math::vec3d position{0.0, 0.0, 0.0};
	/// Rotation, a unit quaternion (x, y, z, w).
	math::vec4f rotation{0.f, 0.f, 0.f, 1.f};
	/// Uniform scale.
	float scale = 1.f;
};

/**
 * @brief
 *  The cells of a field within its `distance` of a point of its frame at a time.
 * @param[in] iField The field.
 * @param[in] iEye The point, in the frame of the field, in metres.
 * @param[in] iParameter Gravitational parameter of the body a ring circles, in m³/s² (`getDebrisTurn`).
 * @param[in] iSeconds Time of the rails clock, for the orbit of a ring.
 * @param[out] oCells The cells.
 */
OWL_API void selectDebrisCells(const DebrisField& iField, const math::vec3d& iEye, double iParameter, double iSeconds,
							   std::vector<DebrisCellKey>& oCells);

/**
 * @brief
 *  The objects of one cell, from the seed and the key: the same on every run.
 * @param[in] iField The field.
 * @param[in] iCell The cell.
 * @return The objects, inside the shape.
 */
[[nodiscard]] OWL_API auto fillDebrisCell(const DebrisField& iField, const DebrisCellKey& iCell)
		-> std::vector<DebrisObject>;

/**
 * @brief
 *  Angle a cell of a ring has turned by about its axis at a time, in radians: its Kepler angular speed times the time
 *  (0 for a field that does not orbit).
 * @param[in] iField The field.
 * @param[in] iCell The cell.
 * @param[in] iParameter Gravitational parameter of the body circled, in m³/s².
 * @param[in] iSeconds Time of the rails clock.
 * @return The angle.
 */
[[nodiscard]] OWL_API auto getDebrisTurn(const DebrisField& iField, const DebrisCellKey& iCell, double iParameter,
										 double iSeconds) -> double;

/**
 * @brief
 *  The lift of a ring at a place of its plane, given where its moon stands.
 * @param[in] iField The field.
 * @param[in] iPoint The place, in the frame of the field (Y the axis of the ring).
 * @param[in] iMoon The moon, in the same frame.
 * @return The height added to the place, in metres.
 */
[[nodiscard]] OWL_API auto getDebrisLift(const DebrisField& iField, const math::vec3d& iPoint, const math::vec3d& iMoon)
		-> double;

}// namespace owl::scene::component
