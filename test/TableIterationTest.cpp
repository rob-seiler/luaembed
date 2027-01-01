#include <gtest/gtest.h>

#include <luaembed/Bind.hpp>
#include <luaembed/LuaRef.hpp>
#include <luaembed/RawStack.hpp>
#include <luaembed/State.hpp>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

// LuaRef::fields and LuaRef::elements: tables in a range-based for.

namespace Lua {
namespace {

using Status = LuaError::Status;

struct Point {
	explicit Point(int v) : x(v) {}
	int x;
};

struct TableIterationTest : ::testing::Test {
	State lua{State::LibBase | State::LibString | State::LibCoroutine};

	LuaRef table(const std::string& constructor) {
		EXPECT_EQ(lua.loadAndExecuteScript("t = " + constructor), Status::Ok);
		return lua.variables.ref("t");
	}
	// Every test leaves the stack as it found it.
	void TearDown() override { EXPECT_EQ(RawStack(lua).size(), 0); }
};

TEST_F(TableIterationTest, FieldsWithTypes) {
	std::map<std::string, double> seen;
	for (auto [name, value] : table("{ force = 12.5, speed = 3 }").fields<std::string, double>()) seen[name] = value;
	EXPECT_EQ(seen, (std::map<std::string, double>{{"force", 12.5}, {"speed", 3.0}}));
}

TEST_F(TableIterationTest, FieldsAsRefsKeepEveryType) {
	std::set<std::string> types;
	std::vector<LuaRef> kept;
	for (auto [key, value] : table("{ 1, 'x', f = print, [true] = {}, [print] = 2.5 }").fields()) {
		types.insert(std::string(toString(key.type())) + "/" + toString(value.type()));
		kept.push_back(value);
	}
	EXPECT_EQ(types.size(), 5u);
	EXPECT_EQ(types.count(std::string(toString(Type::Function)) + "/" + toString(Type::Number)), 1u);
	ASSERT_EQ(kept.size(), 5u);
	EXPECT_EQ(lua.loadAndExecuteScript("t = nil collectgarbage()"), Status::Ok);
	for (const LuaRef& value : kept) EXPECT_FALSE(value.isNil()); // refs of their own
}

// The key is followed as Lua holds it, not as the C++ type it is read as.
TEST_F(TableIterationTest, KeysReadAsAnotherNumberType) {
	double sum = 0;
	int count = 0;
	for (auto [key, value] : table("{ 1, 1, [0.1] = 1, [2^53] = 1, x = nil }").fields<float, int>()) {
		sum += key;
		count += value;
	}
	EXPECT_EQ(count, 4);
	EXPECT_GT(sum, 9e15);
}

TEST_F(TableIterationTest, Elements) {
	std::vector<double> points;
	for (double point : table("{ 0.5, 1, 1.5, nil, 9, x = 7 }").elements<double>()) points.push_back(point);
	EXPECT_EQ(points, (std::vector<double>{0.5, 1.0, 1.5}));

	int nested = 0;
	for (const LuaRef& row : table("{ { 1, 2 }, { 3 } }").elements()) {
		for (int cell : row.elements<int>()) nested += cell;
	}
	EXPECT_EQ(nested, 6);

	std::string mixed;
	for (const auto& value : table("{ 1, 'a' }").elements<std::variant<int, std::string>>()) {
		mixed += std::holds_alternative<int>(value) ? "i" : "s";
	}
	EXPECT_EQ(mixed, "is");
}

TEST_F(TableIterationTest, EmptyTable) {
	const LuaRef empty = table("{}");
	for ([[maybe_unused]] auto field : empty.fields()) ADD_FAILURE();
	for ([[maybe_unused]] auto element : empty.elements()) ADD_FAILURE();
	EXPECT_TRUE(empty.fields().begin() == empty.fields().end());
}

TEST_F(TableIterationTest, BoundObjects) {
	lua.binding.type<Point>("Point").constructor<int>();
	int sum = 0;
	for (Point* p : table("{ Point(3), Point(4) }").elements<Point*>()) sum += p->x;
	EXPECT_EQ(sum, 7);
}

TEST_F(TableIterationTest, NotATable) {
	EXPECT_THROW((void)table("5").fields(), TypeMismatchException);
	EXPECT_THROW((void)table("'text'").elements(), TypeMismatchException);
	EXPECT_THROW((void)LuaRef().fields(), TypeMismatchException);
}

TEST_F(TableIterationTest, AnotherTypeNamesTheField) {
	const auto message = [](auto&& loop) -> std::string {
		try {
			loop();
		} catch (const TypeMismatchException& e) {
			return e.what();
		}
		return "no exception";
	};
	const LuaRef speed = table("{ speed = 'fast' }");
	EXPECT_EQ(message([&] { for (auto f : speed.fields<std::string, int>()) (void)f; }).find("field 'speed': "), 0u);
	EXPECT_EQ(message([&] { for (auto f : speed.fields<int, std::string>()) (void)f; }).find("key of field 'speed': "), 0u);
	const LuaRef list = table("{ 1, 2, {} }");
	EXPECT_EQ(message([&] { for (int e : list.elements<int>()) (void)e; }).find("element 3: "), 0u);
	EXPECT_EQ(message([&] { for (auto f : list.fields<int, int>()) (void)f; }).find("field 3: "), 0u);
}

TEST_F(TableIterationTest, TheBodyMayCallLuaAndLeave) {
	const LuaRef t = table("{ a = 1, b = 2, c = 3 }");
	ASSERT_EQ(lua.loadAndExecuteScript("function twice(x) return 2 * x end"), Status::Ok);
	int sum = 0;
	for (auto [key, value] : t.fields()) sum += lua.executeFunctionReturning<int>("twice", value).value_or(0);
	EXPECT_EQ(sum, 12);

	int steps = 0;
	for ([[maybe_unused]] auto field : t.fields()) {
		++steps;
		break;
	}
	EXPECT_EQ(steps, 1);
	EXPECT_THROW(for ([[maybe_unused]] auto field : t.fields()) throw std::runtime_error("stop"), std::runtime_error);
}

TEST_F(TableIterationTest, FieldsMayBeChangedAndCleared) {
	const LuaRef t = table("{}");
	for (int i = 0; i < 100; ++i) t.setField("k" + std::to_string(i), i);
	int count = 0;
	for (auto [key, value] : t.fields<std::string, int>()) {
		++count;
		if (value % 2 == 0) {
			t.setField(key, std::optional<int>{});
			lua.collectGarbage(); // the cleared key is dead in Lua's table
		} else {
			t.setField(key, -value);
		}
	}
	EXPECT_EQ(count, 100);
	int left = 0;
	for (auto [key, value] : t.fields<std::string, int>()) left += value < 0 ? 1 : 100;
	EXPECT_EQ(left, 50);
}

// A new field may rebuild the table; the current key is then gone if it was
// cleared, and Lua cannot go on: an exception, no abort.
TEST_F(TableIterationTest, AddingFieldsIsAnExceptionAtWorst) {
	const LuaRef t = table("{ a = 1, b = 2 }");
	EXPECT_THROW(
		for (auto [key, value] : t.fields<std::string, int>()) {
			t.setField(key, std::optional<int>{});
			for (int i = 0; i < 50; ++i) t.setField(i + 1000, 0);
		},
		std::logic_error);
}

TEST_F(TableIterationTest, Raw) {
	const LuaRef t = table("setmetatable({ 1 }, { __pairs = error, __index = function() return 1 end })");
	int count = 0;
	for ([[maybe_unused]] auto field : t.fields()) ++count;
	for ([[maybe_unused]] auto element : t.elements()) ++count;
	EXPECT_EQ(count, 2);
}

TEST_F(TableIterationTest, InABoundFunctionAndACoroutine) {
	lua.binding.function("sum", [](const LuaRef& values) {
		int sum = 0;
		for (int value : values.elements<int>()) sum += value;
		for (auto [key, value] : values.fields<int, int>()) sum += key * value;
		return sum;
	});
	EXPECT_EQ(lua.loadAndExecuteScript(R"(
		assert(sum({ 1, 2, 3 }) == 6 + 14)
		assert(coroutine.wrap(function() return sum({ 5 }) end)() == 10)
		local ok, message = pcall(sum, { 'x' })
		assert(not ok and message:find('element 1', 1, true), message)
	)"), Status::Ok);
}

TEST_F(TableIterationTest, IteratorsAreIndependent) {
	const LuaRef t = table("{ a = 1, b = 2, c = 3 }");
	const auto range = t.fields<std::string, int>();
	auto first = range.begin();
	auto second = first; // continues on its own from the same field
	++first;
	++first;
	int rest = 0;
	for (; second != range.end(); ++second) ++rest;
	EXPECT_EQ(rest, 3);
	++first;
	EXPECT_TRUE(first == range.end());
}

TEST(TableIterationLifetimeTest, TheStateIsGone) {
	auto lua = std::make_unique<State>();
	const LuaRef t = lua->newTable().set("a", 1);
	const auto range = t.fields();
	auto it = range.begin();
	lua.reset();
	EXPECT_THROW(++it, std::logic_error);
	EXPECT_THROW((void)range.begin(), std::logic_error);
}

} // namespace
} // namespace Lua
