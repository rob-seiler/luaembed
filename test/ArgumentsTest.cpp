#include <gtest/gtest.h>

#include <luaembed/Bind.hpp>
#include <luaembed/RawStack.hpp>
#include <luaembed/State.hpp>

#include "TestSupport.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Lua::Arguments: any number of arguments in bound functions.

namespace Lua {
namespace {

using Status = LuaError::Status;

struct Point {
	int x = 0;
	explicit Point(int value) : x(value) {}
	int addAll(int factor, Arguments args) {
		for (int i = 1; i <= args.size(); ++i) x += factor * args.get<int>(i);
		return x;
	}
	static int count(const Arguments& args) { return args.size(); }
};

int freeCount(int, Arguments rest) { return rest.size(); }

struct ArgumentsTest : ::testing::Test {
	State lua{State::LibBase | State::LibCoroutine};
	MemoryLogger& log = lua.diagnostics.installLogger<MemoryLogger>();

	void run(const char* src) {
		ASSERT_EQ(lua.loadAndExecuteScript(src), Status::Ok)
			<< (log.entries().empty() ? std::string{} : log.entries().back().message.raw());
	}
	std::string fails(const char* src) {
		EXPECT_EQ(lua.loadAndExecuteScript(src), Status::RuntimeError);
		return log.entries().empty() ? std::string{} : log.entries().back().message.raw();
	}
	void bindSum() {
		lua.binding.function("sum", [](Arguments args) {
			double total = 0;
			for (int i = 1; i <= args.size(); ++i) total += args.get<double>(i);
			return total;
		});
	}
};

bool contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

TEST_F(ArgumentsTest, TakesAnyNumber) {
	bindSum();
	run("a = sum(); b = sum(1); c = sum(1, 2, 3.5)");
	EXPECT_EQ(readVar<double>(lua, "a"), 0.0);
	EXPECT_EQ(readVar<double>(lua, "b"), 1.0);
	EXPECT_EQ(readVar<double>(lua, "c"), 6.5);
}

TEST_F(ArgumentsTest, TakesManyArguments) {
	bindSum();
	run("local function rep(n) if n == 0 then return end return 1, rep(n - 1) end\n"
	    "a = sum(rep(150))");
	EXPECT_EQ(readVar<double>(lua, "a"), 150.0);
}

TEST_F(ArgumentsTest, TakesWhatFixedParametersLeave) {
	std::string prefix;
	std::vector<int> rest;
	lua.binding.function("f", [&](const std::string& p, Arguments args) {
		prefix = p;
		rest.clear();
		for (int i = 1; i <= args.size(); ++i) rest.push_back(args.get<int>(i));
	});
	run("f('x', 7, 8)");
	EXPECT_EQ(prefix, "x");
	EXPECT_EQ(rest, (std::vector<int>{7, 8}));
	run("f('y')");
	EXPECT_TRUE(rest.empty());
	EXPECT_TRUE(contains(fails("f()"), "bad argument #1 to 'f' (string expected, got no value)"));
}

TEST_F(ArgumentsTest, NoArgumentAfterMissingFixedOnes) {
	int size = -1;
	lua.binding.function("f", [&](std::optional<int>, std::optional<int>, Arguments args) { size = args.size(); });
	run("f()");
	EXPECT_EQ(size, 0);
	run("f(1, nil, nil)");
	EXPECT_EQ(size, 1); // a nil passed counts
}

TEST_F(ArgumentsTest, ErrorsNameThePositionInTheCall) {
	bindSum();
	EXPECT_TRUE(contains(fails("sum(1, 'x')"), "bad argument #2 to 'sum' (number expected, got string)"));
	lua.binding.function("g", [](int, Arguments args) { return args.get<int>(2); });
	EXPECT_TRUE(contains(fails("g(1, 2, {})"), "bad argument #3 to 'g' (number expected, got table)"));
	EXPECT_TRUE(contains(fails("g(1, 2)"), "bad argument #3 to 'g' (number expected, got no value)"));
}

TEST_F(ArgumentsTest, MissingOneIsEmptyOptionalOrNil) {
	lua.binding.function("f", [](Arguments args) {
		return !args.get<std::optional<int>>(2).has_value() && args[2].isNil();
	});
	run("a = f(1); b = f(1, 2)");
	EXPECT_TRUE(readVar<bool>(lua, "a"));
	EXPECT_FALSE(readVar<bool>(lua, "b"));
}

TEST_F(ArgumentsTest, IndexBelowOneIsAnError) {
	lua.binding.function("f", [](Arguments args) { return args.get<int>(0); });
	EXPECT_TRUE(contains(fails("f(1)"), "arguments count from 1"));
}

TEST_F(ArgumentsTest, OwnStackValuesAreNoArguments) {
	lua.binding.function("f", [this](Arguments args) {
		RawStack(lua).push(42);
		return args.get<int>(2);
	});
	EXPECT_TRUE(contains(fails("f(1)"), "no such argument"));
}

TEST_F(ArgumentsTest, IteratesOverAnyValues) {
	std::string text;
	std::vector<LuaRef> kept;
	lua.binding.function("f", [&](Arguments args) {
		for (const LuaRef& value : args) {
			text += value.toString() + ";";
			kept.push_back(value);
		}
	});
	run("f(1, 'two', nil, true)");
	EXPECT_EQ(text, "1;two;nil;true;");
	ASSERT_EQ(kept.size(), 4u); // refs outlive the call
	EXPECT_EQ(kept[1].get<std::string>(), "two");
}

TEST_F(ArgumentsTest, ReadsEveryParameterType) {
	lua.binding.type<Point>("Point").constructor<int>();
	lua.binding.function("f", [](Arguments args) {
		args.get<Point&>(1).x += 1;
		const auto text = args.get<std::string_view>(2);
		const auto either = args.get<std::variant<int, std::string>>(3);
		return args.get<Point*>(1)->x + static_cast<int>(text.size()) + std::get<int>(either);
	});
	run("a = f(Point(10), 'abc', 5)");
	EXPECT_EQ(readVar<int>(lua, "a"), 19);
	const std::string message = fails("f(1)");
	EXPECT_TRUE(contains(message, "bad argument #1 to 'f'") && contains(message, "Point expected, got number")) << message;
}

TEST_F(ArgumentsTest, InMethodsStaticAndFreeFunctions) {
	auto mt = lua.binding.type<Point>("Point");
	mt.constructor<int>();
	mt.method<&Point::addAll>("addAll");
	mt.staticFunction<&Point::count>("count");
	lua.binding.function<&freeCount>("freeCount");
	run("a = Point(1):addAll(10, 2, 3); b = Point.count(1, nil, nil); c = freeCount(1, 2, 3)");
	EXPECT_EQ(readVar<int>(lua, "a"), 51);
	EXPECT_EQ(readVar<int>(lua, "b"), 3);
	EXPECT_EQ(readVar<int>(lua, "c"), 2);
	EXPECT_TRUE(contains(fails("Point(1):addAll(1, 'x')"), "number expected, got string"));
}

TEST_F(ArgumentsTest, InsideACoroutine) {
	bindSum();
	run("a = coroutine.wrap(function(...) return sum(...) end)(1, 2, 3)");
	EXPECT_EQ(readVar<double>(lua, "a"), 6.0);
}

// Overloads: a variadic candidate comes last, as C++'s `...`.
std::string none() { return "none"; }
std::string one(int) { return "int"; }
std::string any(const LuaRef&) { return "any"; }
std::string rest(Arguments) { return "rest"; }
std::string intRest(int, Arguments) { return "int, rest"; }

TEST_F(ArgumentsTest, OverloadsPreferFixedParameters) {
	lua.binding.function<&none, &one, &rest>("f");
	run("a = f(); b = f(1); c = f('x'); d = f(1, 2, 3, 4)");
	EXPECT_EQ(readVar<std::string>(lua, "a"), "none");
	EXPECT_EQ(readVar<std::string>(lua, "b"), "int");
	EXPECT_EQ(readVar<std::string>(lua, "c"), "rest");
	EXPECT_EQ(readVar<std::string>(lua, "d"), "rest");

	lua.binding.function<&any, &rest>("g");
	run("a = g('x'); b = g('x', 'y')");
	EXPECT_EQ(readVar<std::string>(lua, "a"), "any");
	EXPECT_EQ(readVar<std::string>(lua, "b"), "rest");

	lua.binding.function<&rest, &intRest, &one>("h");
	run("a = h(1); b = h(1, 2, 3); c = h('x', 2)");
	EXPECT_EQ(readVar<std::string>(lua, "a"), "int");
	EXPECT_EQ(readVar<std::string>(lua, "b"), "int, rest");
	EXPECT_EQ(readVar<std::string>(lua, "c"), "rest");
}

TEST_F(ArgumentsTest, OverloadErrorShowsDots) {
	lua.binding.function<&none, &intRest>("f");
	EXPECT_TRUE(contains(fails("f('x')"), "candidates: f(), f(integer, ...)"));
}

} // namespace
} // namespace Lua
