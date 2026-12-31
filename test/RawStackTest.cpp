#include <gtest/gtest.h>

#include <luaembed/Bind.hpp>
#include <luaembed/RawStack.hpp>
#include <luaembed/State.hpp>
#include <lua/lua.hpp>

#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

// Lua::RawStack: typed access to Lua's stack next to the C API.

namespace Lua {
namespace {

using Status = LuaError::Status;

static_assert(!std::is_convertible_v<lua_State*, RawStack>);
static_assert(!std::is_convertible_v<State&, RawStack>);

struct Node {
	explicit Node(int v) : value(v) {}
	int value;
};

struct RawStackTest : ::testing::Test {
	State lua{State::LibBase | State::LibCoroutine};
	RawStack stack{lua};
	MemoryLogger& log = lua.diagnostics.installLogger<MemoryLogger>();
	std::string lastMessage() const { return log.entries().empty() ? "" : log.entries().back().message.raw(); }
};

TEST_F(RawStackTest, PushReadPop) {
	EXPECT_EQ(stack.size(), 0);
	EXPECT_EQ(stack.push(1, 2.5, "text", std::string("a\0b", 3), true, std::optional<int>{}), 6);
	EXPECT_EQ(stack.size(), 6);
	EXPECT_EQ(stack.get<int>(1), 1);
	EXPECT_EQ(stack.get<double>(2), 2.5);
	EXPECT_EQ(stack.get<std::string>(3), "text");
	EXPECT_EQ(stack.get<std::string>(-3), std::string("a\0b", 3));
	EXPECT_TRUE(stack.get<bool>(-2));
	EXPECT_EQ(stack.type(), Type::Nil);
	EXPECT_EQ(stack.type(1), Type::Number);
	EXPECT_EQ(stack.type(7), Type::None);
	stack.pop();
	EXPECT_EQ(stack.type(), Type::Boolean);
	stack.pop(5);
	EXPECT_EQ(stack.size(), 0);
}

TEST_F(RawStackTest, GlobalsRefsAndValues) {
	stack.push(7);
	stack.setGlobal("n");
	EXPECT_EQ(stack.size(), 0);
	EXPECT_EQ(lua.variables.read<int>("n"), 7);
	EXPECT_EQ(stack.pushGlobal("n"), Type::Number);
	EXPECT_EQ(stack.pushGlobal("missing"), Type::Nil);

	const LuaRef ref = stack.ref(1);
	EXPECT_EQ(ref.get<int>(), 7);

	const std::vector<Value> values = stack.values();
	ASSERT_EQ(values.size(), 2u);
	EXPECT_EQ(values[0].getType(), Type::Number);
	EXPECT_EQ(values[1].getType(), Type::Nil);
	EXPECT_EQ(stack.size(), 2);
	stack.pop(2);
}

// The number of results is known only at run time.
int countTo(lua_State* L) {
	RawStack s(L);
	const int last = s.get<int>(1);
	luaL_checkstack(L, last, "too many results");
	int results = 0;
	for (int i = 1; i <= last; ++i) results += s.push(i);
	return results;
}

TEST_F(RawStackTest, InANativeFunction) {
	lua.registerNativeFunction<&countTo>("countTo");
	EXPECT_EQ(lua.loadAndExecuteScript("n = select('#', countTo(100)); a, b, c = countTo(2)"), Status::Ok);
	EXPECT_EQ(lua.variables.read<int>("n"), 100);
	EXPECT_EQ(lua.variables.read<int>("b"), 2);
	EXPECT_EQ(lua.loadAndExecuteScript("assert(c == nil and select('#', countTo(0)) == 0)"), Status::Ok);

	// In a coroutine: the stack is the one of the calling thread.
	EXPECT_EQ(lua.loadAndExecuteScript("x, y = coroutine.wrap(function() return countTo(2) end)()"), Status::Ok);
	EXPECT_EQ(lua.variables.read<int>("y"), 2);

	EXPECT_EQ(lua.loadAndExecuteScript("countTo('three')"), Status::RuntimeError);
	EXPECT_NE(lastMessage().find("bad argument #1 to 'countTo' (number expected, got string)"),
	          std::string::npos) << lastMessage();
}

TEST_F(RawStackTest, ObjectsAndMetatables) {
	EXPECT_THROW(stack.createObject<Node>(1), std::logic_error);
	EXPECT_EQ(stack.size(), 0);
	lua.binding.type<Node>("Node");
	Node* node = stack.createObject<Node>(5);
	EXPECT_EQ(stack.get<Node*>(-1), node);
	EXPECT_EQ(node->value, 5);
	stack.pop();

	lua.createMetaTable("Marked", [](Table& mt) { mt.setElement("mark", 3); });
	int* number = stack.createUserData<int>(8);
	EXPECT_EQ(*number, 8);
	EXPECT_FALSE(stack.assignMetaTable("Unknown"));
	EXPECT_EQ(stack.size(), 1);
	EXPECT_TRUE(stack.assignMetaTable("Marked"));
	EXPECT_EQ(stack.size(), 1);
	ASSERT_NE(luaL_getmetafield(lua.getState(), -1, "mark"), LUA_TNIL);
	EXPECT_EQ(stack.get<int>(-1), 3);
	stack.pop(2);
}

} // namespace
} // namespace Lua
