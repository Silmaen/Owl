/**
 * @file GameProtocol.h
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "core/Core.h"
#include "math/vectors.h"
#include "network/ByteStream.h"
#include "network/Match.h"
#include "script/CallValue.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace owl::scene {
class Entity;
}// namespace owl::scene

namespace owl::network::protocol {

/// Lobby, match control and replicated spawns: reliable.
constexpr uint8_t g_ControlChannel = 0;
/// Remote procedure calls, reliable or not.
constexpr uint8_t g_RpcChannel = 1;
/// Snapshots and owned states: unreliable.
constexpr uint8_t g_StateChannel = 2;
/// Lockstep inputs: reliable.
constexpr uint8_t g_LockstepChannel = 3;

/// Most arguments of a remote procedure call.
constexpr uint8_t g_MaxRpcArgs = 32;

/// Longest player name of the lobby, in bytes.
constexpr size_t g_MaxNameBytes = 32;

/// Seconds between two lobby updates of a client (its machine measure goes on).
constexpr float g_HelloPeriod = 2.f;

/// First byte of every game session message.
enum struct Message : uint8_t {
	Hello = 1,///< Client to host: name, input type, machine, ready.
	Roster = 2,///< Host to clients: the lobby.
	Refused = 3,///< Host to a client before it is kicked: the reason.
	Start = 4,///< Host to clients: the scene, the seed and the model of the match.
	Owner = 5,///< Host to clients: the new owner of an entity.
	Spawn = 6,///< Host to a client: an entity created at run time.
	Despawn = 7,///< Host to a client: an entity gone, or out of its interest.
	ComponentState = 8,///< Host to a client: a replicated component that changed.
	Hash = 9,///< Client to host: the world hash of a lockstep tick.
	Desync = 10,///< Host to clients: the tick whose world hashes differ.
	SubspaceHash = 11,///< Client to host: the world hash of a subspace at a lockstep tick.
	Rpc = 20,///< A remote procedure call.
	Snapshot = 30,///< Host to a client: transforms of the entities it receives.
	OwnerState = 31,///< Client to host: transforms of the entities it decides.
	Input = 40,///< Lockstep input of a player for a tick.
	SubspaceInput = 41,///< Lockstep input of a player for a tick of a subspace.
	MoveRequest = 42,///< Client to host: the player stops playing in its subspace at a tick and asks for another.
	Move = 43,///< Host to clients: a player moves from a subspace to another, with the ticks of both.
	SubspaceClock = 44,///< Host to clients: the rate and the tick of a subspace clock.
};

/**
 * @brief
 *  Write a script value.
 * @param[in,out] ioWriter The writer.
 * @param[in] iValue The value.
 */
OWL_API void writeValue(ByteWriter& ioWriter, const script::CallValue& iValue);

/**
 * @brief
 *  Read a script value.
 * @param[in,out] ioReader The reader.
 * @return The value, none when the bytes are truncated or of an unknown kind.
 */
[[nodiscard]] OWL_API auto readValue(ByteReader& ioReader) -> std::optional<script::CallValue>;

/**
 * @brief
 *  Write a double, by its bits.
 * @param[in,out] ioWriter The writer.
 * @param[in] iValue The value.
 */
OWL_API void writeF64(ByteWriter& ioWriter, double iValue);

/**
 * @brief
 *  Read a double, by its bits.
 * @param[in,out] ioReader The reader.
 * @return The value, none when the bytes are truncated.
 */
[[nodiscard]] OWL_API auto readF64(ByteReader& ioReader) -> std::optional<double>;

/**
 * @brief
 *  Clear a writer and write the kind of a message.
 * @param[in,out] ioWriter The writer.
 * @param[in] iKind The kind.
 */
OWL_API void writeKind(ByteWriter& ioWriter, Message iKind);

/**
 * @brief
 *  Write a player of the lobby.
 * @param[in,out] ioWriter The writer.
 * @param[in] iPlayer The player.
 */
OWL_API void writePlayer(ByteWriter& ioWriter, const PlayerInfo& iPlayer);

/**
 * @brief
 *  Read a player of the lobby.
 * @param[in,out] ioReader The reader.
 * @return The player, none when the bytes are truncated; an unknown input type reads as keyboard and mouse.
 */
[[nodiscard]] OWL_API auto readPlayer(ByteReader& ioReader) -> std::optional<PlayerInfo>;

/**
 * @brief
 *  Cut a player name to `g_MaxNameBytes`, at a UTF-8 character boundary.
 * @param[in] iName The name.
 * @return The name, cut.
 */
[[nodiscard]] OWL_API auto capPlayerName(std::string iName) -> std::string;

/**
 * @brief
 *  Write a vector.
 * @param[in,out] ioWriter The writer.
 * @param[in] iValue The vector.
 */
OWL_API void writeVec3(ByteWriter& ioWriter, const math::vec3& iValue);

/**
 * @brief
 *  Read a vector.
 * @param[in,out] ioReader The reader.
 * @return The vector, none when the bytes are truncated.
 */
[[nodiscard]] OWL_API auto readVec3(ByteReader& ioReader) -> std::optional<math::vec3>;

/**
 * @brief
 *  Name of a refusal, as the scripts read it.
 * @param[in] iReason The reason.
 * @return The name (`match_full`...).
 */
[[nodiscard]] auto describeRefusal(RefuseReason iReason) -> std::string;

/**
 * @brief
 *  The identity of an entity on every machine.
 * @param[in] iEntity The entity.
 * @return Its UUID.
 */
[[nodiscard]] auto uuidOf(const scene::Entity& iEntity) -> uint64_t;

}// namespace owl::network::protocol
