/**
 * @file SceneComponentHooks.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/Scene.h"

#include "app/Application.h"
#include "scene/Entity.h"
#include "scene/component/components.h"

namespace owl::scene {

template<>
OWL_API void Scene::onComponentAdded<component::ID>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::ID& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Tag>([[maybe_unused]] const Entity& iEntity,
													 [[maybe_unused]] component::Tag& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Transform>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::Transform& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Camera>([[maybe_unused]] const Entity& iEntity,
														component::Camera& ioComponent) {
	if (m_viewportSize.surface() > 0)
		ioComponent.camera.setViewportSize(m_viewportSize);
}

template<>
OWL_API void
Scene::onComponentAdded<component::SpriteRenderer>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::SpriteRenderer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::AnimatedSpriteRenderer>(
		[[maybe_unused]] const Entity& iEntity, [[maybe_unused]] component::AnimatedSpriteRenderer& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::CircleRenderer>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::CircleRenderer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::MeshRenderer>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::MeshRenderer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Light2D>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::Light2D& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Light>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Light& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::ReflectionProbe>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::ReflectionProbe& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Animator>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::Animator& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::MeshSockets>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::MeshSockets& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::SocketAttachment>([[maybe_unused]] const Entity& iEntity,
													 [[maybe_unused]] component::SocketAttachment& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::LightFlicker>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::LightFlicker& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::ParticleEmitter>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::ParticleEmitter& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Trail>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Trail& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Decal>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Decal& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Star>([[maybe_unused]] const Entity& iEntity,
													  [[maybe_unused]] component::Star& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Volume>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Volume& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Polyline>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::Polyline& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Planet>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Planet& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::StreamingSource>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::StreamingSource& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Oscillator>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Oscillator& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Patrol>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Patrol& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Spline>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Spline& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::SplineFollower>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::SplineFollower& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::SequencePlayer>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::SequencePlayer& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::WalkArea>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::WalkArea& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::WalkAgent>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::WalkAgent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::WalkBehind>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::WalkBehind& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NavMeshVolume>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::NavMeshVolume& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::NavAgent>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::NavAgent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NavObstacle>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::NavObstacle& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NavLink>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::NavLink& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::BehaviourTreeAgent>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::BehaviourTreeAgent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SteeringAgent>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::SteeringAgent& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::Drift>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Drift& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::GravitySource>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::GravitySource& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::Orbit>([[maybe_unused]] const Entity& iEntity,
													   component::Orbit& ioComponent) {
	ioComponent.m_placed = false;
	ioComponent.m_velocity = {0.0, 0.0, 0.0};
}

template<>
OWL_API void Scene::onComponentAdded<component::Spin>([[maybe_unused]] const Entity& iEntity,
													  component::Spin& ioComponent) {
	ioComponent.m_ticked = false;
}

template<>
OWL_API void Scene::onComponentAdded<component::Atmosphere>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Atmosphere& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SimulationLod>([[maybe_unused]] const Entity& iEntity,
															   component::SimulationLod& ioComponent) {
	ioComponent.m_demoted = false;
	ioComponent.m_coarseCountdown = 0;
}

template<>
OWL_API void Scene::onComponentAdded<component::FollowTarget>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::FollowTarget& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::RenderTarget>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::RenderTarget& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::ProceduralSky>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::ProceduralSky& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::DayNightCycle>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::DayNightCycle& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::FirstPersonController>(
		[[maybe_unused]] const Entity& iEntity, [[maybe_unused]] component::FirstPersonController& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Environment>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::Environment& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::NativeScript>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::NativeScript& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Text>([[maybe_unused]] const Entity& iEntity,
													  [[maybe_unused]] component::Text& ioComponent) {
	if (ioComponent.font == nullptr) {
		if (app::Application::instanced()) {
			ioComponent.font = app::Application::get().getFontLibrary().getDefaultFont();
		}
	}
}

template<>
OWL_API void Scene::onComponentAdded<component::PhysicBody>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::PhysicBody& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::WheeledVehicle>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::WheeledVehicle& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Frame>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Frame& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PhysicsRegion>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::PhysicsRegion& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::Subspace>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::Subspace& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::AssemblyDrawing>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::AssemblyDrawing& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::AeroSurface>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::AeroSurface& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::ThermalPart>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::ThermalPart& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PartLook>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::PartLook& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PlasmaGlow>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::PlasmaGlow& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Fluid>([[maybe_unused]] const Entity& iEntity,
													   [[maybe_unused]] component::Fluid& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PlanetRiver>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::PlanetRiver& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::DebrisField>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::DebrisField& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::CharacterController>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::CharacterController& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PhysicJoint>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::PhysicJoint& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Player>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Player& ioComponent) {
	invalidatePrimaryPlayerCache();
}

template<>
OWL_API void Scene::onComponentAdded<component::Trigger>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::Trigger& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::EntityLink>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::EntityLink& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::BackgroundTexture>([[maybe_unused]] const Entity& iEntity,
													  [[maybe_unused]] component::BackgroundTexture& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Visibility>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Visibility& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Hierarchy>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::Hierarchy& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SoundSource>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::SoundSource& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::SoundListener>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::SoundListener& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::ReverbZone>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::ReverbZone& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::AdaptiveMusic>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::AdaptiveMusic& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::LuaScript>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::LuaScript& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Canvas>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::Canvas& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiRect>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiRect& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiText>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiText& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiImage>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::UiImage& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiPanel>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::UiPanel& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiButton>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiButton& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiSlider>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiSlider& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiCheckbox>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::UiCheckbox& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiDropdown>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::UiDropdown& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiProgressBar>([[maybe_unused]] const Entity& iEntity,
															   [[maybe_unused]] component::UiProgressBar& ioComponent) {
}

template<>
OWL_API void Scene::onComponentAdded<component::UiLayout>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiLayout& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiWindow>([[maybe_unused]] const Entity& iEntity,
														  [[maybe_unused]] component::UiWindow& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiTooltip>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::UiTooltip& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiToolCursor>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::UiToolCursor& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::HudMarker>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::HudMarker& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiFocus>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::UiFocus& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiScrollView>([[maybe_unused]] const Entity& iEntity,
															  [[maybe_unused]] component::UiScrollView& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiList>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiList& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiTable>(const Entity& iEntity,
														 [[maybe_unused]] component::UiTable& ioComponent) {
	if (!iEntity.hasComponent<component::UiList>())
		const_cast<Entity&>(iEntity).addComponent<component::UiList>();
}

template<>
OWL_API void Scene::onComponentAdded<component::UiTree>(const Entity& iEntity,
														[[maybe_unused]] component::UiTree& ioComponent) {
	if (!iEntity.hasComponent<component::UiList>())
		const_cast<Entity&>(iEntity).addComponent<component::UiList>();
}

template<>
OWL_API void Scene::onComponentAdded<component::UiDragDrop>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::UiDragDrop& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiPlot>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiPlot& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::UiLine>([[maybe_unused]] const Entity& iEntity,
														[[maybe_unused]] component::UiLine& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::PrefabLink>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::PrefabLink& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::RendererTag>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::RendererTag& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Tilemap>([[maybe_unused]] const Entity& iEntity,
														 [[maybe_unused]] component::Tilemap& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void
Scene::onComponentAdded<component::IsometricObject>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::IsometricObject& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void Scene::onComponentAdded<component::RaycastDoor>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::RaycastDoor& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void
Scene::onComponentAdded<component::RaycastPushWall>([[maybe_unused]] const Entity& iEntity,
													[[maybe_unused]] component::RaycastPushWall& ioComponent) {
	m_tilemapAssetsDirty = true;
}

template<>
OWL_API void Scene::onComponentAdded<component::VoxelWorld>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::VoxelWorld& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::FlyCamera>([[maybe_unused]] const Entity& iEntity,
														   [[maybe_unused]] component::FlyCamera& ioComponent) {}

template<>
OWL_API void
Scene::onComponentAdded<component::ShipController>([[maybe_unused]] const Entity& iEntity,
												   [[maybe_unused]] component::ShipController& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Replicated>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Replicated& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::Persistent>([[maybe_unused]] const Entity& iEntity,
															[[maybe_unused]] component::Persistent& ioComponent) {}

template<>
OWL_API void Scene::onComponentAdded<component::VoxelPlayer>([[maybe_unused]] const Entity& iEntity,
															 [[maybe_unused]] component::VoxelPlayer& ioComponent) {}

}// namespace owl::scene
