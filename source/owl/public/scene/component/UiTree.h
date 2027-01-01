/**
 * @file UiTree.h
 * @author Silmaen
 * @date 31/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "math/vectors.h"
#include "scene/component/UiList.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace owl::scene::component {

/**
 * @brief
 *  HUD widget showing a tree as a list: each row is a shown node, a node with children has an arrow that folds and
 *  unfolds it.
 *
 * It sits on the same entity as a `UiList`, which draws the rows, scrolls, selects and takes the focus; adding a
 * `UiTree` adds the list. The nodes are flat, in display order: a node is the child of the closest previous node of
 * lower depth. `rebuild` writes the shown nodes into the list (one row each), skipping the descendants of folded nodes.
 * The selected node keeps its index in `nodes` when rows appear or vanish; once folded away, its nearest shown
 * ancestor is selected.
 *
 * A click on the arrow of a row, or `ui_right` / `ui_left` on the focused list, folds or unfolds the node and runs
 * `onToggleCallback` (it reads `_tree_entity`, `_tree_node` and `_tree_expanded`, 1-based node). A click elsewhere on a
 * row selects it as a list does.
 */
struct OWL_API UiTree {
	/**
	 * @brief
	 *  A row of the tree.
	 */
	struct Node {
		/// Text of the row.
		std::string text;
		/// Depth of the node, 0 for a root.
		int32_t depth{0};
		/// Whether the children of the node are shown.
		bool expanded{true};
		/// Secondary text of the row, right aligned (empty for none).
		// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
		std::string detail{};
		/// Texture reference of the icon at the left of the row, as the scene files write it (empty for none).
		// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
		std::string icon{};
		/// Colour of the text and the detail of the row, the colour of the list when none.
		// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
		std::optional<math::vec4> color{};
		/// Cell of the sprite sheet grid of the list shown as the icon, 0 based, row-major from the top left.
		uint32_t iconFrame{0};
		/// Colour multiplied with the icon, white when none.
		// NOLINTNEXTLINE(readability-redundant-member-init) designated initializers may omit it
		std::optional<math::vec4> iconColor{};
	};

	/// The nodes, in display order.
	std::vector<Node> nodes;
	/// Indentation of one level, in reference pixels.
	float indent{16.f};
	/// Colour of the arrow of a node with children.
	math::vec4 arrowColor{0.85f, 0.88f, 0.95f, 1.f};
	/// Lua function called when an arrow folds or unfolds a node (`_tree_entity`, `_tree_node`, `_tree_expanded`).
	std::string onToggleCallback;
	/// Node index of each shown row, in display order (runtime only, rebuilt by `rebuild`).
	std::vector<size_t> rows;
	/// Width of the arrow slot of a level, in reference pixels, before the text of the row.
	static constexpr float arrowWidth = 12.f;

	/**
	 * @brief
	 *  Whether a node has children: the node right after it is deeper.
	 * @param[in] iNode Index of the node.
	 * @return False for a bad index.
	 */
	[[nodiscard]] auto hasChildren(size_t iNode) const -> bool;

	/**
	 * @brief
	 *  Parent of a node: the closest previous node of lower depth.
	 * @param[in] iNode Index of the node.
	 * @return The parent, or nothing for a root or a bad index.
	 */
	[[nodiscard]] auto parentOf(size_t iNode) const -> std::optional<size_t>;

	/**
	 * @brief
	 *  Fill `rows` with the shown nodes: the descendants of a folded node are skipped.
	 */
	void rebuildRows();

	/**
	 * @brief
	 *  Node shown on a row.
	 * @param[in] iRow Row, 0-based, as `rows` orders them.
	 * @return The node index, or nothing past the last row.
	 */
	[[nodiscard]] auto nodeOfRow(size_t iRow) const -> std::optional<size_t>;

	/**
	 * @brief
	 *  Row a node is shown on.
	 * @param[in] iNode Index of the node.
	 * @return The row, or nothing when the node is hidden or does not exist.
	 */
	[[nodiscard]] auto rowOfNode(size_t iNode) const -> std::optional<size_t>;

	/**
	 * @brief
	 *  Fold or unfold a node. The rows are not rebuilt: call `rebuild` afterwards.
	 * @param[in] iNode Index of the node.
	 * @param[in] iExpanded Whether its children are shown.
	 * @return True when the state changed.
	 */
	auto setExpanded(size_t iNode, bool iExpanded) -> bool;

	/**
	 * @brief
	 *  Unfold every ancestor of a node, so it is shown. The rows are not rebuilt: call `rebuild` afterwards.
	 * @param[in] iNode Index of the node.
	 * @return True when an ancestor was folded.
	 */
	auto reveal(size_t iNode) -> bool;

	/**
	 * @brief
	 *  Rebuild the rows, then the list: its count, the text, detail, icon and colour of each row, and its selection,
	 *  which stays on its node (or on the nearest shown ancestor of it). Before any row existed (after a load), the
	 *  selected index is kept as it is.
	 * @param[in,out] ioList The list of the entity.
	 */
	void rebuild(UiList& ioList);

	/**
	 * @brief
	 *  Write one shown node into its row of the list, the other rows untouched. A node hidden by a fold is ignored.
	 * @param[in] iNode Index of the node.
	 * @param[in,out] ioList The list of the entity, with the rows of `rows`.
	 */
	void updateRow(size_t iNode, UiList& ioList) const;

	/**
	 * @brief
	 *  Name of the component in the editor.
	 * @return The name.
	 */
	static auto name() noexcept -> const char* { return "UI Tree"; }

	/**
	 * @brief
	 *  Key of the component in the scene file.
	 * @return The key.
	 */
	static auto key() noexcept -> const char* { return "UiTree"; }

	/**
	 * @brief
	 *  Write the component.
	 * @param[in] iOut The serializer.
	 */
	void serialize(const core::Serializer& iOut) const;

	/**
	 * @brief
	 *  Read the component.
	 * @param[in] iNode The serializer.
	 */
	void deserialize(const core::Serializer& iNode);
};

}// namespace owl::scene::component
