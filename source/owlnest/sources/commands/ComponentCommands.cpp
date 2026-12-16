/**
 * @file ComponentCommands.cpp
 * @author Silmaen
 * @date 13/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ComponentCommands.h"

#include <cstdint>
#include <format>
#include <utility>

namespace owl::nest::commands {

// --- AddComponentCommand ---
AddComponentCommand::AddComponentCommand(const EntitySnapshot& iBefore, const EntitySnapshot& iAfter,
										 std::string iComponentName)
	: m_delta{EntityDelta::diff(iBefore, iAfter)}, m_componentName{std::move(iComponentName)} {
	m_selectAfterUndo = iAfter.uuid;
	m_selectAfterRedo = iAfter.uuid;
}

AddComponentCommand::~AddComponentCommand() = default;

void AddComponentCommand::setPrefabOverrides(PrefabOverrideChange iChange) { m_overrides = std::move(iChange); }

void AddComponentCommand::undo(scene::Scene& ioScene) {
	m_delta.applyBefore(ioScene);
	m_overrides.restoreBefore(ioScene);
}

void AddComponentCommand::redo(scene::Scene& ioScene) {
	m_delta.applyAfter(ioScene);
	m_overrides.restoreAfter(ioScene);
}

auto AddComponentCommand::description() const -> std::string { return std::format("Add {}", m_componentName); }

// --- RemoveComponentCommand ---
RemoveComponentCommand::RemoveComponentCommand(const EntitySnapshot& iBefore, const EntitySnapshot& iAfter,
											   std::string iComponentName)
	: m_delta{EntityDelta::diff(iBefore, iAfter)}, m_componentName{std::move(iComponentName)} {
	m_selectAfterUndo = iBefore.uuid;
	m_selectAfterRedo = iBefore.uuid;
}

RemoveComponentCommand::~RemoveComponentCommand() = default;

void RemoveComponentCommand::setPrefabOverrides(PrefabOverrideChange iChange) { m_overrides = std::move(iChange); }

void RemoveComponentCommand::undo(scene::Scene& ioScene) {
	m_delta.applyBefore(ioScene);
	m_overrides.restoreBefore(ioScene);
}

void RemoveComponentCommand::redo(scene::Scene& ioScene) {
	m_delta.applyAfter(ioScene);
	m_overrides.restoreAfter(ioScene);
}

auto RemoveComponentCommand::description() const -> std::string { return std::format("Remove {}", m_componentName); }

// --- ModifyEntityCommand ---
ModifyEntityCommand::ModifyEntityCommand(core::UUID iEntityUuid, EntitySnapshot iBefore, std::string iDescription)
	: m_entityUuid{iEntityUuid}, m_pendingBefore{std::move(iBefore)}, m_description{std::move(iDescription)} {
	m_selectAfterUndo = m_entityUuid;
	m_selectAfterRedo = m_entityUuid;
}

ModifyEntityCommand::~ModifyEntityCommand() = default;

void ModifyEntityCommand::captureAfter(const scene::Entity& iEntity) { setAfter(EntitySnapshot::capture(iEntity)); }

void ModifyEntityCommand::setAfter(const EntitySnapshot& iAfter) {
	m_delta = EntityDelta::diff(m_pendingBefore, iAfter);
	m_pendingBefore = {};
}

void ModifyEntityCommand::setPrefabOverrides(PrefabOverrideChange iChange) { m_overrides = std::move(iChange); }

void ModifyEntityCommand::undo(scene::Scene& ioScene) {
	m_delta.applyBefore(ioScene);
	m_overrides.restoreBefore(ioScene);
}

void ModifyEntityCommand::redo(scene::Scene& ioScene) {
	m_delta.applyAfter(ioScene);
	m_overrides.restoreAfter(ioScene);
}

auto ModifyEntityCommand::description() const -> std::string { return m_description; }

auto ModifyEntityCommand::mergeWith(const SceneUndoCommand& iOther) -> bool {
	const auto* other = dynamic_cast<const ModifyEntityCommand*>(&iOther);
	if (other == nullptr)
		return false;
	if (other->m_entityUuid != m_entityUuid)
		return false;
	// Keep our "before" state, take the other's "after" state.
	m_delta.mergeWith(other->m_delta);
	m_overrides.mergeWith(other->m_overrides);
	m_timestamp = other->m_timestamp;
	return true;
}

auto ModifyEntityCommand::typeId() const -> size_t {
	// Hash combining the command type and entity UUID for merge matching.
	constexpr uint64_t typeHash = 0x4D6F644500000000ULL;// "ModE"
	return static_cast<size_t>(typeHash ^ std::hash<uint64_t>{}(static_cast<uint64_t>(m_entityUuid)));
}

}// namespace owl::nest::commands
