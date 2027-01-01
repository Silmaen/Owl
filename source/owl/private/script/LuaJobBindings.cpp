/**
 * @file LuaJobBindings.cpp
 * @author Silmaen
 * @date 01/01/2027
 * Copyright (c) 2027 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "LuaBindingHelpers.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "scene/Scene.h"
#include "script/LuaEngine.h"
#include "script/LuaJobs.h"
#include "script/LuaPlainData.h"
#include "script/LuaValues.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {

// The id of a job at a stack index, 0 (no job) for a negative number.
auto jobAt(lua_State* iState, const int iIndex) -> uint64_t {
	return static_cast<uint64_t>(std::max<int64_t>(checkInteger(iState, iIndex), 0));
}

auto luaJobsStart(lua_State* iState) -> int {
	const std::string module = luaL_checkstring(iState, 1);
	lua_settop(iState, 2);
	std::string error;
	auto arguments = readPlainData(iState, 2, error);
	if (!arguments)
		luaL_error(iState, "jobs.start: bad arguments for '%s': %s", module.c_str(), error.c_str());
	const auto* scene = getBoundScene(iState);
	const auto id = LuaEngine::getJobs(iState).start(module, std::move(*arguments),
													 LuaEngine::fromState(iState)->getModuleReader(),
													 scene != nullptr ? scene->getTaskScheduler() : nullptr);
	if (!id)
		luaL_error(iState, "jobs.start: %s", id.error().c_str());
	pushInteger(iState, static_cast<int64_t>(*id));
	return 1;
}

auto luaJobsPoll(lua_State* iState) -> int {
	const auto outcome = LuaEngine::getJobs(iState).poll(jobAt(iState, 1));
	switch (outcome.status) {
		case LuaJobs::Status::Unknown:
			lua_pushliteral(iState, "unknown");
			return 1;
		case LuaJobs::Status::Running:
			lua_pushliteral(iState, "running");
			return 1;
		case LuaJobs::Status::Done:
			lua_pushliteral(iState, "done");
			pushPlainData(iState, outcome.result);
			return 2;
		case LuaJobs::Status::Failed:
			lua_pushliteral(iState, "error");
			lua_pushlstring(iState, outcome.error.data(), outcome.error.size());
			return 2;
	}
	return 0;
}

auto luaJobsCancel(lua_State* iState) -> int {
	lua_pushboolean(iState, LuaEngine::getJobs(iState).cancel(jobAt(iState, 1)) ? 1 : 0);
	return 1;
}

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendJobBindings(std::vector<LuaBinding>& ioBindings) {
	using enum LuaType;
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "jobs", .name = "start", .function = blocking<luaJobsStart>,
		 .description = "Run a module on a worker thread, in a Lua state of its own: the module returns a function, called "
						"with a copy of `args` (nil, a boolean, a number, a string, a buffer or a table of them, 16 MiB "
						"at most) and whose returned value comes back through `jobs.poll`. Raises an error for a module "
						"that does not exist and for an argument that is a function, a userdata, a table holding itself "
						"or with a metatable. The jobs of a script stop with it, at the latest when the scene ends.",
		 .params = {{"module", String}, {"args", Any, true}}, .returns = {{"id", Integer}}},
		{.table = "jobs", .name = "poll", .function = guarded<luaJobsPoll>,
		 .description = "State of a job of this script: `\"running\"` (or waiting for its turn), `\"done\"` and the value "
						"the job returned, `\"error\"` and the message, `\"unknown\"` for a job never started, cancelled, "
						"or whose outcome was already given: it is given once. The frame a job ends at differs from a "
						"run to another.",
		 .params = {{"id", Integer}}, .returns = {{"status", String}, {"value", Any, true}}},
		{.table = "jobs", .name = "cancel", .function = guarded<luaJobsCancel>,
		 .description = "Stop a job of this script and forget it; false when there is no such job.",
		 .params = {{"id", Integer}}, .returns = {{"cancelled", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
