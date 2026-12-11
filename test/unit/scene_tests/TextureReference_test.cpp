/**
 * @file TextureReference_test.cpp
 * @author Silmaen
 * @date 09/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/AnimationClip.h>
#include <scene/component/UiList.h>
#include <scene/component/UiStyle.h>

#include <string>

using namespace owl::scene;

TEST(TextureReference, ABoxWithAReferenceOnlyIsNotPlain) {
	component::UiBox box;
	EXPECT_TRUE(box.isPlain());
	EXPECT_TRUE(box.getTextureReference().empty());
	box.textureReference = "nam:ui/frame.png";
	EXPECT_FALSE(box.isPlain());
	EXPECT_EQ(box.getTextureReference(), "nam:ui/frame.png");
	component::UiBox other = box;
	EXPECT_EQ(other, box);
	other.textureReference = "nam:ui/other.png";
	EXPECT_NE(other, box);
}

TEST(TextureReference, AClipKeepsItsSpritesheetReferenceWithoutARenderer) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	AnimationClip clip;
	clip.textureReference = "nam:sprites/hero.png";
	clip.columns = 4;
	AnimationClip read;
	ASSERT_TRUE(read.deserializeFromString(clip.serializeToString("hero")));
	EXPECT_EQ(read.textureReference, "nam:sprites/hero.png");
	EXPECT_EQ(read.texture, nullptr);
	EXPECT_EQ(read.columns, 4U);
	owl::core::Log::invalidate();
}

TEST(TextureReference, AnIconWithoutARendererKeepsItsReference) {
	component::UiListRow row;
	component::UiList::setIcon(row, "nam:icons/sword.png", nullptr);
	EXPECT_EQ(row.iconReference, "nam:icons/sword.png");
	EXPECT_EQ(row.icon, nullptr);
	component::UiList::setIcon(row, "", nullptr);
	EXPECT_TRUE(row.iconReference.empty());
}
