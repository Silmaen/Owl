/**
 * @file components.h
 * @author Silmaen
 * @date 10/24/24
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "AdaptiveMusic.h"
#include "AeroSurface.h"
#include "AnimatedSpriteRenderer.h"
#include "Animator.h"
#include "AssemblyDrawing.h"
#include "Atmosphere.h"
#include "BackgroundTexture.h"
#include "BehaviourTreeAgent.h"
#include "Camera.h"
#include "Canvas.h"
#include "CharacterController.h"
#include "CircleRenderer.h"
#include "ComponentTraits.h"
#include "DayNightCycle.h"
#include "DebrisField.h"
#include "Decal.h"
#include "Drift.h"
#include "EntityLink.h"
#include "Environment.h"
#include "FirstPersonController.h"
#include "Fluid.h"
#include "FlyCamera.h"
#include "FollowTarget.h"
#include "Frame.h"
#include "GravitySource.h"
#include "Hierarchy.h"
#include "HudMarker.h"
#include "ID.h"
#include "IsometricObject.h"
#include "Light.h"
#include "Light2D.h"
#include "LightFlicker.h"
#include "LuaScript.h"
#include "MeshRenderer.h"
#include "MeshSockets.h"
#include "NativeScript.h"
#include "NavMeshVolume.h"
#include "Orbit.h"
#include "Oscillator.h"
#include "PartLook.h"
#include "ParticleEmitter.h"
#include "Patrol.h"
#include "Persistent.h"
#include "PhysicBody.h"
#include "PhysicJoint.h"
#include "PhysicsRegion.h"
#include "Planet.h"
#include "PlanetRiver.h"
#include "PlasmaGlow.h"
#include "Player.h"
#include "Polyline.h"
#include "PrefabLink.h"
#include "ProceduralSky.h"
#include "RaycastDoor.h"
#include "RaycastPushWall.h"
#include "ReflectionProbe.h"
#include "RenderTarget.h"
#include "RendererTag.h"
#include "Replicated.h"
#include "ReverbZone.h"
#include "SequencePlayer.h"
#include "ShipController.h"
#include "SimulationLod.h"
#include "SoundListener.h"
#include "SoundSource.h"
#include "Spin.h"
#include "Spline.h"
#include "SpriteRenderer.h"
#include "Star.h"
#include "SteeringAgent.h"
#include "StreamingSource.h"
#include "Subspace.h"
#include "Tag.h"
#include "Text.h"
#include "ThermalPart.h"
#include "Tilemap.h"
#include "Trail.h"
#include "Transform.h"
#include "Trigger.h"
#include "UiButton.h"
#include "UiCheckbox.h"
#include "UiDragDrop.h"
#include "UiDropdown.h"
#include "UiFocus.h"
#include "UiImage.h"
#include "UiLayout.h"
#include "UiLine.h"
#include "UiList.h"
#include "UiPanel.h"
#include "UiPlot.h"
#include "UiProgressBar.h"
#include "UiRect.h"
#include "UiScrollView.h"
#include "UiSlider.h"
#include "UiTable.h"
#include "UiText.h"
#include "UiToolCursor.h"
#include "UiTooltip.h"
#include "UiTree.h"
#include "UiWindow.h"
#include "UnknownComponents.h"
#include "Visibility.h"
#include "Volume.h"
#include "VoxelPlayer.h"
#include "VoxelWorld.h"
#include "WalkArea.h"
#include "WheeledVehicle.h"
#include "WorldPosition.h"

#include <concepts>
#include <tuple>
#include <type_traits>

namespace owl::scene::component {

/**
 * @brief
 *  Every engine component, in serialization order: the one list of them. What the engine does with each one (written to
 *  the scene files, optional, copied) is declared by the component itself (`ComponentTraits`); this list only seeds the
 *  engine entries of `scene::ComponentRegistry`, which the engine and the games use.
 */
using EngineComponents = std::tuple<
		ID, Tag, Transform, WorldPosition, Camera, Canvas, SpriteRenderer, AnimatedSpriteRenderer, CircleRenderer,
		MeshRenderer, Animator, MeshSockets, SocketAttachment, Light, Light2D, Environment, Text, Tilemap,
		IsometricObject, PhysicBody, PhysicJoint, Player, Trigger, EntityLink, FlyCamera, BackgroundTexture, Visibility,
		Hierarchy, SoundSource, SoundListener, ReverbZone, AdaptiveMusic, LuaScript, PrefabLink, RaycastDoor,
		RaycastPushWall, RendererTag, VoxelWorld, VoxelPlayer, LightFlicker, ParticleEmitter, Trail, Polyline, Planet,
		PlanetRiver, DebrisField, StreamingSource, Oscillator, Patrol, Spline, SplineFollower, WalkArea, WalkAgent,
		WalkBehind, NavMeshVolume, NavAgent, NavObstacle, NavLink, BehaviourTreeAgent, SteeringAgent, SequencePlayer,
		Drift, GravitySource, Orbit, Spin, Atmosphere, SimulationLod, FollowTarget, RenderTarget, ProceduralSky,
		DayNightCycle, ReflectionProbe, FirstPersonController, ShipController, Replicated, Persistent, UiButton,
		UiCheckbox, UiDropdown, UiImage, UiPanel, UiProgressBar, UiRect, UiSlider, UiText, UiLayout, UiToolCursor,
		UiTooltip, HudMarker, UiWindow, UiFocus, UiScrollView, UiList, NativeScript, WheeledVehicle,
		CharacterController, Fluid, PhysicsRegion, Frame, Decal, Volume, UiTable, UiTree, Subspace, UiDragDrop, UiPlot,
		Star, AssemblyDrawing, UiLine, AeroSurface, ThermalPart, PartLook, PlasmaGlow, UnknownComponents>;

namespace detail {
/**
 * @brief
 *  Whether a type is one of the types of a tuple.
 * @tparam Component The type looked for.
 * @tparam List The tuple.
 */
template<typename Component, typename List>
struct isInList;

/**
 * @brief
 *  Whether a type is one of the types of a tuple.
 * @tparam Component The type looked for.
 * @tparam Components The types of the tuple.
 */
template<typename Component, typename... Components>
struct isInList<Component, std::tuple<Components...>>
	: std::bool_constant<(std::is_same_v<Component, Components> || ...)> {};
}// namespace detail

/**
 * @brief
 *  Concept that type is an engine component.
 */
template<typename Component>
concept isComponent = detail::isInList<Component, EngineComponents>::value;

/**
 * @brief
 *  Concept that type has a name() method.
 */
template<typename Component>
concept isNamedComponent = isComponent<Component> && requires {
	{ Component::name() } -> std::convertible_to<const char*>;
};

/**
 * @brief
 *  Concept that type is serializable.
 */
template<typename Component>
concept isSerializableComponent =
		isComponent<Component> && requires(const Component& iComponent, const core::Serializer& iOut) {
			{ iComponent.serialize(iOut) } -> std::same_as<void>;
			{ Component::key() } -> std::convertible_to<const char*>;
		};

/**
 * @brief
 *  Concept that type is deserializable.
 */
template<typename Component>
concept isDeserializableComponent =
		isComponent<Component> && requires(Component& iComponent, const core::Serializer& iNode) {
			{ iComponent.deserialize(iNode) } -> std::same_as<void>;
			{ Component::key() } -> std::convertible_to<const char*>;
		};

}// namespace owl::scene::component
