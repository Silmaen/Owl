/**
 * @file PhysicsSteps.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/PhysicsSteps.h"

#include <algorithm>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace owl::scene {

namespace {

struct Step {
	std::string name;
	PhysicsStepFunction function;
};

auto steps() -> std::vector<Step>& {
	static std::vector<Step> list;
	return list;
}

}// namespace

auto PhysicsSteps::add(const std::string& iName, PhysicsStepFunction iStep) -> bool {
	if (iName.empty() || !iStep) {
		OWL_CORE_WARN("PhysicsSteps: A step needs a name and a function, '{}' not added.", iName)
		return false;
	}
	if (const auto found = std::ranges::find(steps(), iName, &Step::name); found != steps().end()) {
		found->function = std::move(iStep);
		return true;
	}
	steps().push_back({.name = iName, .function = std::move(iStep)});
	return true;
}

auto PhysicsSteps::remove(const std::string& iName) -> bool {
	return std::erase_if(steps(), [&iName](const Step& iStep) -> bool { return iStep.name == iName; }) > 0;
}

auto PhysicsSteps::has(const std::string& iName) -> bool { return std::ranges::contains(steps(), iName, &Step::name); }

auto PhysicsSteps::getNames() -> std::vector<std::string> {
	return steps() | std::views::transform(&Step::name) | std::ranges::to<std::vector>();
}

void PhysicsSteps::run(Scene& ioScene, const double iDeltaSeconds) {
	for (const auto& step: steps()) step.function(ioScene, iDeltaSeconds);
}

void PhysicsSteps::clear() { steps().clear(); }

}// namespace owl::scene
