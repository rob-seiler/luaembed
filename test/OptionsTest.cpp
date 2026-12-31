#include <gtest/gtest.h>

#include <luaembed/RawStack.hpp>
#include <luaembed/State.hpp>
#include <luaembed/Bind.hpp>
#include <luaembed/Options.hpp>

#include "TestSupport.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

// Lua::Options: option table arguments with defaults and uniform errors.

namespace Lua {
namespace {

static_assert(!std::is_constructible_v<Options, lua_State*, int>);

using Status = LuaError::Status;

std::string lastMessage(MemoryLogger& log) {
	return log.entries().empty() ? std::string{} : log.entries().back().message.raw();
}

struct Move {
	double velocity = 0;
	std::string mode;
	std::optional<int> id;
};

struct OptionsTest : ::testing::Test {
	State lua{State::LibBase | State::LibString};
	MemoryLogger& log = lua.diagnostics.installLogger<MemoryLogger>();
	Move last;
	int topInside = -1;

	OptionsTest() {
		lua.binding.function("moveTo", [this](LuaRef, LuaRef, Options opts) {
			const int top = RawStack(lua).size();
			last.velocity = opts.get("velocity", 1.0);
			last.mode = opts.get<std::string>("mode", "linear");
			last.id = opts.get<std::optional<int>>("id");
			topInside = RawStack(lua).size() - top; // reads leave the stack as they found it
		});
		lua.binding.function("needsMode", [](Options opts) { return opts.get<std::string>("mode"); });
	}

	void run(const char* src) { ASSERT_EQ(lua.loadAndExecuteScript(src), Status::Ok) << lastMessage(log); }
	std::string fails(const char* src) {
		EXPECT_EQ(lua.loadAndExecuteScript(src), Status::RuntimeError);
		return lastMessage(log);
	}
};

TEST_F(OptionsTest, ReadsGivenOptions) {
	run("moveTo(1, 2, { velocity = 0.5, mode = 'joint', id = 7 })");
	EXPECT_DOUBLE_EQ(last.velocity, 0.5);
	EXPECT_EQ(last.mode, "joint");
	EXPECT_EQ(last.id, 7);
	EXPECT_EQ(topInside, 0);
}

TEST_F(OptionsTest, MissingOptionsTakeTheirDefaults) {
	run("moveTo(1, 2, {})");
	EXPECT_DOUBLE_EQ(last.velocity, 1.0);
	EXPECT_EQ(last.mode, "linear");
	EXPECT_FALSE(last.id.has_value());
	run("moveTo(1, 2, { velocity = 3 })");
	EXPECT_DOUBLE_EQ(last.velocity, 3.0);
	EXPECT_EQ(last.mode, "linear");
}

TEST_F(OptionsTest, NoTableMeansNoOptions) {
	run("moveTo(1, 2)");
	EXPECT_DOUBLE_EQ(last.velocity, 1.0);
	run("moveTo(1, 2, nil)");
	EXPECT_EQ(last.mode, "linear");
	EXPECT_EQ(topInside, 0);
}

TEST_F(OptionsTest, WrongTypeIsAnErrorNotTheDefault) {
	const std::string message = fails("moveTo(1, 2, { velocity = 'fast' })");
	EXPECT_NE(message.find(":1: bad option 'velocity' to 'moveTo' (number expected, got string)"),
	          std::string::npos)
		<< message;
}

TEST_F(OptionsTest, ConvertsLikeAnArgument) {
	const std::string message = fails("moveTo(1, 2, { id = 2.5 })");
	EXPECT_NE(message.find("bad option 'id' to 'moveTo' (number has no integer representation)"),
	          std::string::npos)
		<< message;
	run("moveTo(1, 2, { id = 3.0 })");
	EXPECT_EQ(last.id, 3);
}

TEST_F(OptionsTest, RequiredOptionMissing) {
	EXPECT_NE(fails("needsMode({})").find("bad option 'mode' to 'needsMode' (string expected, got nil)"),
	          std::string::npos)
		<< lastMessage(log);
	EXPECT_NE(fails("needsMode()").find("bad option 'mode' to 'needsMode' (string expected, got nil)"),
	          std::string::npos)
		<< lastMessage(log);
}

TEST_F(OptionsTest, NonTableArgumentIsABadArgument) {
	const std::string message = fails("moveTo(1, 2, 5)");
	EXPECT_NE(message.find("bad argument #3 to 'moveTo' (table expected, got number)"), std::string::npos)
		<< message;
}

TEST_F(OptionsTest, ScriptCanCatchTheError) {
	run(R"(
		local ok, err = pcall(moveTo, 1, 2, { velocity = true })
		assert(not ok and err:find("bad option 'velocity'", 1, true), err)
	)");
}

TEST_F(OptionsTest, ReadsRaw) {
	run("moveTo(1, 2, setmetatable({}, { __index = { velocity = 9 } }))");
	EXPECT_DOUBLE_EQ(last.velocity, 1.0);
}

TEST_F(OptionsTest, BorrowedStringsLiveForTheCall) {
	std::string seen;
	lua.binding.function("label", [&seen](Options opts) {
		const std::string_view text = opts.get<std::string_view>("text");
		const char* fallback = opts.get("other", "none");
		seen = std::string(text) + "/" + fallback;
	});
	run("label({ text = 'hello' })");
	EXPECT_EQ(seen, "hello/none");
}

// A function written against the C API reads it from the stack.
int reach(lua_State* L) {
	RawStack stack(L);
	const Options opts = stack.get<Options>(2);
	return stack.push(stack.get<double>(1) * opts.get("scale", 1.0));
}

TEST_F(OptionsTest, InANativeFunction) {
	lua.registerNativeFunction<&reach>("reach");
	run("assert(reach(3, { scale = 2 }) == 6 and reach(3) == 3)");
	EXPECT_NE(fails("reach(3, 4)").find("bad argument #2 to 'reach' (table expected, got number)"),
	          std::string::npos)
		<< lastMessage(log);
}

// Behind std::optional, and among the arguments of Lua::Arguments.
TEST_F(OptionsTest, InsideOtherParameters) {
	lua.binding.function("scaled", [](std::optional<Options> opts) {
		return opts ? opts->get("scale", 1.0) : -1.0;
	});
	run("assert(scaled({ scale = 2 }) == 2 and scaled() == -1)");
	lua.binding.function("last", [](Arguments args) {
		return args.get<Options>(args.size()).get("scale", 1.0);
	});
	run("assert(last(1, 2, { scale = 4 }) == 4)");
}

struct Robot {
	double speed = 0;
	void configure(int axis, Options opts) { speed = axis * opts.get("speed", 2.0); }
};

TEST_F(OptionsTest, ParameterOfABoundMethod) {
	auto mt = lua.binding.type<Robot>("Robot");
	mt.method<&Robot::configure>("configure");
	Robot robot;
	lua.variables.write("robot", std::ref(robot));
	run("robot:configure(3, { speed = 1.5 })");
	EXPECT_DOUBLE_EQ(robot.speed, 4.5);
	run("robot:configure(2)");
	EXPECT_DOUBLE_EQ(robot.speed, 4.0);
	const std::string message = fails("robot:configure(1, { speed = 'x' })");
	EXPECT_NE(message.find("bad option 'speed' to 'configure' (number expected, got string)"),
	          std::string::npos)
		<< message;
	EXPECT_NE(fails("robot:configure(1, 'x')").find("table expected, got string"), std::string::npos)
		<< lastMessage(log);
}

} // namespace
} // namespace Lua
