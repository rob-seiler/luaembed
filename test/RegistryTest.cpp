#include <gtest/gtest.h>

#include <luaembed/Registry.hpp>
#include <luaembed/Value.hpp>

#include <lua/lua.hpp>

#include <map>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Lua {

class RegistryTest : public ::testing::Test {
public:
	RegistryTest() : m_state(luaL_newstate()), m_registry(m_state) {
		luaL_openlibs(m_state);
	}
	~RegistryTest() override { lua_close(m_state); }
	RegistryTest(const RegistryTest&) = delete;
	RegistryTest& operator=(const RegistryTest&) = delete;
protected:
	lua_State* m_state;
	Registry m_registry;
};

TEST_F(RegistryTest, setElement_getElement) {
	m_registry.setElement("test", 42);
	m_registry.setElement(43.5, true);

	EXPECT_EQ(m_registry.getElement("test"), Type::Number);
	EXPECT_EQ(Stack<int>::get(m_state, -1), 42);

	EXPECT_EQ(m_registry.getElement(43.5), Type::Boolean);
	EXPECT_EQ(Stack<bool>::get(m_state, -1), true);
}

// Integer keys of the registry belong to luaL_ref and Lua itself:
// LUA_RIDX_GLOBALS (2) is the globals table.
TEST_F(RegistryTest, integerKeysAreRefused) {
	const int top = lua_gettop(m_state);
	EXPECT_THROW(m_registry.setElement(LUA_RIDX_GLOBALS, "x"), std::invalid_argument);
	EXPECT_THROW(m_registry.setElement(2.0, "x"), std::invalid_argument); // stored as integer 2
	EXPECT_THROW(m_registry.setElement(Value(2), "x"), std::invalid_argument);
	EXPECT_THROW(m_registry.write(std::map<int, int>{{7, 1}}), std::invalid_argument);
	EXPECT_THROW(m_registry.write(std::map<Value, Value>{{Value(7), Value(1)}}), std::invalid_argument);
	EXPECT_EQ(lua_gettop(m_state), top);
	EXPECT_EQ(lua_rawgeti(m_state, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS), LUA_TTABLE);
	lua_pop(m_state, 1);
	EXPECT_EQ(lua_rawgeti(m_state, LUA_REGISTRYINDEX, 7), LUA_TNIL);
	lua_pop(m_state, 1);
}

TEST_F(RegistryTest, nullStringScriptKeyIsInvalid) {
	const char* key = nullptr;
	EXPECT_EQ(m_registry.loadScript(key, "x = 1"), LuaError::Status::InvalidKey);
	EXPECT_EQ(m_registry.getScript(key), LuaError::Status::InvalidKey);
	EXPECT_EQ(lua_gettop(m_state), 0);
}

// The unprotected rawset would raise on it.
TEST_F(RegistryTest, nanScriptKeyIsInvalid) {
	const double nan = std::numeric_limits<double>::quiet_NaN();
	EXPECT_EQ(m_registry.loadScript(nan, "x = 1"), LuaError::Status::InvalidKey);
	EXPECT_EQ(m_registry.getScript(nan), LuaError::Status::InvalidKey);
	EXPECT_EQ(lua_gettop(m_state), 0);
}

// One key, whatever the C++ type of the string or number.
TEST_F(RegistryTest, scriptKeyTypes) {
	enum class Script { Startup = 7 };
	EXPECT_EQ(m_registry.loadScript(std::string("tick"), "x = 1"), LuaError::Status::Ok);
	EXPECT_EQ(m_registry.loadScript(Script::Startup, "x = 1"), LuaError::Status::Ok);
	EXPECT_EQ(m_registry.loadScript(true, "x = 1"), LuaError::Status::Ok);
	EXPECT_EQ(lua_gettop(m_state), 0);
	EXPECT_EQ(m_registry.getScript("tick"), LuaError::Status::Ok);
	EXPECT_EQ(m_registry.getScript(std::string_view("tick")), LuaError::Status::Ok);
	EXPECT_EQ(m_registry.getScript(7.0), LuaError::Status::Ok);
	EXPECT_EQ(m_registry.getScript(true), LuaError::Status::Ok);
	EXPECT_EQ(m_registry.getScript(false), LuaError::Status::RuntimeError);
	lua_settop(m_state, 0);
}

TEST_F(RegistryTest, copyContentWithinOneVmIsANoOp) {
	m_registry.setElement("test", 42);
	Registry sameVm(m_state);
	EXPECT_TRUE(sameVm.copyContent(m_registry));
	EXPECT_EQ(m_registry.getElement("test"), Type::Number);
	EXPECT_EQ(Stack<int>::get(m_state, -1), 42);
	lua_pop(m_state, 1);
}

TEST_F(RegistryTest, loadScript) {
	const char* script = "print(\"Hello, World!\")";
	LuaError::Status res = m_registry.loadScript(1, script);
	ASSERT_EQ(res, LuaError::Status::Ok);

	res = m_registry.getScript(1);
	ASSERT_EQ(res, LuaError::Status::Ok);

	//just test if the function gets executed
	EXPECT_EQ(lua_pcall(m_state, 0, 0, 0), 0);
}

TEST_F(RegistryTest, loadScript_invalidSyntax) {
	const char* script = "print(\"Hello, World!\"";
	LuaError::Status res = m_registry.loadScript(1, script);
	EXPECT_EQ(res, LuaError::Status::SyntaxError);

	res = m_registry.getScript(1);
	EXPECT_EQ(res, LuaError::Status::RuntimeError);
}

TEST_F(RegistryTest, copyContent) {
	m_registry.setElement("test", 42);
	m_registry.setElement("bytes", std::string("a\0b", 3));
	m_registry.setElement("big", (std::int64_t{1} << 53) + 1); // not exact as a double
	m_registry.setElement(43.5, true);
	lua_pushstring(m_state, "test"); // integer keys are Lua's (luaL_ref): not copied
	lua_rawseti(m_state, LUA_REGISTRYINDEX, 42);

	lua_State* otherState = luaL_newstate();
	Registry cpy(otherState);
	cpy.copyContent(m_registry);

	EXPECT_EQ(m_registry.getElement("test"), Type::Number);
	EXPECT_EQ(Stack<int>::get(m_state, -1), 42);
	EXPECT_EQ(cpy.getElement("test"), Type::Number);
	EXPECT_EQ(Stack<int>::get(otherState, -1), 42);

	EXPECT_EQ(cpy.getElement("bytes"), Type::String);
	EXPECT_EQ(Stack<std::string>::get(otherState, -1), std::string("a\0b", 3));
	EXPECT_EQ(cpy.getElement("big"), Type::Number);
	EXPECT_EQ(Stack<std::int64_t>::get(otherState, -1), (std::int64_t{1} << 53) + 1);

	EXPECT_EQ(m_registry.getElement(43.5), Type::Boolean);
	EXPECT_EQ(Stack<bool>::get(m_state, -1), true);
	EXPECT_EQ(cpy.getElement(43.5), Type::Boolean);
	EXPECT_EQ(Stack<bool>::get(otherState, -1), true);

	EXPECT_EQ(cpy.getElement(42), Type::Nil);

	lua_close(otherState);
}

} // namespace Lua
