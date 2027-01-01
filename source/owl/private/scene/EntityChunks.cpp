/**
 * @file EntityChunks.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "EntityChunks.h"

#include "core/SerializerImpl.h"
#include "core/YamlNode.h"
#include "core/task/Scheduler.h"
#include "debug/Profiler.h"
#include "scene/ComponentRegistry.h"
#include "scene/component/UnknownComponents.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {

using Entities = std::span<const Entity>;
using Descriptors = std::span<const ComponentDescriptor>;

// Small enough to balance the threads, large enough for the trees to grow a few times only.
constexpr size_t g_chunkSize = 64;

// Number of leading descriptors whose serialisers are the engine's: the others run on the calling thread.
auto countPoolDescriptors(const Descriptors iAll) -> size_t {
	const auto first = std::ranges::find_if(iAll, [](const ComponentDescriptor& iDesc) -> bool {
		return !iDesc.builtin || iDesc.key == std::string_view{component::UnknownComponents::key()};
	});
	return static_cast<size_t>(first - iAll.begin());
}

auto serializeOnPool(const Entities iEntities, const Descriptors iDescriptors) -> uniq<core::Serializer> {
	auto out = mkUniq<core::Serializer>();
	auto& emitter = out->getImpl()->emitter;
	emitter << core::yaml::BeginSeq;
	for (const auto& entity: iEntities) {
		emitter << core::yaml::BeginMap;
		emitter << core::yaml::Key << "Entity" << core::yaml::Value << static_cast<uint64_t>(entity.getUUID());
		for (const auto& desc: iDescriptors) desc.serialize(entity, *out);
		emitter << core::yaml::EndMap;
	}
	emitter << core::yaml::EndSeq;
	return out;
}

auto serializeOnCaller(const Entities iEntities, const Descriptors iDescriptors, std::vector<size_t>& oRanks)
		-> uniq<core::Serializer> {
	uniq<core::Serializer> out;
	for (size_t rank = 0; rank < iEntities.size(); ++rank) {
		const auto& entity = iEntities[rank];
		if (std::ranges::none_of(iDescriptors,
								 [&entity](const ComponentDescriptor& iDesc) -> bool { return iDesc.has(entity); }))
			continue;
		if (out == nullptr) {
			out = mkUniq<core::Serializer>();
			out->getImpl()->emitter << core::yaml::BeginSeq;
		}
		oRanks.push_back(rank);
		out->getImpl()->emitter << core::yaml::BeginMap;
		for (const auto& desc: iDescriptors) desc.serialize(entity, *out);
		out->getImpl()->emitter << core::yaml::EndMap;
	}
	if (out != nullptr)
		out->getImpl()->emitter << core::yaml::EndSeq;
	return out;
}

void copyEntries(core::YamlEmitter& ioEmitter, const core::YamlNode& iMap) {
	for (const auto child: iMap) ioEmitter << core::yaml::Key << child.getKey() << core::yaml::Value << child;
}

}// namespace

auto EntityChunks::isWorthwhile(const size_t iCount) -> bool { return iCount >= 2 * g_chunkSize; }

void EntityChunks::serialize(std::vector<Entity> iEntities, core::task::Scheduler& ioScheduler) {
	OWL_PROFILE_FUNCTION()

	std::erase_if(iEntities, [](const Entity& iEntity) -> bool { return !iEntity; });
	m_chunks.clear();
	m_chunks.resize((iEntities.size() + g_chunkSize - 1) / g_chunkSize);
	const Entities entities{iEntities};
	const auto entitiesOf = [entities](const size_t iChunk) -> Entities {
		const size_t begin = iChunk * g_chunkSize;
		return entities.subspan(begin, std::min(g_chunkSize, entities.size() - begin));
	};
	const Descriptors descriptors{ComponentRegistry::getAll()};
	const size_t poolCount = countPoolDescriptors(descriptors);
	ioScheduler.parallelFor(m_chunks.size(), 1, [&](const size_t iBegin, const size_t iEnd) -> void {
		for (size_t index = iBegin; index < iEnd; ++index) {
			auto& chunk = m_chunks[index];
			try {
				chunk.entities = serializeOnPool(entitiesOf(index), descriptors.first(poolCount));
			} catch (...) { chunk.error = std::current_exception(); }
		}
	});
	for (const auto& chunk: m_chunks)
		if (chunk.error)
			std::rethrow_exception(chunk.error);
	const auto callerDescriptors = descriptors.subspan(poolCount);
	for (size_t index = 0; index < m_chunks.size(); ++index) {
		auto& chunk = m_chunks[index];
		chunk.callerComponents = serializeOnCaller(entitiesOf(index), callerDescriptors, chunk.callerRanks);
	}
}

void EntityChunks::joinInto(core::YamlEmitter& ioEmitter) {
	OWL_PROFILE_FUNCTION()

	for (auto& slot: m_chunks) {
		// Taken out of the list: its trees are freed before the next chunk is copied.
		const Chunk chunk = std::exchange(slot, Chunk{});
		const auto root = chunk.entities->getImpl()->emitter.getRoot();
		auto callerMap = chunk.callerComponents != nullptr
								 ? chunk.callerComponents->getImpl()->emitter.getRoot().begin()
								 : core::YamlNode::Iterator{};
		auto callerRank = chunk.callerRanks.begin();
		size_t rank = 0;
		for (const auto entity: root) {
			if (callerRank != chunk.callerRanks.end() && *callerRank == rank) {
				ioEmitter << core::yaml::BeginMap;
				copyEntries(ioEmitter, entity);
				copyEntries(ioEmitter, *callerMap);
				ioEmitter << core::yaml::EndMap;
				++callerRank;
				++callerMap;
			} else {
				ioEmitter << entity;
			}
			++rank;
		}
	}
	m_chunks.clear();
}

}// namespace owl::scene
