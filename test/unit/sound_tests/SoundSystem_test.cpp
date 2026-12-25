/**
 * @file SoundSystem_test.cpp
 * @author Silmaen
 * @date 06/11/2024
 * Copyright (c) 2024 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <app/EngineContext.h>
#include <chrono>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/SoundSource.h>
#include <scene/component/Transform.h>
#include <sound/SoundHelper.h>
#include <sound/SoundSystem.h>
#include <sound/null/SoundAPI.h>
#include <thread>

#include <filesystem>

using namespace owl::sound;

TEST(SoundSystem, creation) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type{255});
	EXPECT_EQ(sound.getState(), SoundSystem::State::Created);
	sound.init();
	EXPECT_EQ(sound.getState(), SoundSystem::State::Error);
	SoundSystem running(SoundAPI::Type::Null);
	running.init();
	EXPECT_EQ(running.getState(), SoundSystem::State::Running);
	running.shutdown();
	EXPECT_EQ(running.getState(), SoundSystem::State::Stopped);

	owl::core::Log::invalidate();
}

TEST(SoundSystem, fakeScene) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type::Null);
	sound.init();
	const owl::shared<SoundData> data = sound.createData(std::filesystem::path{});
	EXPECT_EQ(data->getSystemId(), 0);
	sound.playSound(data);
	sound.frame(owl::core::Timestep{});
	owl::core::Log::invalidate();
}

TEST(SoundSystem, playWithParams) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type::Null);
	sound.init();
	const owl::shared<SoundData> data = sound.createData(std::filesystem::path{});

	const PlayParams params{.volume = 0.5f, .pitch = 1.2f, .loop = true, .spatial = true};
	const SoundHandle handle = sound.play(data, params);
	EXPECT_NE(handle, invalidSoundHandle);

	// Null backend: isPlaying always returns false
	EXPECT_FALSE(sound.isPlaying(handle));

	// Verify these don't crash
	sound.setVolume(handle, 0.8f);
	sound.setPitch(handle, 0.9f);
	sound.setLoop(handle, false);
	sound.setPosition(handle, {1.0f, 2.0f, 3.0f});
	sound.setVelocity(handle, {0.1f, 0.2f, 0.3f});
	sound.pause(handle);
	sound.resume(handle);
	sound.stop(handle);

	sound.frame(owl::core::Timestep{});
	owl::core::Log::invalidate();
}

TEST(SoundSystem, listenerControl) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type::Null);
	sound.init();

	// The Null backend keeps no listener state: the calls only have to be accepted.
	EXPECT_NO_THROW(sound.setListenerPosition({5.0f, 10.0f, 0.0f}));
	EXPECT_NO_THROW(sound.setListenerOrientation({0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}));

	owl::core::Log::invalidate();
}

TEST(SoundSystem, multipleHandles) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type::Null);
	sound.init();
	const owl::shared<SoundData> data = sound.createData(std::filesystem::path{});

	const SoundHandle h1 = sound.play(data, PlayParams{});
	const SoundHandle h2 = sound.play(data, PlayParams{.loop = true});
	const SoundHandle h3 = sound.play(data, PlayParams{.spatial = true, .position = {1, 2, 3}});

	EXPECT_NE(h1, invalidSoundHandle);
	EXPECT_NE(h2, invalidSoundHandle);
	EXPECT_NE(h3, invalidSoundHandle);
	EXPECT_NE(h1, h2);
	EXPECT_NE(h2, h3);

	sound.stop(h1);
	sound.stop(h2);
	sound.stop(h3);

	owl::core::Log::invalidate();
}

TEST(SoundSystem, invalidHandle) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type::Null);
	sound.init();

	// Operations on invalid handle should not crash
	sound.stop(invalidSoundHandle);
	sound.pause(invalidSoundHandle);
	sound.resume(invalidSoundHandle);
	sound.setVolume(invalidSoundHandle, 1.0f);
	sound.setPitch(invalidSoundHandle, 1.0f);
	sound.setLoop(invalidSoundHandle, true);
	sound.setPosition(invalidSoundHandle, {0, 0, 0});
	sound.setVelocity(invalidSoundHandle, {0, 0, 0});
	EXPECT_FALSE(sound.isPlaying(invalidSoundHandle));

	// Operations without API should not crash
	sound.shutdown();
	sound.stop(42);
	EXPECT_FALSE(sound.isPlaying(42));
	EXPECT_EQ(sound.play(nullptr, PlayParams{}), invalidSoundHandle);

	owl::core::Log::invalidate();
}

TEST(SoundSystem, extensions) {
	const auto exts = SoundData::extension();
	EXPECT_EQ(exts.size(), 4);
	EXPECT_EQ(exts[0], ".wav");
	EXPECT_EQ(exts[1], ".ogg");
	EXPECT_EQ(exts[2], ".flac");
	EXPECT_EQ(exts[3], ".mp3");
}

TEST(SoundHelper, playAndStopEntitySound) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::app::EngineContext context;
	auto& sound = context.getSound();
	sound.init();

	auto scene = owl::mkShared<owl::scene::Scene>();
	scene->setEngineContext(&context);
	auto entity = scene->createEntity("SoundEntity");
	auto& soundSrc = entity.addComponent<owl::scene::component::SoundSource>();
	soundSrc.sound.soundAsset = "test.wav";
	soundSrc.sound.volume = 0.7f;
	soundSrc.sound.loop = true;

	// playEntitySound with Null backend — handle is valid but sound data won't load (empty asset library)
	const SoundHandle handle = SoundHelper::playEntitySound(entity);
	// With no actual sound file in the library, the handle will be invalid
	EXPECT_EQ(handle, invalidSoundHandle);

	// stopEntitySound should not crash even with invalid handle
	SoundHelper::stopEntitySound(entity);
	EXPECT_EQ(soundSrc.sound.runtimeHandle, invalidSoundHandle);

	owl::core::Log::invalidate();
}

TEST(SoundHelper, entityWithoutComponent) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::app::EngineContext context;
	auto& sound = context.getSound();
	sound.init();

	auto scene = owl::mkShared<owl::scene::Scene>();
	scene->setEngineContext(&context);
	auto entity = scene->createEntity("NoSoundEntity");

	// Should return invalidSoundHandle without crashing
	EXPECT_EQ(SoundHelper::playEntitySound(entity), invalidSoundHandle);
	SoundHelper::stopEntitySound(entity);// should not crash

	owl::core::Log::invalidate();
}

TEST(SoundHelper, emptyAsset) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	owl::app::EngineContext context;
	auto& sound = context.getSound();
	sound.init();

	auto scene = owl::mkShared<owl::scene::Scene>();
	scene->setEngineContext(&context);
	auto entity = scene->createEntity("EmptyAsset");
	auto& soundSrc = entity.addComponent<owl::scene::component::SoundSource>();
	soundSrc.sound.soundAsset = "";

	EXPECT_EQ(SoundHelper::playEntitySound(entity), invalidSoundHandle);

	owl::core::Log::invalidate();
}

TEST(SoundSystem, placeSoundMakesItSpatialAndGivesItsVelocity) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	SoundSystem sound(SoundAPI::Type::Null);
	sound.init();
	const auto* backend = dynamic_cast<const owl::sound::null::SoundAPI*>(sound.getBackend());
	ASSERT_NE(backend, nullptr);
	const owl::shared<SoundData> data = sound.createData(std::filesystem::path{});
	const SoundHandle handle = sound.play(data, PlayParams{.loop = true});
	ASSERT_NE(backend->getSource(handle), nullptr);
	EXPECT_FALSE(backend->getSource(handle)->params.spatial);

	sound.placeSound(handle, {1.f, 2.f, 3.f});
	EXPECT_TRUE(backend->getSource(handle)->params.spatial);
	EXPECT_FLOAT_EQ(backend->getSource(handle)->params.position.y(), 2.f);
	EXPECT_FLOAT_EQ(backend->getSource(handle)->params.velocity.x(), 0.f);

	std::this_thread::sleep_for(std::chrono::milliseconds{20});
	sound.placeSound(handle, {2.f, 2.f, 3.f});
	EXPECT_GT(backend->getSource(handle)->params.velocity.x(), 1.f);
	EXPECT_FLOAT_EQ(backend->getSource(handle)->params.velocity.y(), 0.f);

	// An unknown handle is accepted, and the placements of the stopped sounds are forgotten.
	sound.placeSound(invalidSoundHandle, {0.f, 0.f, 0.f});
	sound.frame(owl::core::Timestep{});
	owl::core::Log::invalidate();
}
