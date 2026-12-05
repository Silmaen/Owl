/**
 * @file VertexNormal.h
 * @author Silmaen
 * @date 19/10/2025
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "data/extradata/ExtraDataBase.h"
#include "data/meshrange/MeshComponentExtraData.h"
#include "math/vectors.h"

#include <string>

/**
 * @brief
 *  Namespace for geometry extra data.
 */
namespace owl::data::geometry::extradata {
/**
 * @brief
 *  Extra data storing the normal of a single vertex.
 */
class OWL_API VertexNormal : public data::extradata::MeshExtraData<VertexNormal, math::vec3> {
public:
	/**
	 * @brief
	 *  Default constructor.
	 */
	VertexNormal();

	VertexNormal(const VertexNormal& iDataToCopy) = default;

	VertexNormal(VertexNormal&&) noexcept = default;

	~VertexNormal() override;

	auto operator=(const VertexNormal& iDataToCopy) -> VertexNormal& = default;

	auto operator=(VertexNormal&&) noexcept -> VertexNormal& = default;

	/**
	 * @brief
	 *  Get the normal of the vertex.
	 * @return The normal of the vertex.
	 */
	[[nodiscard]] auto getNormal() const -> const Type&;

	/**
	 * @brief
	 *  Set the normal of the vertex.
	 * @param[in] iNormal The normal to set.
	 */
	void setNormal(const Type& iNormal);

	/**
	 * @brief
	 *  Return the string identifier of the extra data.
	 * @note This key should be unique.
	 * @return Key of the extra data.
	 */
	static auto getStaticType() -> std::string;

	/**
	 * @brief
	 *  Get the underlying value.
	 * @return The stored value.
	 */
	[[nodiscard]] auto getValue() const -> const Type& override { return m_normal; }

private:
	/// Normal for the vertex.
	Type m_normal;
};

}// namespace owl::data::geometry::extradata

// Define components for vertex normal
namespace owl::data::meshrange {
/// Read-iterate component for vertex normal.
const inline ReadMeshVertexExtraData<geometry::extradata::VertexNormal> VertexNormal;
/// Write-iterate component for vertex normal.
const inline WriteMeshVertexExtraData<geometry::extradata::VertexNormal> WriteVertexNormal;

}// namespace owl::data::meshrange
