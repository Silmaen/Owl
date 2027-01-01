/**
 * @file scenetestpch.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 *
 * Precompiled header of the test binaries working on scenes, beside the one of the engine. Each file still includes
 * what it uses, the `include-check` job builds without it.
 */

#pragma once

#include <gtest/gtest.h>

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
