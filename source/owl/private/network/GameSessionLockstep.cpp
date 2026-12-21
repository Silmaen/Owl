/**
 * @file GameSessionLockstep.cpp
 * @author Silmaen
 * @date 15/11/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "GameProtocol.h"
#include "network/GameSession.h"
#include "scene/Scene.h"
#include "scene/WorldHash.h"

#include <algorithm>
#include <cstdint>
#include <tuple>

namespace owl::network {

namespace {

using protocol::Message;

// Ticks of world hashes the host keeps waiting for the clients' ones, in hash intervals.
constexpr uint64_t g_HashHistory = 8;

// Ticks a lockstep message may be ahead of the inputs the host knows, besides twice the input delay.
constexpr uint64_t g_TickWindow = 64;

}// namespace

auto GameSession::isLockstepTickExpected(const PlayerId iFrom, const uint64_t iTick) const -> bool {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep ||
		std::ranges::find(m_lockstep.getPlayers(), iFrom) == m_lockstep.getPlayers().end())
		return false;
	const uint64_t history = g_HashHistory * m_rules.hashInterval;
	const uint64_t played = m_currentTick.value_or(0);
	const uint64_t oldest = played > history ? played - history : 0;
	return iTick >= oldest && iTick <= m_playableEnd + 2ULL * m_rules.inputDelay + g_TickWindow;
}

void GameSession::limitTicks(scene::Scene& ioScene) {
	auto& clock = ioScene.getSimulationClock();
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep) {
		if (clock.getTickLimit().has_value())
			clock.setTickLimit(std::nullopt);
		for (const auto subspace: ioScene.getSubspaceIds())
			ioScene.getSubspaceClock(subspace).setTickLimit(std::nullopt);
		return;
	}
	if (m_subspaceMoved || ioScene.usesSubspaces()) {
		limitSubspace(ioScene, 0);
		for (const auto subspace: ioScene.getSubspaceIds()) limitSubspace(ioScene, subspace);
		if (clock.getTotalTickCount() >= m_playableEnd)
			++m_stats.stalledFrames;
		return;
	}
	m_playableEnd = m_lockstep.getPlayableEnd(m_playableEnd);
	if (clock.getTotalTickCount() >= m_playableEnd)
		++m_stats.stalledFrames;
	clock.setTickLimit(m_playableEnd);
}

void GameSession::onTick(scene::Scene& ioScene, const uint64_t iTick) {
	if (m_state != MatchState::Playing || m_rules.model != NetModel::Lockstep)
		return;
	m_currentTick = iTick;
	m_currentSubspace = 0;
	processMoves(ioScene, 0, iTick);
	if (iTick > 0 && iTick % m_rules.hashInterval == 0) {
		const uint64_t hash =
				ioScene.usesSubspaces() ? scene::computeWorldHash(ioScene, 0) : scene::computeWorldHash(ioScene);
		if (m_role == NetRole::Host) {
			m_hostHashes[iTick] = hash;
			compareHashes(iTick);
		} else if (m_role == NetRole::Client) {
			protocol::writeKind(m_writer, Message::Hash);
			m_writer.writeU64(iTick);
			m_writer.writeU64(hash);
			std::ignore = mp_client->send(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
		}
	}
	const uint64_t target = iTick + m_rules.inputDelay;
	if (m_subspaceMoved && (!m_lockstep.isActive(m_localPlayer, target) ||
							(m_localRequest && m_localRequest->first == 0 && target >= m_localRequest->second))) {
		m_lockstep.discardBefore(iTick);
		return;
	}
	const PlayerInput& input = ioScene.getActions().getStates();
	protocol::writeKind(m_writer, Message::Input);
	m_writer.writeU64(target);
	m_writer.writeU32(m_localPlayer);
	writePlayerInput(m_writer, input);
	sendToServerOrAll(protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	m_lockstep.put(target, m_localPlayer, input);
	m_lockstep.discardBefore(iTick);
}

auto GameSession::getPlayerInput(const PlayerId iPlayer) const -> const PlayerInput* {
	if (m_currentSubspace != 0) {
		const auto link = m_subspaceLinks.find(m_currentSubspace);
		if (link == m_subspaceLinks.end() || !link->second.currentTick.has_value())
			return nullptr;
		return link->second.buffer.get(*link->second.currentTick, iPlayer);
	}
	if (!m_currentTick.has_value())
		return nullptr;
	return m_lockstep.get(*m_currentTick, iPlayer);
}

void GameSession::compareHashes(const uint64_t iTick) {
	const auto host = m_hostHashes.find(iTick);
	const auto clients = m_clientHashes.find(iTick);
	if (host == m_hostHashes.end() || clients == m_clientHashes.end())
		return;
	for (const auto& [player, hash]: clients->second) {
		if (hash == host->second)
			continue;
		OWL_CORE_WARN("GameSession: Player {} desynchronised at tick {} (world hash {:#018x}, host {:#018x}).", player,
					  iTick, hash, host->second)
		if (!m_stats.desyncTick.has_value()) {
			protocol::writeKind(m_writer, Message::Desync);
			m_writer.writeU64(iTick);
			mp_server->broadcast(protocol::g_ControlChannel, Delivery::Reliable, m_writer.getBytes());
		}
		reportDesync(iTick);
		break;
	}
	const uint64_t keep =
			iTick > g_HashHistory * m_rules.hashInterval ? iTick - g_HashHistory * m_rules.hashInterval : 0;
	m_hostHashes.erase(m_hostHashes.begin(), m_hostHashes.lower_bound(keep));
	m_clientHashes.erase(m_clientHashes.begin(), m_clientHashes.lower_bound(keep));
}

void GameSession::reportDesync(const uint64_t iTick) {
	if (m_stats.desyncTick.has_value())
		return;
	m_stats.desyncTick = iTick;
	OWL_CORE_WARN("GameSession: The simulation diverged at tick {}.", iTick)
	queueHook("on_desync", {static_cast<int64_t>(iTick)});
}

void GameSession::readClientHash(const PlayerId iFrom, ByteReader& ioReader) {
	const auto tick = ioReader.readU64();
	const auto hash = ioReader.readU64();
	if (!tick || !hash || *tick % m_rules.hashInterval != 0 || !isLockstepTickExpected(iFrom, *tick))
		return;
	m_clientHashes[*tick][iFrom] = *hash;
	compareHashes(*tick);
}

void GameSession::readClientInput(const PlayerId iFrom, ByteReader& ioReader) {
	const auto tick = ioReader.readU64();
	const auto player = ioReader.readU32();
	if (!tick || !player || !isLockstepTickExpected(iFrom, *tick))
		return;
	const auto input = readPlayerInput(ioReader);
	if (!input.has_value())
		return;
	protocol::writeKind(m_writer, Message::Input);
	m_writer.writeU64(*tick);
	m_writer.writeU32(iFrom);
	writePlayerInput(m_writer, *input);
	for (const auto client: mp_server->getClients()) {
		if (client != iFrom)
			std::ignore = mp_server->send(client, protocol::g_LockstepChannel, Delivery::Reliable, m_writer.getBytes());
	}
	m_lockstep.put(*tick, iFrom, *input);
}

}// namespace owl::network
