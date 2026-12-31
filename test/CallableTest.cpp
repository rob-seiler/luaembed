#include <gtest/gtest.h>

#include <luaembed/Bind.hpp>
#include <luaembed/RawStack.hpp>
#include <luaembed/State.hpp>

#include "TestSupport.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

// binding.function: globals, lambdas, std::function and other callable objects.

namespace callable_test {

int doubled(int x) { return x * 2; }
int tripled(int x) noexcept { return x * 3; }
int length(const std::string& s) { return static_cast<int>(s.size()); }

struct Counter {
	int count = 0;
	int next() noexcept { return ++count; }
	int value() const noexcept { return count; }
};

struct Accumulator {
	double sum = 0.0;
	double operator()(double x) { return sum += x; }
};

// Counts live copies, to see when Lua destroys a callable.
struct Tracker {
	int* live;
	explicit Tracker(int* l) : live(l) { ++*live; }
	Tracker(const Tracker& o) : live(o.live) { ++*live; }
	Tracker(Tracker&& o) noexcept : live(o.live) { ++*live; }
	Tracker& operator=(const Tracker&) = delete;
	Tracker& operator=(Tracker&&) = delete;
	~Tracker() { --*live; }
};

struct ThrowsOnCopy {
	ThrowsOnCopy() = default;
	ThrowsOnCopy(const ThrowsOnCopy&) { throw std::runtime_error("no copy"); }
	ThrowsOnCopy& operator=(const ThrowsOnCopy&) = delete;
	~ThrowsOnCopy() = default;
	int operator()() const { return 1; }
};

} // namespace callable_test

namespace Lua {

using namespace callable_test;

TEST(CallableTest, AFreeFunctionBecomesAGlobal) {
	State lua(State::LibBase);
	lua.binding.function<&doubled>("doubled");
	lua.loadAndExecuteScript("x = doubled(21)");
	EXPECT_EQ(readVar<int>(lua, "x"), 42);
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST(CallableTest, OverloadsBecomeOneGlobal) {
	State lua(State::LibBase);
	lua.binding.function<&doubled, &length>("f");
	lua.loadAndExecuteScript("a = f(4); b = f('abc')");
	EXPECT_EQ(readVar<int>(lua, "a"), 8);
	EXPECT_EQ(readVar<int>(lua, "b"), 3);
}

TEST(CallableTest, NoexceptFunctionsAndMethodsBind) {
	State lua(State::LibBase);
	lua.binding.function<&tripled>("tripled");
	auto mt = lua.binding.type<Counter>("Counter");
	mt.constructor();
	mt.method<&Counter::next>("next");
	mt.property<&Counter::value>("value");
	lua.loadAndExecuteScript("a = tripled(2); c = Counter(); c:next(); b = c:next(); v = c.value");
	EXPECT_EQ(readVar<int>(lua, "a"), 6);
	EXPECT_EQ(readVar<int>(lua, "b"), 2);
	EXPECT_EQ(readVar<int>(lua, "v"), 2);
}

TEST(CallableTest, LambdaWithCapture) {
	State lua(State::LibBase);
	const double factor = 2.5;
	int calls = 0;
	lua.binding.function("scale", [factor, &calls](double x) { ++calls; return x * factor; });
	lua.loadAndExecuteScript("a = scale(2); b = scale(4)");
	EXPECT_DOUBLE_EQ(readVar<double>(lua, "a"), 5.0);
	EXPECT_DOUBLE_EQ(readVar<double>(lua, "b"), 10.0);
	EXPECT_EQ(calls, 2);
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST(CallableTest, LambdaInATable) {
	State lua(State::LibBase);
	lua.binding.function("Util", "inc", [](int x) { return x + 1; });
	lua.binding.function<&doubled>("Util", "doubled");
	lua.loadAndExecuteScript("x = Util.inc(Util.doubled(3))");
	EXPECT_EQ(readVar<int>(lua, "x"), 7);
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST(CallableTest, MutableStateStaysWithTheFunction) {
	State lua(State::LibBase);
	lua.binding.function("next", [n = 0]() mutable { return ++n; });
	lua.binding.function("add", Accumulator{});
	lua.loadAndExecuteScript("next(); a = next(); add(1.5); b = add(2)");
	EXPECT_EQ(readVar<int>(lua, "a"), 2);
	EXPECT_DOUBLE_EQ(readVar<double>(lua, "b"), 3.5);
}

TEST(CallableTest, OtherCallables) {
	State lua(State::LibBase);
	const std::function<int(int)> fn = [](int x) { return x - 1; };
	int (*pointer)(int) = &doubled;
	lua.binding.function("fromStdFunction", fn);
	lua.binding.function("fromPointer", pointer);
	lua.binding.function("fromNoexcept", &tripled);
	lua.binding.function("moveOnly", [p = std::make_unique<int>(9)]() noexcept { return *p; });
	lua.loadAndExecuteScript("a = fromStdFunction(1); b = fromPointer(4); c = moveOnly(); d = fromNoexcept(1)");
	EXPECT_EQ(readVar<int>(lua, "a"), 0);
	EXPECT_EQ(readVar<int>(lua, "b"), 8);
	EXPECT_EQ(readVar<int>(lua, "c"), 9);
	EXPECT_EQ(readVar<int>(lua, "d"), 3);
}

TEST(CallableTest, ParametersAndResultsAsForFreeFunctions) {
	State lua(State::LibBase);
	lua.binding.function("divmod", [](int a, int b) { return std::make_tuple(a / b, a % b); });
	lua.binding.function("greet", [](const std::string& name, std::optional<int> times) {
		return name + std::to_string(times.value_or(1));
	});
	lua.binding.function("apply", [](const std::function<int(int)>& f, int x) { return f(x); });
	lua.binding.function("nothing", [] {});
	lua.loadAndExecuteScript(R"(
		q, r = divmod(17, 5)
		g = greet("x") .. greet("y", 3)
		a = apply(function(v) return v * 10 end, 4)
		n = select("#", nothing())
	)");
	EXPECT_EQ(readVar<int>(lua, "q"), 3);
	EXPECT_EQ(readVar<int>(lua, "r"), 2);
	EXPECT_EQ(readVar<std::string>(lua, "g"), "x1y3");
	EXPECT_EQ(readVar<int>(lua, "a"), 40);
	EXPECT_EQ(readVar<int>(lua, "n"), 0);
}

TEST(CallableTest, ErrorsReachTheScript) {
	State lua(State::LibBase);
	lua.binding.function("scale", [](double x) { return x; });
	lua.binding.function("fail", []() -> int { throw std::runtime_error("broken"); });
	lua.loadAndExecuteScript("ok1, e1 = pcall(scale, 'text'); ok2, e2 = pcall(fail)");
	EXPECT_FALSE(readVar<bool>(lua, "ok1"));
	EXPECT_NE(readVar<std::string>(lua, "e1").find("number expected, got string"), std::string::npos);
	EXPECT_FALSE(readVar<bool>(lua, "ok2"));
	EXPECT_NE(readVar<std::string>(lua, "e2").find("broken"), std::string::npos);
}

TEST(CallableTest, EmptyFunctionsAreRefused) {
	State lua(State::LibBase);
	EXPECT_THROW(lua.binding.function("f", std::function<int()>{}), std::invalid_argument);
	int (*null)(int) = nullptr;
	EXPECT_THROW(lua.binding.function("f", null), std::invalid_argument);
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST(CallableTest, AThrowingCopyLeavesTheStackClean) {
	State lua(State::LibBase);
	const ThrowsOnCopy callable;
	EXPECT_THROW(lua.binding.function("f", callable), std::runtime_error);
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST(CallableTest, AGlobalThatIsNoTableThrows) {
	State lua(State::LibBase);
	lua.variables.write("Util", 5);
	EXPECT_THROW(lua.binding.function("Util", "f", [] { return 1; }), std::runtime_error);
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST(CallableTest, DestroyedWhenUnreachable) {
	int live = 0;
	State lua(State::LibBase);
	lua.binding.function("f", [t = Tracker(&live)] { return *t.live; });
	EXPECT_EQ(live, 1);
	lua.collectGarbage();
	EXPECT_EQ(live, 1);
	lua.loadAndExecuteScript("x = f(); f = nil");
	EXPECT_EQ(readVar<int>(lua, "x"), 1);
	lua.collectGarbage();
	EXPECT_EQ(live, 0);
}

TEST(CallableTest, DestroyedWithTheVm) {
	int live = 0;
	{
		State lua(State::LibBase);
		lua.binding.function("f", [t = Tracker(&live)] { return 1; });
		EXPECT_EQ(live, 1);
	}
	EXPECT_EQ(live, 0);
}

TEST(CallableTest, MayReplaceItselfWhileRunning) {
	int live = 0;
	State lua(State::LibBase);
	lua.binding.function("f", [&lua, t = Tracker(&live)] {
		lua.binding.function("f", [] { return 2; });
		lua.collectGarbage();
		return *t.live;
	});
	lua.loadAndExecuteScript("a = f(); b = f()");
	EXPECT_EQ(readVar<int>(lua, "a"), 1);
	EXPECT_EQ(readVar<int>(lua, "b"), 2);
	lua.collectGarbage();
	EXPECT_EQ(live, 0);
}

TEST(CallableTest, OutlivesTheWrapperThatRegisteredIt) {
	State lua(State::LibBase);
	{
		State other(lua.getState());
		other.binding.function("f", [s = std::string("still here, longer than any inline buffer")] { return s; });
	}
	lua.loadAndExecuteScript("x = f()");
	EXPECT_EQ(readVar<std::string>(lua, "x"), "still here, longer than any inline buffer");
}

// The VM's finalizers run in reverse order: one set up before the callable
// existed runs after the callable was destroyed.
TEST(CallableTest, ALaterFinalizerCannotReachADestroyedCallable) {
	int live = 0;
	int calls = 0;
	{
		State lua(State::LibBase);
		lua.loadAndExecuteScript("guard = setmetatable({}, { __gc = function() pcall(f) end })");
		lua.binding.function("f", [&calls, t = Tracker(&live)] { return ++calls; });
	}
	EXPECT_EQ(live, 0);
	EXPECT_EQ(calls, 0);
}

TEST(CallableTest, ScriptsCannotDestroyACallable) {
	int live = 0;
	State lua(State::LibBase | State::LibDebug);
	lua.binding.function("f", [t = Tracker(&live)] { return *t.live; });
	lua.loadAndExecuteScript(R"(
		local _, box = debug.getupvalue(f, 1)
		debug.getmetatable(box).__gc(box)
		x = f()
	)");
	EXPECT_EQ(live, 1);
	EXPECT_EQ(readVar<int>(lua, "x"), 1);
}

} // namespace Lua
