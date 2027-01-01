/**
 * @file UiList.cpp
 * @author Silmaen
 * @date 16/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "UiStyleYaml.h"
#include "core/SerializerImpl.h"
#include "math/YamlSerializers.h"
#include "renderer/Renderer.h"
#include "scene/component/UiList.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace owl::scene::component {

void UiList::setCount(const uint32_t iCount) {
	itemCount = iCount;
	if (rows.size() > iCount)
		rows.resize(iCount);
	if (selectedIndex >= static_cast<int32_t>(std::min<uint32_t>(iCount, std::numeric_limits<int32_t>::max())))
		selectedIndex = -1;
	hoverIndex = -1;
}

void UiList::invalidateRows() { rows.clear(); }

auto UiList::select(const int64_t iIndex) -> bool {
	const int32_t wanted = iIndex >= 0 && iIndex < static_cast<int64_t>(itemCount) ? static_cast<int32_t>(iIndex) : -1;
	if (wanted == selectedIndex)
		return false;
	selectedIndex = wanted;
	revealSelected = true;
	return true;
}

auto UiList::findRow(const size_t iIndex) const -> const UiListRow* {
	return iIndex < rows.size() && rows[iIndex].bound ? &rows[iIndex] : nullptr;
}

void UiList::setIcon(UiListRow& ioRow, const std::string& iReference, renderer::Renderer* ipRenderer) {
	ioRow.iconReference = iReference;
	ioRow.icon = ipRenderer != nullptr ? ipRenderer->getTexture(iReference) : nullptr;
}

void UiList::serialize(const core::Serializer& iOut) const {
	auto& emitter = iOut.getImpl()->emitter;
	emitter << core::yaml::Key << key();
	emitter << core::yaml::BeginMap;
	emitter << core::yaml::Key << "itemCount" << core::yaml::Value << itemCount;
	emitter << core::yaml::Key << "rowHeight" << core::yaml::Value << rowHeight;
	emitter << core::yaml::Key << "rowSpacing" << core::yaml::Value << rowSpacing;
	emitter << core::yaml::Key << "selectedIndex" << core::yaml::Value << selectedIndex;
	emitter << core::yaml::Key << "scrollOffset" << core::yaml::Value << scrollOffset;
	emitter << core::yaml::Key << "wheelStep" << core::yaml::Value << wheelStep;
	emitter << core::yaml::Key << "fontSize" << core::yaml::Value << fontSize;
	emitter << core::yaml::Key << "rowColor" << core::yaml::Value << rowColor;
	emitter << core::yaml::Key << "rowAltColor" << core::yaml::Value << rowAltColor;
	emitter << core::yaml::Key << "hoverColor" << core::yaml::Value << hoverColor;
	emitter << core::yaml::Key << "selectedColor" << core::yaml::Value << selectedColor;
	emitter << core::yaml::Key << "textColor" << core::yaml::Value << textColor;
	if (iconColumns != 1)
		emitter << core::yaml::Key << "iconColumns" << core::yaml::Value << iconColumns;
	if (iconRows != 1)
		emitter << core::yaml::Key << "iconRows" << core::yaml::Value << iconRows;
	emitter << core::yaml::Key << "showScrollBar" << core::yaml::Value << showScrollBar;
	emitter << core::yaml::Key << "scrollBarWidth" << core::yaml::Value << scrollBarWidth;
	emitter << core::yaml::Key << "trackColor" << core::yaml::Value << trackColor;
	emitter << core::yaml::Key << "thumbColor" << core::yaml::Value << thumbColor;
	emitter << core::yaml::Key << "onSelectCallback" << core::yaml::Value << onSelectCallback;
	emitter << core::yaml::Key << "onBindCallback" << core::yaml::Value << onBindCallback;
	emitter << core::yaml::Key << "reorderable" << core::yaml::Value << reorderable;
	emitter << core::yaml::Key << "onReorderCallback" << core::yaml::Value << onReorderCallback;
	utils::emitBox(iOut.getImpl()->emitter, box);
	utils::emitStyleRef(iOut.getImpl()->emitter, style);
	emitter << core::yaml::EndMap;
}

namespace {

template<typename Node, typename Value>
void readValue(const Node& iNode, const char* iKey, Value& oValue) {
	if (const auto field = iNode[iKey]; field)
		oValue = field.template as<Value>();
}

}// namespace

void UiList::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	readValue(node, "itemCount", itemCount);
	readValue(node, "rowHeight", rowHeight);
	readValue(node, "rowSpacing", rowSpacing);
	readValue(node, "selectedIndex", selectedIndex);
	readValue(node, "scrollOffset", scrollOffset);
	readValue(node, "wheelStep", wheelStep);
	readValue(node, "fontSize", fontSize);
	readValue(node, "rowColor", rowColor);
	readValue(node, "rowAltColor", rowAltColor);
	readValue(node, "hoverColor", hoverColor);
	readValue(node, "selectedColor", selectedColor);
	readValue(node, "textColor", textColor);
	readValue(node, "iconColumns", iconColumns);
	readValue(node, "iconRows", iconRows);
	readValue(node, "showScrollBar", showScrollBar);
	readValue(node, "scrollBarWidth", scrollBarWidth);
	readValue(node, "trackColor", trackColor);
	readValue(node, "thumbColor", thumbColor);
	readValue(node, "onSelectCallback", onSelectCallback);
	readValue(node, "onBindCallback", onBindCallback);
	readValue(node, "reorderable", reorderable);
	readValue(node, "onReorderCallback", onReorderCallback);
	rows.clear();
	if (selectedIndex >= static_cast<int32_t>(std::min<uint32_t>(itemCount, std::numeric_limits<int32_t>::max())))
		selectedIndex = -1;
	utils::readBox(iNode.getImpl()->node, box);
	utils::readStyleRef(iNode.getImpl()->node, style);
}

}// namespace owl::scene::component
