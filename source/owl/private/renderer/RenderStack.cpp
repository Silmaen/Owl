/**
 * @file RenderStack.cpp
 * @author Silmaen
 * @date 30/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/RenderLayerFactory.h"
#include "renderer/RenderStack.h"
#include "renderer/RenderStackYaml.h"

#include <algorithm>
#include <ranges>
#include <unordered_set>
#include <utility>

namespace owl::renderer {

namespace {
constexpr auto g_DefaultLayerName = "default";
constexpr auto g_DefaultLayerType = "Renderer2D";

void mergeYaml(const core::YamlRef& ioBase, const core::YamlNode& iOverride) {
	std::vector<std::pair<core::YamlRef, core::YamlNode>> work;
	work.emplace_back(ioBase, iOverride);
	while (!work.empty()) {
		const auto [base, override_] = work.back();
		work.pop_back();
		if (!override_.isMap())
			continue;
		for (const auto item: override_) {
			const auto key = item.getKey();
			if (const auto target = base[key]; item.isMap() && target.isMap())
				work.emplace_back(target, item);
			else
				base.getOrAdd(key).assign(item);
		}
	}
}

// A non-empty map or sequence, copied as the value of `iKey`.
void emitConfig(core::YamlEmitter& ioOut, const std::string_view iKey, const std::string& iYaml) {
	const auto config = parseYamlText(iYaml);
	if (const auto root = config->getRoot(); root.size() > 0)
		ioOut << core::yaml::Key << iKey << core::yaml::Value << root;
}

}// namespace

auto parseYamlText(const std::string& iYaml) -> uniq<core::YamlDocument> {
	if (iYaml.empty())
		return mkUniq<core::YamlDocument>();
	try {
		return mkUniq<core::YamlDocument>(iYaml);
	} catch (const core::YamlError& e) {
		OWL_CORE_WARN("RenderStack: Invalid YAML config ignored ({}).", e.what())
		return mkUniq<core::YamlDocument>();
	}
}

auto dumpYamlText(const core::YamlNode& iNode) -> std::string {
	if (!iNode || iNode.isNull() || (!iNode.isScalar() && iNode.size() == 0))
		return {};
	return iNode.emit();
}

void emitStack(core::YamlEmitter& ioOut, const RendererStackConfig& iConfig) {
	ioOut << core::yaml::BeginSeq;
	for (const auto& entry: iConfig.entries) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "Type" << core::yaml::Value << entry.typeKey;
		ioOut << core::yaml::Key << "Name" << core::yaml::Value << entry.name;
		emitConfig(ioOut, "DefaultConfig", entry.defaultConfig);
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

auto stackFromYaml(const core::YamlNode& iNode) -> RendererStackConfig {
	RendererStackConfig cfg;
	if (!iNode || !iNode.isSequence())
		return cfg;
	std::unordered_set<std::string> seenNames;
	for (const auto item: iNode) {
		if (!item.isMap()) {
			OWL_CORE_WARN("RendererStackConfig: Non-map entry skipped.")
			continue;
		}
		RendererStackEntry entry;
		if (const auto t = item["Type"]; t && t.isScalar())
			entry.typeKey = t.as<std::string>();
		if (const auto n = item["Name"]; n && n.isScalar())
			entry.name = n.as<std::string>();
		if (entry.typeKey.empty() || entry.name.empty()) {
			OWL_CORE_WARN("RendererStackConfig: Entry with a missing Type or Name skipped.")
			continue;
		}
		if (!seenNames.insert(entry.name).second) {
			OWL_CORE_WARN("RendererStackConfig: Duplicate name '{}', the first entry is kept.", entry.name)
			continue;
		}
		entry.defaultConfig = dumpYamlText(item["DefaultConfig"]);
		cfg.entries.push_back(std::move(entry));
	}
	return cfg;
}

void emitEnabled(core::YamlEmitter& ioOut, const EnabledRenderersConfig& iConfig) {
	ioOut << core::yaml::BeginSeq;
	for (const auto& entry: iConfig.entries) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "Name" << core::yaml::Value << entry.name;
		ioOut << core::yaml::Key << "Enabled" << core::yaml::Value << entry.enabled;
		emitConfig(ioOut, "Overrides", entry.overrides);
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

auto enabledFromYaml(const core::YamlNode& iNode) -> EnabledRenderersConfig {
	EnabledRenderersConfig cfg;
	if (!iNode || !iNode.isSequence())
		return cfg;
	for (const auto item: iNode) {
		if (!item.isMap())
			continue;
		EnabledRenderersConfig::Entry entry;
		if (const auto n = item["Name"]; n && n.isScalar())
			entry.name = n.as<std::string>();
		if (entry.name.empty())
			continue;
		if (const auto e = item["Enabled"])
			entry.enabled = e.as<bool>(true);
		if (const auto overrides = item["Overrides"]; overrides.size() > 0)
			entry.overrides = overrides.emit();
		cfg.entries.push_back(std::move(entry));
	}
	return cfg;
}

// ---------------------------------------------------------------- RendererStackConfig
auto RendererStackConfig::find(const std::string& iName) const -> const RendererStackEntry* {
	const auto it = std::ranges::find_if(entries, [&](const auto& e) -> bool { return e.name == iName; });
	if (it == entries.end())
		return nullptr;
	return &*it;
}

auto RendererStackConfig::makeDefault() -> RendererStackConfig {
	RendererStackConfig cfg;
	cfg.entries.push_back({.typeKey = g_DefaultLayerType, .name = g_DefaultLayerName, .defaultConfig = {}});
	return cfg;
}

auto RendererStackConfig::toYaml() const -> std::string {
	core::YamlEmitter out;
	emitStack(out, *this);
	return out.str();
}

auto RendererStackConfig::fromYaml(const std::string& iYaml) -> RendererStackConfig {
	return stackFromYaml(parseYamlText(iYaml)->getRoot());
}

// ---------------------------------------------------------------- EnabledRenderersConfig
auto EnabledRenderersConfig::find(const std::string& iName) const -> const Entry* {
	const auto it = std::ranges::find_if(entries, [&](const auto& e) -> bool { return e.name == iName; });
	if (it == entries.end())
		return nullptr;
	return &*it;
}

auto EnabledRenderersConfig::toYaml() const -> std::string {
	core::YamlEmitter out;
	emitEnabled(out, *this);
	return out.str();
}

auto EnabledRenderersConfig::fromYaml(const std::string& iYaml) -> EnabledRenderersConfig {
	if (iYaml.empty())
		return {};
	try {
		const core::YamlDocument document{iYaml};
		return enabledFromYaml(document.getRoot());
	} catch (const core::YamlError& iError) {
		OWL_CORE_WARN("RenderStack: Invalid YAML config ignored ({}).", iError.what())
		return {};
	}
}

// ---------------------------------------------------------------- RenderStack
auto RenderStack::buildFromConfig(const RendererStackConfig& iProject, const EnabledRenderersConfig& iScene)
		-> RenderStack {
	RenderStack stack;
	const RendererStackConfig fallback =
			iProject.isEmpty() ? RendererStackConfig::makeDefault() : RendererStackConfig{};
	const RendererStackConfig& effective = iProject.isEmpty() ? fallback : iProject;
	if (iProject.isEmpty()) {
		OWL_CORE_DEBUG("RenderStack: Empty project config, the default Renderer2D stack is used.")
	}

	const auto findProject = [&](const std::string& iName) -> const RendererStackEntry* {
		const auto it =
				std::ranges::find_if(effective.entries, [&](const auto& iE) -> bool { return iE.name == iName; });
		return it == effective.entries.end() ? nullptr : &*it;
	};

	std::unordered_set<std::string> emitted;
	const auto emit = [&](const RendererStackEntry& iProjectEntry,
						  const EnabledRenderersConfig::Entry* iSceneEntry) -> void {
		emitted.insert(iProjectEntry.name);
		const bool enabled = (iSceneEntry == nullptr) || iSceneEntry->enabled;
		if (!enabled)
			return;
		auto layer = RenderLayerFactory::create(iProjectEntry.typeKey, iProjectEntry.name);
		if (layer == nullptr) {
			OWL_CORE_WARN("RenderStack: Cannot create layer '{}' (type '{}'), skipped.", iProjectEntry.name,
						  iProjectEntry.typeKey)
			return;
		}
		const auto merged = parseYamlText(iProjectEntry.defaultConfig);
		const auto root = merged->getEditableRoot();
		if (!root.isMap())
			root.setMap();
		if (iSceneEntry != nullptr)
			mergeYaml(root, parseYamlText(iSceneEntry->overrides)->getRoot());
		layer->applyConfig(root.emit());
		stack.m_layers.push_back(std::move(layer));
	};

	for (const auto& sceneEntry: iScene.entries) {
		if (emitted.contains(sceneEntry.name))
			continue;// duplicate name in scene listing — first wins.
		const auto* projectEntry = findProject(sceneEntry.name);
		if (projectEntry == nullptr) {
			OWL_CORE_WARN("RenderStack: The scene references unknown layer '{}', skipped.", sceneEntry.name)
			continue;
		}
		emit(*projectEntry, &sceneEntry);
	}

	for (const auto& projectEntry: effective.entries) {
		if (emitted.contains(projectEntry.name))
			continue;
		emit(projectEntry, nullptr);
	}

	return stack;
}

auto RenderStack::findByName(const std::string& iName) const -> shared<RenderLayer> {
	const auto it =
			std::ranges::find_if(m_layers, [&](const auto& layer) -> bool { return layer->getName() == iName; });
	if (it == m_layers.end())
		return nullptr;
	return *it;
}

auto RenderStack::getDefaultLayer() const -> shared<RenderLayer> {
	if (m_layers.empty())
		return nullptr;
	const auto layer = std::ranges::find_if(
			m_layers, [](const shared<RenderLayer>& iLayer) -> bool { return iLayer->takesUntaggedEntities(); });
	return layer != m_layers.end() ? *layer : m_layers.front();
}

void RenderStack::beginFrame(Renderer& ioRenderer, const Camera& iCamera) const {
	for (const auto& layer: m_layers) layer->onBeginFrame(ioRenderer, iCamera);
}

void RenderStack::renderScene(Renderer& ioRenderer, scene::Scene& ioScene) const {
	for (const auto& layer: m_layers) layer->onRender(ioRenderer, ioScene);
}

void RenderStack::endFrame(Renderer& ioRenderer) {
	for (const auto& layer: std::ranges::reverse_view(m_layers)) layer->onEndFrame(ioRenderer);
}

}// namespace owl::renderer
