/**
 * @file EntityChunks.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "core/Serializer.h"
#include "core/YamlEmitter.h"
#include "scene/Entity.h"
#include "scene/Scene.h"

#include <cstddef>
#include <exception>
#include <vector>

namespace owl::core::task {
class Scheduler;
}// namespace owl::core::task

namespace owl::scene {

/**
 * @brief
 *  Write the header of a scene document and open its `Entities` sequence, left open for the entities.
 * @param[in,out] ioScene The scene; its entity links named without an id get one.
 * @param[in] iKind The kind of document.
 * @param[in,out] ioOut The YAML context.
 */
OWL_API void openSceneDocument(Scene& ioScene, DocumentKind iKind, const core::Serializer& ioOut);

/**
 * @brief
 *  Close the `Entities` sequence and the document `openSceneDocument` opened.
 * @param[in,out] ioEmitter The YAML emitter.
 */
OWL_API void closeSceneDocument(core::YamlEmitter& ioEmitter);

/**
 * @brief
 *  The entities of a scene turned into YAML trees by chunks, on several threads, then joined into one document.
 *
 * The joined document is the one `SceneSerializer::serializeEntity` writes entity by entity. The engine components are
 * serialised on the pool while the caller waits. The components a game or an extension registered run on the calling
 * thread only, since their code may touch anything, and so do the unknown components, which ask them whether they are
 * present. Once `serialize` returns, the chunks hold no reference to the scene: any thread may join them.
 */
class OWL_API EntityChunks final {
public:
	EntityChunks() = default;

	EntityChunks(const EntityChunks&) = delete;

	EntityChunks(EntityChunks&&) = delete;

	auto operator=(const EntityChunks&) -> EntityChunks& = delete;

	auto operator=(EntityChunks&&) -> EntityChunks& = delete;

	~EntityChunks() = default;

	/**
	 * @brief
	 *  Check whether a scene holds enough entities to be worth sharing between threads.
	 * @param[in] iCount Number of entities.
	 * @return True from two chunks up.
	 */
	[[nodiscard]] static auto isWorthwhile(size_t iCount) -> bool;

	/**
	 * @brief
	 *  Serialise entities, replacing the chunks held; an exception of a component is thrown again here.
	 * @param[in] iEntities The entities, in document order; the scene must not change during the call.
	 * @param[in,out] ioScheduler The scheduler whose pool shares the work.
	 */
	void serialize(std::vector<Entity> iEntities, core::task::Scheduler& ioScheduler);

	/**
	 * @brief
	 *  Append the entities to the sequence open in an emitter, in order, and release the chunks.
	 * @param[in,out] ioEmitter The YAML emitter, inside a sequence.
	 */
	void joinInto(core::YamlEmitter& ioEmitter);

private:
	/**
	 * @brief
	 *  A range of consecutive entities.
	 */
	struct Chunk {
		/// Sequence of the entity maps, with the components serialised on the pool.
		uniq<core::Serializer> entities;
		/// Sequence of maps holding the components serialised by the caller; null when no entity has one.
		uniq<core::Serializer> callerComponents;
		/// Position in the chunk of the entity each map of `callerComponents` belongs to, increasing.
		std::vector<size_t> callerRanks;
		/// What a component threw on the pool, null otherwise.
		std::exception_ptr error;
	};

	/// The chunks, in document order.
	std::vector<Chunk> m_chunks;
};

}// namespace owl::scene
