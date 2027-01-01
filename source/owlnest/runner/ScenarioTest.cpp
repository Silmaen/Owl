/**
 * @file ScenarioTest.cpp
 * @author Silmaen
 * @date 08/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "ScenarioTest.h"
#include "AppContext.h"
#include "FrameBench.h"
#include "commands/Macro.h"
#include "core/Log.h"
#include "session/HeadlessSession.h"
#include "session/HeldInput.h"
#include "session/PluginHost.h"

#include <app/Application.h>
#include <app/EngineContext.h>
#include <core/YamlEmitter.h>
#include <data/assets/pack/ExtensionRegistry.h>
#include <input/ActionMap.h>
#include <input/Gamepad.h>
#include <input/Input.h>
#include <input/InputNames.h>
#include <input/KeyCodes.h>
#include <physics/PhysicCommand.h>
#include <scene/Entity.h>
#include <scene/GameState.h>
#include <scene/SettingsManager.h>
#include <scene/WorldHash.h>
#include <scene/component/components.h>
#include <script/ScriptDebugger.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>


namespace owl::nest::runner {

namespace {

auto parseJoystick(const core::YamlNode& iNode, ScenarioStep& oStep) -> std::string {
	if (!iNode.isMap())
		return "`joystick` is a map (`slot`, `axes`, `buttons`)";
	ScenarioJoystick joystick;
	joystick.state.connected = true;
	for (const auto item: iNode) {
		const auto key = std::string{item.getKey()};
		if (key == "slot") {
			joystick.slot = item.as<std::size_t>();
			if (joystick.slot >= input::g_JoystickCount)
				return std::format("joystick slot {} out of range", joystick.slot);
		} else if (key == "axes") {
			if (!item.isMap())
				return "`axes` is a map of axis index to value";
			for (const auto axis: item) {
				std::size_t index = input::g_JoystickAxisCount;
				if (uint64_t axisKey = 0; core::detail::readUnsigned(axis.getKey(), axisKey))
					index = static_cast<std::size_t>(axisKey);
				if (index >= input::g_JoystickAxisCount)
					return std::format("joystick axis {} out of range", index);
				joystick.state.setAxis(index, axis.as<float>());
			}
		} else if (key == "buttons") {
			for (const auto button: item) {
				const auto index = button.as<std::size_t>();
				if (index >= input::g_JoystickButtonCount)
					return std::format("joystick button {} out of range", index);
				joystick.state.setButton(index, true);
			}
		} else {
			return std::format("unknown joystick entry '{}'", key);
		}
	}
	oStep.joystick = joystick;
	return "";
}

auto parseGamepad(const core::YamlNode& iNode, ScenarioStep& oStep) -> std::string {
	if (!iNode.isMap())
		return "`gamepad` is a map (`pad`, `button`, `buttons`, axes)";
	ScenarioGamepad gamepad;
	gamepad.state.connected = true;
	const auto addButton = [&gamepad](const core::YamlNode& iButton) -> bool {
		const auto code = input::names::parseGamepadButton(iButton.as<std::string>());
		if (code)
			gamepad.state.setButton(*code, true);
		return code.has_value();
	};
	for (const auto item: iNode) {
		const auto key = std::string{item.getKey()};
		if (key == "pad") {
			gamepad.pad = item.as<std::size_t>();
			if (gamepad.pad >= input::g_GamepadCount)
				return std::format("gamepad slot {} out of range", gamepad.pad);
		} else if (key == "button") {
			if (!addButton(item))
				return std::format("unknown gamepad button '{}'", item.as<std::string>());
		} else if (key == "buttons") {
			for (const auto button: item)
				if (!addButton(button))
					return std::format("unknown gamepad button '{}'", button.as<std::string>());
		} else if (const auto axis = input::names::parseGamepadAxis(key); axis) {
			gamepad.state.setAxis(*axis, item.as<float>());
		} else {
			return std::format("unknown gamepad entry '{}'", key);
		}
	}
	oStep.gamepad = gamepad;
	return "";
}

void parseExpected(const core::YamlNode& iValue, ScenarioCheck& oCheck) {
	const auto text = iValue.as<std::string>();
	if (text == "true" || text == "false") {
		oCheck.number = text == "true" ? 1.0 : 0.0;
		return;
	}
	try {
		oCheck.number = iValue.as<double>();
	} catch (const core::YamlError&) { oCheck.text = text; }
}

auto parseCheck(const std::string& iField, const core::YamlNode& iNode, ScenarioCheck& oCheck) -> bool {
	oCheck.field = iField;
	if (iNode.isScalar()) {
		oCheck.op = ScenarioCheck::Op::Equals;
		parseExpected(iNode, oCheck);
		return true;
	}
	if (const auto tol = iNode["tolerance"]; tol)
		oCheck.tolerance = tol.as<double>();
	for (const auto& [key, op]:
		 {std::pair{"equals", ScenarioCheck::Op::Equals}, std::pair{"greater", ScenarioCheck::Op::Greater},
		  std::pair{"less", ScenarioCheck::Op::Less}}) {
		if (const auto value = iNode[key]; value) {
			oCheck.op = op;
			parseExpected(value, oCheck);
			return true;
		}
	}
	return false;
}

// The text `CommandRegistry::parseArg` reads: a scalar as it is, a list as its numbers.
auto argText(const core::YamlNode& iValue) -> std::optional<std::string> {
	if (iValue.isScalar())
		return iValue.as<std::string>();
	if (!iValue.isSequence())
		return std::nullopt;
	std::string numbers;
	for (const auto item: iValue) {
		if (!item.isScalar())
			return std::nullopt;
		numbers += std::format("{} ", item.as<std::string>());
	}
	return numbers;
}

auto parseArgValue(const commands::ArgSpec& iSpec, const core::YamlNode& iValue) -> std::optional<commands::ArgValue> {
	if (iValue.isSequence()) {
		const auto numbers = argText(iValue);
		return numbers ? commands::CommandRegistry::parseArg(iSpec.type, *numbers) : std::nullopt;
	}
	if (iValue.isMap() && iSpec.type == commands::ArgType::Text) {
		core::YamlEmitter out;
		out << core::yaml::Flow << iValue;
		return commands::ArgValue{std::string{out.str()}};
	}
	if (!iValue.isScalar())
		return std::nullopt;
	return commands::CommandRegistry::parseArg(iSpec.type, iValue.as<std::string>());
}

auto parseCommand(const core::YamlNode& iNode, ScenarioStep& oStep) -> std::string {
	oStep.command = iNode["command"].as<std::string>();
	static const commands::CommandRegistry s_registry;
	const auto* spec = s_registry.find(oStep.command);
	oStep.pluginCommand = spec == nullptr;
	const auto args = iNode["args"];
	if (!args)
		return "";
	if (!args.isMap())
		return "`args` is a map of the command arguments";
	if (spec == nullptr) {
		for (const auto item: args) {
			const auto text = argText(item);
			if (!text)
				return std::format("`{}`: `{}` is neither a value nor a list", oStep.command,
								   std::string{item.getKey()});
			oStep.pluginArgs.emplace_back(std::string{item.getKey()}, *text);
		}
		return "";
	}
	for (const auto item: args) {
		const auto key = std::string{item.getKey()};
		const auto arg = std::ranges::find(spec->args, key, &commands::ArgSpec::name);
		if (arg == spec->args.end())
			return std::format("`{}` has no argument `{}`", oStep.command, key);
		const auto value = parseArgValue(*arg, item);
		if (!value)
			return std::format("`{}`: `{}` has the wrong type", oStep.command, key);
		oStep.args.set(key, *value);
	}
	return "";
}

auto parseActions(const core::YamlNode& iNode, ScenarioStep& oStep) -> std::string {
	if (!iNode.isMap())
		return "`actions` is a map: `frames` and the held actions (`jump: true`, `move: [1, 0]`, `zoom: 0.5`)";
	oStep.frames = 1;
	for (const auto item: iNode) {
		const auto name = std::string{item.getKey()};
		if (name == "frames") {
			oStep.frames = item.as<uint32_t>();
			continue;
		}
		ScenarioActionHold hold{.name = name};
		if (item.isSequence()) {
			if (item.size() != 2)
				return std::format("action `{}`: a vector is `[x, y]`", name);
			hold.value = math::vec2{item[0].as<float>(), item[1].as<float>()};
		} else if (const auto text = item.as<std::string>(); text == "true" || text == "false") {
			hold.value = math::vec2{text == "true" ? 1.f : 0.f, 0.f};
		} else {
			hold.value = math::vec2{item.as<float>(), 0.f};
		}
		oStep.actions.push_back(std::move(hold));
	}
	return oStep.frames == 0 ? "actions frames must be positive" : "";
}

auto parseTouches(const core::YamlNode& iNode, ScenarioStep& oStep) -> std::string {
	if (!iNode.isSequence() || iNode.size() > input::g_TouchCount)
		return std::format("`touches` is a list of up to {} [x, y] positions", input::g_TouchCount);
	for (std::size_t slot = 0; slot < iNode.size(); ++slot) {
		const auto& point = iNode[slot];
		if (!point.isSequence() || point.size() != 2)
			return "a touch is an [x, y] position";
		oStep.touches.push_back({slot, math::vec2{point[0].as<float>(), point[1].as<float>()}});
	}
	return "";
}

auto parseInputStep(const core::YamlNode& iInput, ScenarioStep& oStep) -> std::string {
	oStep.frames = iInput["frames"] ? iInput["frames"].as<uint32_t>() : 1;
	const auto addKey = [&oStep](const core::YamlNode& iKey) -> bool {
		const auto code = ScenarioTest::parseKey(iKey.as<std::string>());
		if (code)
			oStep.keys.push_back(*code);
		return code.has_value();
	};
	if (const auto key = iInput["key"]; key && !addKey(key))
		return std::format("unknown key '{}'", key.as<std::string>());
	if (const auto keys = iInput["keys"]; keys)
		for (const auto key: keys)
			if (!addKey(key))
				return std::format("unknown key '{}'", key.as<std::string>());
	if (const auto mouse = iInput["mouse"]; mouse) {
		const auto button = input::names::parseMouseButton(mouse.as<std::string>());
		if (!button)
			return std::format("unknown mouse button '{}'", mouse.as<std::string>());
		oStep.mouseButtons.push_back(*button);
	}
	if (const auto pos = iInput["mouse_pos"]; pos && pos.isSequence() && pos.size() == 2)
		oStep.mousePos = math::vec2{pos[0].as<float>(), pos[1].as<float>()};
	if (const auto text = iInput["text"]; text)
		oStep.text = text.as<std::string>();
	if (const auto wheel = iInput["wheel"]; wheel) {
		if (!wheel.isSequence() || wheel.size() != 2)
			return "`wheel` is an [x, y] offset";
		oStep.wheel = math::vec2{wheel[0].as<float>(), wheel[1].as<float>()};
	}
	if (const auto touches = iInput["touches"]; touches)
		if (auto error = parseTouches(touches, oStep); !error.empty())
			return error;
	if (const auto joystick = iInput["joystick"]; joystick)
		if (auto error = parseJoystick(joystick, oStep); !error.empty())
			return error;
	if (const auto gamepad = iInput["gamepad"]; gamepad)
		if (auto error = parseGamepad(gamepad, oStep); !error.empty())
			return error;
	return oStep.frames == 0 ? "input frames must be positive" : "";
}

// The layer named by a `render_layer` expectation, in the renderer stack the scene renders with.
auto checkRenderLayer(const ScenarioStep& iStep) -> std::string {
	const auto& layers = appRenderer().getRenderStack().getLayers();
	const auto found = std::ranges::find_if(
			layers, [&iStep](const auto& iLayer) -> bool { return iLayer->getName() == iStep.renderLayer; });
	const bool exists = found != layers.end();
	if (exists != iStep.renderLayerExists)
		return std::format("line {}: render layer `{}` is {}in the stack", iStep.line, iStep.renderLayer,
						   exists ? "" : "not ");
	if (!exists || iStep.renderLayerAfter.empty())
		return "";
	const std::string previous = found == layers.begin() ? std::string{"(start)"} : (*std::prev(found))->getName();
	return previous == iStep.renderLayerAfter
				   ? ""
				   : std::format("line {}: render layer `{}` comes after `{}`, expected `{}`", iStep.line,
								 iStep.renderLayer, previous, iStep.renderLayerAfter);
}

auto parseExpect(const core::YamlNode& expect, ScenarioStep& oStep) -> std::string {
	if (const auto replay = expect["replay"]; replay) {
		oStep.replay = replay.as<std::string>();
		return oStep.replay == "synced" || oStep.replay == "finished" ? "" : "`replay` is `synced` or `finished`";
	}
	if (const auto asset = expect["asset"]; asset) {
		oStep.asset = asset.as<std::string>();
		oStep.provider = expect["provider"] ? expect["provider"].as<std::string>() : std::string{};
		return oStep.provider.empty() ? "an `asset` expectation needs a `provider` (an extension id or `game`)" : "";
	}
	if (const auto layer = expect["render_layer"]; layer) {
		oStep.renderLayer = layer.as<std::string>();
		if (const auto exists = expect["exists"]; exists)
			oStep.renderLayerExists = exists.as<bool>();
		if (const auto after = expect["after"]; after)
			oStep.renderLayerAfter = after.as<std::string>();
		return "";
	}
	if (const auto hash = expect["world_hash"]; hash) {
		oStep.worldHash = std::stoull(hash.as<std::string>(), nullptr, 0);
		return "";
	}
	if (const auto gameState = expect["gamestate"]; gameState) {
		oStep.gameState = gameState.as<std::string>();
		ScenarioCheck check;
		if (!parseCheck("value", expect, check))
			return "a game-state expectation needs `equals`, `greater` or `less`";
		oStep.checks.push_back(std::move(check));
		return "";
	}
	if (const auto setting = expect["setting"]; setting) {
		oStep.setting = setting.as<std::string>();
		ScenarioCheck check;
		if (!parseCheck("value", expect, check))
			return "a setting expectation needs `equals`, `greater` or `less`";
		oStep.checks.push_back(std::move(check));
		return "";
	}
	if (const auto entity = expect["entity"]; entity)
		oStep.entity = entity.as<std::string>();
	else if (const auto player = expect["player"]; player && player.as<bool>())
		oStep.player = true;
	else
		return "an expectation names an `entity`, the `player`, a `gamestate` key, a `setting`, an `asset` or a "
			   "`render_layer`";
	for (const auto item: expect) {
		const auto field = std::string{item.getKey()};
		if (field == "entity" || field == "player")
			continue;
		ScenarioCheck check;
		if (!parseCheck(field, item, check))
			return std::format("`{}` needs `equals`, `greater` or `less`", field);
		oStep.checks.push_back(std::move(check));
	}
	return oStep.checks.empty() ? "an expectation without any check" : "";
}

auto parseStep(const core::YamlNode& iNode, ScenarioStep& oStep) -> std::string {
	oStep.line = static_cast<int>(iNode.getLine());
	if (const auto frames = iNode["frames"]; frames && !iNode["input"]) {
		oStep.frames = frames.as<uint32_t>();
		return oStep.frames == 0 ? "frames must be positive" : "";
	}
	if (const auto actions = iNode["actions"]; actions)
		return parseActions(actions, oStep);
	if (const auto input = iNode["input"]; input)
		return parseInputStep(input, oStep);
	if (const auto undo = iNode["undo"]; undo) {
		oStep.undo = undo.as<uint32_t>();
		return oStep.undo == 0 ? "undo count must be positive" : "";
	}
	if (const auto redo = iNode["redo"]; redo) {
		oStep.redo = redo.as<uint32_t>();
		return oStep.redo == 0 ? "redo count must be positive" : "";
	}
	if (const auto capture = iNode["capture"]; capture) {
		oStep.capture = capture.as<std::string>();
		return oStep.capture.empty() ? "`capture` names a .png file" : "";
	}
	if (iNode["command"])
		return parseCommand(iNode, oStep);
	if (const auto macro = iNode["macro"]; macro) {
		oStep.macro = macro.as<std::string>();
		return oStep.macro.empty() ? "`macro` names a .owlmacro file" : "";
	}
	const auto expect = iNode["expect"];
	if (!expect || !expect.isMap())
		return "a step is `frames`, `input`, `expect`, `command`, `macro`, `undo` or `redo`";
	return parseExpect(expect, oStep);
}

auto findEntity(const ScenarioStep& iStep, const scene::Scene& iScene) -> scene::Entity {
	if (iStep.player)
		return iScene.getPrimaryPlayer();
	for (const auto view = iScene.view<scene::component::Tag>(); const auto entity: view)
		if (view.get<scene::component::Tag>(entity).tag == iStep.entity)
			return {entity, const_cast<scene::Scene*>(&iScene)};
	return {};
}

auto entityField(const scene::Scene& iScene, const scene::Entity& iEntity, const std::string& iField)
		-> std::optional<double> {
	if (iField == "exists")
		return static_cast<bool>(iEntity) ? 1.0 : 0.0;
	if (!iEntity)
		return std::nullopt;
	if (iField == "volume.smoke") {
		if (!iEntity.hasComponent<scene::component::Volume>())
			return std::nullopt;
		const auto& grid = iEntity.getComponent<scene::component::Volume>().m_runtime.grid;
		return grid ? static_cast<double>(grid->getTotal()) : 0.0;
	}
	if (iField.starts_with("wind.")) {
		// The air felt by the entity: the wind minus its own motion, so a body carried by a turning planet reads the wind.
		const math::vec3f motion = physics::PhysicCommand::getVelocity3D(iEntity);
		const auto wind = physics::PhysicCommand::getWindAt(iScene, iScene.getEntityWorldPosition(iEntity)) -
						  math::vec3d{static_cast<double>(motion.x()), static_cast<double>(motion.y()),
									  static_cast<double>(motion.z())};
		if (iField == "wind.speed")
			return wind.norm();
		if (iField == "wind.x")
			return wind.x();
		if (iField == "wind.y")
			return wind.y();
		return iField == "wind.z" ? std::optional<double>{wind.z()} : std::nullopt;
	}
	const auto world = iScene.getWorldTransform(iEntity);
	const auto axis = [&iField]() -> int {
		if (iField.ends_with(".x"))
			return 0;
		if (iField.ends_with(".y"))
			return 1;
		return iField.ends_with(".z") ? 2 : -1;
	}();
	if (axis < 0)
		return std::nullopt;
	if (iField.starts_with("translation."))
		return static_cast<double>(world.translation()[static_cast<size_t>(axis)]);
	if (iField.starts_with("rotation."))
		return static_cast<double>(world.rotation()[static_cast<size_t>(axis)]);
	if (iField.starts_with("scale."))
		return static_cast<double>(world.scale()[static_cast<size_t>(axis)]);
	return std::nullopt;
}

auto compare(const ScenarioCheck& iCheck, const double iValue) -> bool {
	switch (iCheck.op) {
		case ScenarioCheck::Op::Equals:
			return std::abs(iValue - iCheck.number) <= iCheck.tolerance;
		case ScenarioCheck::Op::Greater:
			return iValue > iCheck.number;
		case ScenarioCheck::Op::Less:
			return iValue < iCheck.number;
	}
	return false;
}

auto opName(const ScenarioCheck::Op iOp) -> std::string_view {
	switch (iOp) {
		case ScenarioCheck::Op::Equals:
			return "equal to";
		case ScenarioCheck::Op::Greater:
			return "greater than";
		case ScenarioCheck::Op::Less:
			return "less than";
	}
	return "";
}


// A game-state or settings value against the one check of the step.
auto checkValue(const ScenarioStep& iStep, const std::string_view iKind, const std::string& iKey,
				const std::optional<scene::GameState::Value>& iValue) -> std::string {
	const auto& check = iStep.checks.front();
	if (!iValue)
		return std::format("line {}: {} `{}` is not set", iStep.line, iKind, iKey);
	if (const auto* text = std::get_if<std::string>(&*iValue); text != nullptr)
		return check.text == *text ? ""
								   : std::format("line {}: {} `{}` is '{}', expected '{}'", iStep.line, iKind, iKey,
												 *text, check.text.value_or(""));
	const double number = std::visit(
			[](const auto& iItem) -> double {
				if constexpr (std::is_same_v<std::decay_t<decltype(iItem)>, std::string>)
					return 0.0;
				else
					return static_cast<double>(iItem);
			},
			*iValue);
	return compare(check, number) ? ""
								  : std::format("line {}: {} `{}` is {}, expected {} {}", iStep.line, iKind, iKey,
												number, opName(check.op), check.number);
}

auto resolveActions(ScenarioStep& ioStep, const input::ActionMap& iMap) -> std::string {
	session::HeldInput held{.keys = std::move(ioStep.keys),
							.mouseButtons = std::move(ioStep.mouseButtons),
							.gamepad = ioStep.gamepad};
	auto error = session::resolveActionHolds(iMap, ioStep.actions, held);
	ioStep.keys = std::move(held.keys);
	ioStep.mouseButtons = std::move(held.mouseButtons);
	ioStep.gamepad = held.gamepad;
	return error;
}
auto loadAssetFolders(const core::YamlNode& iNode, const std::filesystem::path& iFolder,
					  std::vector<std::filesystem::path>& oAssets) -> std::string {
	const auto addFolder = [&](const std::string& iName) -> bool {
		oAssets.push_back(weakly_canonical(iFolder / iName));
		return exists(oAssets.back());
	};
	const bool found = iNode.isSequence() ? std::all_of(iNode.begin(), iNode.end(),
														[&](const core::YamlNode& iItem) -> bool {
															return addFolder(iItem.as<std::string>());
														})
										  : addFolder(iNode.as<std::string>());
	return found ? "" : std::format("assets folder {} not found", oAssets.back().string());
}

auto loadModFolders(const core::YamlNode& iNode, const std::filesystem::path& iFolder,
					std::vector<std::filesystem::path>& oMods) -> std::string {
	std::vector<std::string> mods;
	if (iNode.isSequence())
		for (const auto item: iNode) mods.push_back(item.as<std::string>());
	else
		mods.push_back(iNode.as<std::string>());
	for (const auto& mod: mods) {
		oMods.push_back(weakly_canonical(iFolder / mod));
		if (!exists(oMods.back()))
			return std::format("mod {} not found", oMods.back().string());
	}
	return "";
}

auto loadSteps(const core::YamlNode& iSteps, const input::ActionMap& iActionMap, const std::filesystem::path& iFolder,
			   const bool iHasMods, std::vector<ScenarioStep>& oSteps) -> std::string {
	for (const auto node: iSteps) {
		ScenarioStep step;
		if (const auto error = parseStep(node, step); !error.empty())
			return std::format("line {}: {}", step.line, error);
		if (step.pluginCommand && !iHasMods)
			return std::format("line {}: unknown command `{}`", step.line, step.command);
		if (const auto error = resolveActions(step, iActionMap); !error.empty())
			return std::format("line {}: {}", step.line, error);
		if (!step.macro.empty()) {
			step.macro = weakly_canonical(iFolder / step.macro);
			if (!exists(step.macro))
				return std::format("line {}: macro {} not found", step.line, step.macro.string());
		}
		oSteps.push_back(std::move(step));
	}
	return "";
}
}// namespace

auto ScenarioTest::parseKey(const std::string& iName) -> std::optional<uint16_t> {
	return input::names::parseKey(iName);
}

auto ScenarioTest::parseScenarioBackend(const int iArgc, char** iArgv)
		-> expected<renderer::gpu::RenderAPI::Type, std::string> {
	const std::span args(iArgv, static_cast<size_t>(std::max(iArgc, 0)));
	for (size_t i = 1; i < args.size(); ++i) {
		if (std::string_view{args[i]} != "--backend")
			continue;
		const std::string_view name = i + 1 < args.size() ? std::string_view{args[i + 1]} : std::string_view{};
		if (const auto backend = parseBackend(name); backend)
			return *backend;
		return unexpected<std::string>{std::format("unknown backend '{}' (vulkan, opengl or null)", name)};
	}
	return renderer::gpu::RenderAPI::Type::Null;
}

auto ScenarioTest::load(const std::filesystem::path& iFile, const std::filesystem::path& iCallerDir)
		-> expected<ScenarioTest, std::string> {
	ScenarioTest scenario;
	try {
		const auto rootDocument = core::YamlDocument::fromFile(iFile);
		const auto root = rootDocument->getRoot();
		const auto sceneNode = root["scene"];
		if (!sceneNode)
			return unexpected<std::string>{"no `scene`"};
		scenario.m_scene = weakly_canonical(absolute(iFile).parent_path() / sceneNode.as<std::string>());
		if (!exists(scenario.m_scene))
			return unexpected<std::string>{std::format("scene {} not found", scenario.m_scene.string())};
		const auto folder = absolute(iFile).parent_path();
		if (const auto projectNode = root["project"]; projectNode) {
			scenario.m_project = weakly_canonical(folder / projectNode.as<std::string>());
			if (!exists(scenario.m_project / "owl_project.yml"))
				return unexpected<std::string>{std::format("project {} not found", scenario.m_project.string())};
		} else {
			scenario.m_project = session::findProjectDirectory(scenario.m_scene);
		}
		if (const auto assetsNode = root["assets"]; assetsNode)
			if (auto error = loadAssetFolders(assetsNode, folder, scenario.m_assets); !error.empty())
				return unexpected<std::string>{std::move(error)};
		if (const auto modsNode = root["mods"]; modsNode)
			if (auto error = loadModFolders(modsNode, folder, scenario.m_mods); !error.empty())
				return unexpected<std::string>{std::move(error)};
		if (const auto replayNode = root["replay"]; replayNode) {
			auto replay = scene::Replay::loadFile(weakly_canonical(folder / replayNode.as<std::string>()));
			if (!replay)
				return unexpected<std::string>{replay.error()};
			scenario.mp_replay = mkShared<const scene::Replay>(std::move(*replay));
		}
		// The visual scripts built as Play in Owl Nest builds them, with the probes of the wire values.
		if (const auto debugNode = root["debug_scripts"]; debugNode && debugNode.as<bool>())
			script::ScriptDebugger::setEnabled(true);
		const double stepMs = root["timestep_ms"] ? root["timestep_ms"].as<double>() : 1000.0 / 60.0;
		scenario.m_step.forceUpdate(std::chrono::duration_cast<core::Timestep::duration>(
				std::chrono::duration<double, std::milli>{stepMs}));
		const auto steps = root["steps"];
		auto actionMap = input::ActionMap{}.withDefaults();
		if (!scenario.m_project.empty() && exists(scenario.m_project / input::ActionMap::fileName)) {
			auto projectMap = input::ActionMap::loadFile(scenario.m_project / input::ActionMap::fileName);
			if (!projectMap)
				return unexpected<std::string>{projectMap.error()};
			actionMap = projectMap->withDefaults();
		}
		if (!steps || !steps.isSequence() || steps.size() == 0)
			return unexpected<std::string>{"no `steps`"};
		if (auto error = loadSteps(steps, actionMap, folder, !scenario.m_mods.empty(), scenario.m_steps);
			!error.empty())
			return unexpected<std::string>{std::move(error)};
		for (auto& step: scenario.m_steps)
			if (!step.capture.empty())
				step.capture = absolute(iCallerDir / step.capture).lexically_normal();
	} catch (const std::exception& iEx) { return unexpected<std::string>{iEx.what()}; }
	return scenario;
}

void ScenarioTest::loadPlugins() {
	if (!app::Application::instanced())
		return;
	if (!mp_plugins)
		mp_plugins = mkUniq<session::PluginHost>(m_commands);
	std::ignore = mp_plugins->load(app::Application::get().getExtensions());
}

auto ScenarioTest::runStep(const ScenarioStep& iStep, const shared<scene::Scene>& iScene, const CaptureSink& iCapture)
		-> std::string {
	for (uint32_t i = 0; i < iStep.undo; ++i) {
		if (!m_undo->canUndo())
			return std::format("line {}: nothing left to undo", iStep.line);
		m_undo->undo(*iScene);
	}
	for (uint32_t i = 0; i < iStep.redo; ++i) {
		if (!m_undo->canRedo())
			return std::format("line {}: nothing left to redo", iStep.line);
		m_undo->redo(*iScene);
	}
	if (iStep.undo > 0 || iStep.redo > 0)
		return "";
	if (!iStep.capture.empty()) {
		if (!iCapture)
			return std::format("line {}: no renderer to capture with", iStep.line);
		if (const auto failure = iCapture(iStep.capture); !failure.empty())
			return std::format("line {}: {}", iStep.line, failure);
		return "";
	}
	if (!iStep.macro.empty()) {
		const auto macro = commands::Macro::load(iStep.macro);
		if (!macro)
			return std::format("line {}: {}", iStep.line, macro.error().message);
		const commands::CommandContext context{.scene = iScene,
											   .undo = m_undo.get(),
											   .playing = false,
											   .source = commands::CommandSource::Scenario};
		if (const auto report =
					macro->replay(m_commands, context, std::format("Macro {}", iStep.macro.filename().string()));
			!report)
			return std::format("line {}: macro {}: {}", iStep.line, iStep.macro.filename().string(),
							   report.error().message);
		return "";
	}
	if (!iStep.command.empty()) {
		auto args = iStep.args;
		if (iStep.pluginCommand) {
			const auto* spec = m_commands.find(iStep.command);
			if (spec == nullptr)
				return std::format("line {}: unknown command `{}`", iStep.line, iStep.command);
			for (const auto& [key, text]: iStep.pluginArgs) {
				const auto arg = std::ranges::find(spec->args, key, &commands::ArgSpec::name);
				const auto value =
						arg != spec->args.end() ? commands::CommandRegistry::parseArg(arg->type, text) : std::nullopt;
				if (!value)
					return std::format("line {}: `{}` has no argument `{}` of that type", iStep.line, iStep.command,
									   key);
				args.set(key, *value);
			}
		}
		if (const auto result = m_commands.execute(iStep.command, args, iScene, *m_undo); !result)
			return std::format("line {}: {}", iStep.line, result.error().message);
		return "";
	}
	return check(iStep, *iScene);
}

auto ScenarioTest::check(const ScenarioStep& iStep, const scene::Scene& iScene) -> std::string {
	if (!iStep.replay.empty()) {
		const auto& progress = iScene.getReplayProgress();
		if (progress.frameCount == 0)
			return std::format("line {}: the scene replays nothing", iStep.line);
		if (progress.divergedFrame.has_value())
			return std::format("line {}: the replay diverges at frame {}", iStep.line, *progress.divergedFrame);
		if (iStep.replay == "finished" && !progress.finished)
			return std::format("line {}: the replay is at frame {} of {}", iStep.line, progress.frame,
							   progress.frameCount);
		return "";
	}
	if (!iStep.asset.empty()) {
		const auto* pack = app::Application::instanced()
								   ? app::Application::get().getExtensions().findProvider(iStep.asset)
								   : nullptr;
		const std::string provider = pack != nullptr ? pack->getManifest().id : std::string{"game"};
		return provider == iStep.provider ? ""
										  : std::format("line {}: asset `{}` comes from `{}`, expected `{}`",
														iStep.line, iStep.asset, provider, iStep.provider);
	}
	if (!iStep.renderLayer.empty())
		return checkRenderLayer(iStep);
	if (iStep.worldHash.has_value()) {
		if (const uint64_t hash = scene::computeWorldHash(iScene); hash != *iStep.worldHash)
			return std::format("line {}: world hash is {:#018x}, expected {:#018x}", iStep.line, hash,
							   *iStep.worldHash);
		return "";
	}
	if (!iStep.gameState.empty())
		return checkValue(iStep, "game-state", iStep.gameState, iScene.getGameState().get(iStep.gameState));
	if (!iStep.setting.empty()) {
		auto* context = iScene.getEngineContext();
		return checkValue(iStep, "setting", iStep.setting,
						  context != nullptr ? context->getSettings().get(iStep.setting) : std::nullopt);
	}
	const auto entity = findEntity(iStep, iScene);
	const std::string who = iStep.player ? std::string{"the player"} : std::format("`{}`", iStep.entity);
	for (const auto& check: iStep.checks) {
		const auto value = entityField(iScene, entity, check.field);
		if (!value)
			return entity || check.field == "exists"
						   ? std::format("line {}: unknown field `{}`", iStep.line, check.field)
						   : std::format("line {}: {} not found", iStep.line, who);
		if (!compare(check, *value))
			return std::format("line {}: {} {} is {}, expected {} {}", iStep.line, who, check.field, *value,
							   opName(check.op), check.number);
	}
	return "";
}

auto ScenarioTest::beginFrame(const shared<scene::Scene>& iScene, const CaptureSink& iCapture) -> bool {
	if (m_framesLeft > 0) {
		--m_framesLeft;
		if (m_framesLeft > 0) {
			appInput().injectWheel(m_steps[m_index].wheel);
			return false;
		}
		++m_index;
	}
	while (m_index < m_steps.size() && m_steps[m_index].frames == 0) {
		const auto& step = m_steps[m_index];
		++m_checks;
		if (const auto failure = runStep(step, iScene, iCapture); !failure.empty()) {
			++m_failures;
			OWL_ERROR("Scenario: Step failed, {}.", failure)
		}
		++m_index;
	}
	appInput().resetInjection();
	if (m_index >= m_steps.size())
		return true;
	const auto& step = m_steps[m_index];
	std::array<std::optional<math::vec2>, input::g_TouchCount> origins{};
	for (const auto& touch: step.touches) {
		origins[touch.slot] = m_touchOrigins[touch.slot].value_or(touch.position);
		appInput().injectTouch(touch.slot, *origins[touch.slot]);
	}
	m_touchOrigins = origins;
	session::injectHeldInput({.keys = step.keys,
							  .mouseButtons = step.mouseButtons,
							  .gamepad = step.gamepad,
							  .joystick = step.joystick,
							  .touches = step.touches});
	if (step.mousePos)
		appInput().injectMousePos(*step.mousePos);
	appInput().injectWheel(step.wheel);
	if (!step.text.empty())
		appInput().addText(step.text);
	m_framesLeft = step.frames;
	return false;
}

}// namespace owl::nest::runner
