/**
 * @file LuaSceneKit.h
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#pragma once

#include "TextFiles.h"

#include <core/Timestep.h>
#include <scene/Scene.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>

namespace owl::test::lua {

/**
 * @brief
 *  Time step of a frame of the given length.
 * @param[in] iMs Length of the frame in milliseconds.
 * @return The time step.
 */
inline auto makeStep(const int iMs) -> core::Timestep {
	core::Timestep ts;
	ts.forceUpdate(std::chrono::milliseconds(iMs));
	return ts;
}

/**
 * @brief
 *  Read an integer game state value, a float being truncated.
 * @param[in] iScene Scene holding the game state.
 * @param[in] iKey Key of the value.
 * @return The value, 0 when the key is absent, -1 when it holds another type.
 */
inline auto getInt(const scene::Scene& iScene, const std::string& iKey) -> int64_t {
	const auto value = iScene.getGameState().get(iKey, int64_t{0});
	if (const auto* asInt = std::get_if<int64_t>(&value); asInt != nullptr)
		return *asInt;
	if (const auto* asFloat = std::get_if<float>(&value); asFloat != nullptr)
		return static_cast<int64_t>(*asFloat);
	return -1;
}

/**
 * @brief
 *  Write a Lua script in a directory.
 * @param[in] iDir Directory of the script.
 * @param[in] iName File name of the script.
 * @param[in] iCode Source of the script.
 * @return Path of the script file.
 */
inline auto writeScript(const std::filesystem::path& iDir, const std::string& iName, const std::string& iCode)
		-> std::string {
	const auto path = iDir / iName;
	writeText(path, iCode);
	return path.string();
}

}// namespace owl::test::lua
