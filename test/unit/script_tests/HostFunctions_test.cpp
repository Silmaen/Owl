/**
 * @file HostFunctions_test.cpp
 * @author Silmaen
 * @date 20/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Scene.h>
#include <script/ScriptEngine.h>
#include <script/ScriptInstance.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace owl;
using namespace owl::script;

namespace {

class HostFunctionsTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		ScriptEngine::clearHostFunctions();
		m_scene = mkShared<scene::Scene>();
	}

	void TearDown() override {
		ScriptEngine::clearHostFunctions();
		core::Log::invalidate();
	}

	[[nodiscard]] auto run(const std::string& iSource) const -> shared<ScriptInstance> {
		auto instance = mkShared<ScriptInstance>();
		instance->setScene(m_scene.get());
		const std::vector<uint8_t> data{iSource.begin(), iSource.end()};
		EXPECT_TRUE(instance->createFromBuffer(data, "host_test", 1));
		instance->onCreate();
		return instance;
	}

	shared<scene::Scene> m_scene;
};

}// namespace

TEST_F(HostFunctionsTest, ARegisteredFunctionIsCallableFromAScript) {
	ScriptEngine::registerHostFunction("game_price", [](const std::map<std::string, HostValue>& iArgs) -> HostResult {
		const auto count = std::get<int64_t>(iArgs.at("count"));
		return {.ok = true, .error = {}, .fields = {{"total", count * 3}, {"label", std::string{"gold"}}}};
	});
	const auto instance = run("function on_create()\n"
							  "  local r = game_price{count = 4}\n"
							  "  total = r.total\n"
							  "  label = r.label\n"
							  "end\n");
	EXPECT_EQ(instance->getPropertyInt("total").value_or(0), 12);
	EXPECT_EQ(instance->getPropertyString("label").value_or(""), "gold");
}

TEST_F(HostFunctionsTest, ADottedPathCreatesNestedTables) {
	ScriptEngine::registerHostFunction("game.economy.price", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"value", 7.5}}};
	});
	ScriptEngine::registerHostFunction("game.economy.rate", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"value", true}}};
	});
	const auto instance = run("function on_create()\n"
							  "  value = game.economy.price{}.value\n"
							  "  flag = game.economy.rate{}.value\n"
							  "end\n");
	EXPECT_NEAR(instance->getPropertyFloat("value").value_or(0.f), 7.5f, 1e-4f);
	EXPECT_TRUE(instance->getPropertyBool("flag").value_or(false));
}

TEST_F(HostFunctionsTest, TheFunctionSurvivesANewState) {
	ScriptEngine::registerHostFunction("ping", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"n", int64_t{1}}}};
	});
	for (int reload = 0; reload < 2; ++reload) {
		const auto instance = run("function on_create()\n  n = ping{}.n\nend\n");
		EXPECT_EQ(instance->getPropertyInt("n").value_or(0), 1);
	}
}

TEST_F(HostFunctionsTest, AFailureBecomesALuaError) {
	ScriptEngine::registerHostFunction("fail", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = false, .error = "nope", .fields = {}};
	});
	const auto instance = run("function on_create()\n"
							  "  local ok = pcall(fail, {})\n"
							  "  caught = not ok\n"
							  "end\n");
	EXPECT_TRUE(instance->getPropertyBool("caught").value_or(false));
}

TEST_F(HostFunctionsTest, ARegisteredPathReplacesTheFunction) {
	ScriptEngine::registerHostFunction("v", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"n", int64_t{1}}}};
	});
	ScriptEngine::registerHostFunction("v", [](const std::map<std::string, HostValue>&) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"n", int64_t{2}}}};
	});
	const auto instance = run("function on_create()\n  n = v{}.n\nend\n");
	EXPECT_EQ(instance->getPropertyInt("n").value_or(0), 2);
}

TEST_F(HostFunctionsTest, ABufferIsReadAndWrittenInPlace) {
	ScriptEngine::registerHostFunction("game.scale", [](const std::map<std::string, HostValue>& iArgs) -> HostResult {
		const auto values = asBufferSpan<double>(iArgs.at("values"));
		if (!values)
			return {.ok = false, .error = "not a buffer of doubles", .fields = {}};
		for (auto& value: *values) value *= 2.0;
		return {.ok = true, .error = {}, .fields = {}};
	});
	const auto instance = run("function on_create()\n"
							  "  local b = buffer.create(16)\n"
							  "  buffer.writef64(b, 0, 1.5)\n"
							  "  buffer.writef64(b, 8, 4.0)\n"
							  "  game.scale{values = b}\n"
							  "  first = buffer.readf64(b, 0)\n"
							  "  second = buffer.readf64(b, 8)\n"
							  "end\n");
	EXPECT_NEAR(instance->getPropertyFloat("first").value_or(0.f), 3.f, 1e-4f);
	EXPECT_NEAR(instance->getPropertyFloat("second").value_or(0.f), 8.f, 1e-4f);
}

TEST_F(HostFunctionsTest, AWrongBufferSizeIsALuaError) {
	ScriptEngine::registerHostFunction("game.sum", [](const std::map<std::string, HostValue>& iArgs) -> HostResult {
		const auto values = asBufferSpan<double>(iArgs.at("values"));
		if (!values)
			return {.ok = false, .error = "values must hold doubles", .fields = {}};
		return {.ok = true, .error = {}, .fields = {{"n", static_cast<int64_t>(values->size())}}};
	});
	const auto instance = run("function on_create()\n"
							  "  local ok, err = pcall(game.sum, {values = buffer.create(12)})\n"
							  "  caught = not ok\n"
							  "  message = err\n"
							  "end\n");
	EXPECT_TRUE(instance->getPropertyBool("caught").value_or(false));
	EXPECT_NE(instance->getPropertyString("message").value_or("").find("values must hold doubles"), std::string::npos);
}

TEST_F(HostFunctionsTest, AReturnedBufferIsACopy) {
	ScriptEngine::registerHostFunction("game.echo", [](const std::map<std::string, HostValue>& iArgs) -> HostResult {
		return {.ok = true, .error = {}, .fields = {{"data", iArgs.at("data")}}};
	});
	const auto instance = run("function on_create()\n"
							  "  local b = buffer.create(4)\n"
							  "  buffer.writeu8(b, 0, 7)\n"
							  "  local copy = game.echo{data = b}.data\n"
							  "  buffer.writeu8(b, 0, 9)\n"
							  "  kept = buffer.readu8(copy, 0)\n"
							  "end\n");
	EXPECT_EQ(instance->getPropertyInt("kept").value_or(0), 7);
}

namespace {

// The signature of `game.price`: a required count, an optional label, one returned total.
auto priceSignature() -> HostSignature {
	return {.description = "Price of some items.",
			.params = {{.name = "count", .type = HostType::Integer, .optional = false, .description = "How many."},
					   {.name = "label", .type = HostType::String, .optional = true, .description = ""}},
			.returns = {{.name = "total", .type = HostType::Integer, .optional = false, .description = "The price."}}};
}

}// namespace

TEST_F(HostFunctionsTest, ADeclaredFunctionLeavesAnOptionalParameterOut) {
	ScriptEngine::registerHostFunction(
			"game.price",
			[](const std::map<std::string, HostValue>& iArgs) -> HostResult {
				return {.ok = true, .error = {}, .fields = {{"total", std::get<int64_t>(iArgs.at("count")) * 3}}};
			},
			priceSignature());
	const auto instance = run("function on_create()\n  total = game.price{count = 2}.total\nend\n");
	EXPECT_EQ(instance->getPropertyInt("total").value_or(0), 6);
}

TEST_F(HostFunctionsTest, ADeclaredFunctionRefusesAMissingRequiredParameter) {
	ScriptEngine::registerHostFunction(
			"game.price", [](const std::map<std::string, HostValue>&) -> HostResult { return {}; }, priceSignature());
	const auto instance = run("function on_create()\n"
							  "  local ok, err = pcall(game.price, {label = 'gold'})\n"
							  "  message = err\n"
							  "end\n");
	EXPECT_NE(
			instance->getPropertyString("message").value_or("").find("game.price: missing required parameter 'count'"),
			std::string::npos);
}

TEST_F(HostFunctionsTest, ADeclaredFunctionRefusesAWrongTypeNamingTheParameter) {
	ScriptEngine::registerHostFunction(
			"game.price", [](const std::map<std::string, HostValue>&) -> HostResult { return {}; }, priceSignature());
	const auto instance = run("function on_create()\n"
							  "  local ok, err = pcall(game.price, {count = 'four'})\n"
							  "  message = err\n"
							  "end\n");
	EXPECT_NE(instance->getPropertyString("message").value_or("").find(
					  "game.price: parameter 'count' has type string, expected integer"),
			  std::string::npos);
}

TEST_F(HostFunctionsTest, ADeclaredFunctionRefusesAnUnknownParameter) {
	ScriptEngine::registerHostFunction(
			"game.price", [](const std::map<std::string, HostValue>&) -> HostResult { return {}; }, priceSignature());
	const auto instance = run("function on_create()\n"
							  "  local ok, err = pcall(game.price, {count = 1, cuont = 2})\n"
							  "  message = err\n"
							  "end\n");
	EXPECT_NE(instance->getPropertyString("message").value_or("").find("game.price: unknown parameter 'cuont'"),
			  std::string::npos);
}

TEST_F(HostFunctionsTest, ADeclaredFloatBufferIsCheckedAndWrittenInPlace) {
	HostSignature signature{.description = "Fill a buffer of floats.",
							.params = {{.name = "values",
										.type = HostType::FloatBuffer,
										.optional = false,
										.description = "The floats to write."}},
							.returns = {}};
	ScriptEngine::registerHostFunction(
			"game.fill",
			[](const std::map<std::string, HostValue>& iArgs) -> HostResult {
				const auto values = asBufferSpan<float>(iArgs.at("values"));
				if (values)
					for (size_t i = 0; i < values->size(); ++i) (*values)[i] = static_cast<float>(i + 1);
				return {.ok = true, .error = {}, .fields = {}};
			},
			std::move(signature));
	const auto instance = run("function on_create()\n"
							  "  local b = buffer.create(8)\n"
							  "  game.fill{values = b}\n"
							  "  second = buffer.readf32(b, 4)\n"
							  "  local ok, err = pcall(game.fill, {values = buffer.create(6)})\n"
							  "  message = err\n"
							  "end\n");
	EXPECT_NEAR(instance->getPropertyFloat("second").value_or(0.f), 2.f, 1e-6f);
	EXPECT_NE(instance->getPropertyString("message").value_or("").find(
					  "game.fill: parameter 'values' must hold whole 4-byte values, got a buffer of 6 bytes"),
			  std::string::npos);
}

TEST_F(HostFunctionsTest, TheReferenceListsTheDeclaredFunctionsOnly) {
	ScriptEngine::registerHostFunction(
			"game.price", [](const std::map<std::string, HostValue>&) -> HostResult { return {}; }, priceSignature());
	ScriptEngine::registerHostFunction("ping",
									   [](const std::map<std::string, HostValue>&) -> HostResult { return {}; });
	const auto reference = ScriptEngine::generateHostReference();
	EXPECT_NE(reference.find("`game.price(count: integer, [label: string])`"), std::string::npos);
	EXPECT_NE(reference.find("`total: integer`"), std::string::npos);
	EXPECT_NE(reference.find("Price of some items. `count`: How many. "), std::string::npos);
	EXPECT_EQ(reference.find("ping"), std::string::npos);
}
