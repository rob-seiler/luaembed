#include <gtest/gtest.h>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include <luaembed/Bind.hpp>
#include <luaembed/RawStack.hpp>
#include <luaembed/Value.hpp>
#include <luaembed/State.hpp>

#include <lua/lua.hpp>

namespace Lua {

class ValueTest : public ::testing::Test {
};

TEST_F(ValueTest, ctor) {
    Value generic;
    EXPECT_EQ(Type::Nil, generic.getType());
    EXPECT_EQ("nil", generic.toString());
}

TEST_F(ValueTest, nullCStringIsNil) {
    const char* none = nullptr;
    Value generic(none);
    EXPECT_EQ(Type::Nil, generic.getType());
    EXPECT_EQ(Value(nullptr), generic);
}

TEST_F(ValueTest, ctor_withValue) {
    Value generic(42);
    EXPECT_EQ(Type::Number, generic.getType());
    EXPECT_EQ("42", generic.toString());
    EXPECT_EQ(42, generic.get<int>());
    EXPECT_EQ(Value(), generic.get(42));

    Value generic2(42.0);
    EXPECT_EQ(Type::Number, generic2.getType());
    EXPECT_DOUBLE_EQ(42.0, std::stod(generic2.toString()));
    EXPECT_EQ(42.0, generic2.get<double>());
    EXPECT_EQ(Value(), generic2.get(42.0));

    Value generic3(true);
    EXPECT_EQ(Type::Boolean, generic3.getType());
    EXPECT_EQ("true", generic3.toString());
    EXPECT_EQ(true, generic3.get<bool>());
    EXPECT_EQ(Value(), generic3.get(true));

    Value generic4(false);
    EXPECT_EQ(Type::Boolean, generic4.getType());
    EXPECT_EQ("false", generic4.toString());
    EXPECT_EQ(false, generic4.get<bool>());
    EXPECT_EQ(Value(), generic4.get(false));

    Value generic5("Hello, World!");
    EXPECT_EQ(Type::String, generic5.getType());
    EXPECT_EQ("Hello, World!", generic5.toString());
    EXPECT_EQ("Hello, World!", generic5.get<std::string>());
    EXPECT_EQ(Value(), generic5.get("Hello, World!"));

    Value generic6(nullptr);
    EXPECT_EQ(Type::Nil, generic6.getType());
    EXPECT_EQ("nil", generic6.toString());
    EXPECT_EQ(nullptr, generic6.get<std::nullptr_t>());
    EXPECT_EQ(Value(), generic6.get(nullptr));

    Value generic7((void*)0x12345678);
    EXPECT_EQ(Type::LightUserData, generic7.getType());
    EXPECT_EQ("lightuserdata", generic7.toString());
    EXPECT_EQ((void*)0x12345678, generic7.get<void*>());
    EXPECT_EQ(Value(), generic7.get((void*)0x12345678));
}

TEST_F(ValueTest, ctor_table) {
    std::map<Value, Value> table;
    table[Value(42)] = Value(42.0);
    table["Hello"] = "Hello";
    table["World"] = "World";

    Value generic(table);
    EXPECT_EQ(Type::Table, generic.getType());
    EXPECT_EQ(Value(42.0), generic.get(42));
    EXPECT_EQ(Value("Hello"), generic.get("Hello"));
    EXPECT_EQ(Value("World"), generic.get("World"));
    
    auto cpy = generic.get<std::map<Value, Value>>();
    EXPECT_EQ(42.0, cpy[Value(42)].get<double>());
    EXPECT_EQ("Hello", cpy["Hello"].get<std::string>());
    EXPECT_EQ("World", cpy["World"].get<std::string>());
}

TEST_F(ValueTest, get) {
    Value generic(42);
    EXPECT_EQ(42, generic.get<int>());

    Value generic2(42.0);
    EXPECT_EQ(42.0, generic2.get<double>());

    Value generic3(true);
    EXPECT_EQ(true, generic3.get<bool>());

    Value generic4(false);
    EXPECT_EQ(false, generic4.get<bool>());

    Value generic5("Hello, World!");
    EXPECT_EQ("Hello, World!", generic5.get<std::string>());

    Value generic6(nullptr);
    EXPECT_EQ(nullptr, generic6.get<std::nullptr_t>());

    Value generic7((void*)0x12345678);
    EXPECT_EQ((void*)0x12345678, generic7.get<void*>());
}

TEST_F(ValueTest, equals) {
    Value generic(42);
    Value generic2(42);
    EXPECT_TRUE(generic == generic2);

    // Numbers compare by value across subtypes, as in Lua (42 == 42.0);
    // the subtype itself is kept.
    Value generic3(42.0);
    EXPECT_TRUE(generic == generic3);
    EXPECT_TRUE(generic3.isDouble());
    EXPECT_FALSE(generic == Value(42.5));

    Value generic4("a");
    EXPECT_FALSE(generic == generic4);

    Value generic5("a");
    EXPECT_TRUE(generic4 == generic5);

    Value generic6(nullptr);
    Value generic7(nullptr);
    EXPECT_TRUE(generic6 == generic7);
}

TEST_F(ValueTest, lessThan) {
    Value generic(42);
    Value generic2(42);
    EXPECT_FALSE(generic < generic2);

    Value generic3(42.1);
    EXPECT_TRUE(generic < generic3);

    Value generic4("a");
    EXPECT_TRUE(generic < generic4);

    Value generic5("a");
    EXPECT_FALSE(generic4 < generic5);

    Value generic6(nullptr);
    Value generic7(nullptr);
    EXPECT_FALSE(generic6 < generic7);
}

TEST_F(ValueTest, fromStack_Integer) {
    State state;
    state.loadAndExecuteScript("a = 42");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Number, generic.getType());
    EXPECT_EQ(42, generic.get<int>());
}

TEST_F(ValueTest, fromStack_Double) {
    State state;
    state.loadAndExecuteScript("a = 42.0");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Number, generic.getType());
    EXPECT_EQ(42.0, generic.get<double>());
}

TEST_F(ValueTest, fromStack_String) {
    State state;
    state.loadAndExecuteScript("a = 'Hello, World!'");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::String, generic.getType());
    EXPECT_EQ("Hello, World!", generic.get<std::string>());
}

TEST_F(ValueTest, fromStack_Boolean) {
    State state;
    state.loadAndExecuteScript("a = true");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Boolean, generic.getType());
    EXPECT_EQ(true, generic.get<bool>());

    state.loadAndExecuteScript("a = false");

    lua_getglobal(state.getState(), "a");
    generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Boolean, generic.getType());
    EXPECT_EQ(false, generic.get<bool>());
}

TEST_F(ValueTest, fromStack_Nil) {
    State state;
    state.loadAndExecuteScript("a = nil");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Nil, generic.getType());
    EXPECT_EQ(nullptr, generic.get<std::nullptr_t>());
}

TEST_F(ValueTest, fromStack_Table) {
    State state;
    state.loadAndExecuteScript("a = { x = 1, y = 2, z = 3 }");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Table, generic.getType());
    EXPECT_EQ(Value(1), generic.get("x"));
    EXPECT_EQ(Value(2), generic.get("y"));
    EXPECT_EQ(Value(3), generic.get("z"));
}

TEST_F(ValueTest, fromStack_TableNested) {
    State state;
    state.loadAndExecuteScript("a = { x = 1, y = { a = 1, b = 2 } }");

    lua_getglobal(state.getState(), "a");
    Value generic = Value::fromStack(-1, state);
    EXPECT_EQ(Type::Table, generic.getType());
    EXPECT_EQ(Value(1), generic.get("x"));
    EXPECT_EQ(Value(1), generic.get("y").get("a"));
    EXPECT_EQ(Value(2), generic.get("y").get("b"));
}

// Value is a type like any other: globals, refs, paths, arguments, results.
TEST_F(ValueTest, readEverywhere) {
	State lua(State::LibBase);
	ASSERT_EQ(lua.loadAndExecuteScript(R"(
		t = { list = { 1, 2 }, name = 'n' }
		function make() return { ok = true } end
	)"), LuaError::Status::Ok);
	EXPECT_EQ(lua.variables.read<Value>("t")->get("name"), Value("n"));
	EXPECT_EQ(lua.variables.ref("t").get<Value>().get("list").get(2), Value(2));
	EXPECT_EQ(lua.variables["t"]["list"].tryGet<Value>()->get(1), Value(1));
	EXPECT_EQ(lua.executeFunctionReturning<Value>("make")->get("ok"), Value(true));
	for (const auto& [key, value] : lua.variables.ref("t").fields<std::string, Value>()) {
		EXPECT_EQ(value.isTable(), key == "list");
	}
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST_F(ValueTest, nilIsAValueAndAFunctionIsNot) {
	State lua(State::LibBase);
	EXPECT_EQ(lua.variables.read<Value>("missing"), std::optional<Value>(Value()));
	EXPECT_EQ(lua.variables.read<Value>("print"), std::nullopt);
	EXPECT_THROW((void)lua.variables.ref("print").get<Value>(), TypeMismatchException);
	using Setting = std::variant<Value, int>; // Value takes what no exact match does
	lua.variables.write("n", 3);
	lua.variables.write("s", "x");
	EXPECT_EQ(lua.variables.read<Setting>("n"), Setting(std::in_place_index<1>, 3));
	EXPECT_EQ(lua.variables.read<Setting>("s"), Setting(std::in_place_index<0>, "x"));
}

TEST_F(ValueTest, parameterOfABoundFunction) {
	State lua(State::LibBase);
	auto& errors = lua.diagnostics.installLogger<MemoryLogger>();
	lua.binding.function("echo", [](const Value& value) { return value; });
	EXPECT_EQ(lua.loadAndExecuteScript(R"(
		local copy = echo({ a = { b = 1.5 }, 'x' })
		assert(copy.a.b == 1.5 and copy[1] == 'x')
		assert(echo(nil) == nil and echo() == nil and echo(2) == 2)
	)"), LuaError::Status::Ok);
	EXPECT_TRUE(errors.entries().empty());

	EXPECT_NE(lua.loadAndExecuteScript("echo(print)"), LuaError::Status::Ok);
	EXPECT_NE(errors.entries().back().message.find("plain data expected, got function"), std::string::npos)
		<< errors.entries().back().message;
	EXPECT_NE(lua.loadAndExecuteScript("local t = {} t.t = t echo(t)"), LuaError::Status::Ok);
	EXPECT_NE(errors.entries().back().message.find("nested too deeply (or cyclic)"), std::string::npos)
		<< errors.entries().back().message;
	EXPECT_EQ(RawStack(lua).size(), 0);
}

TEST_F(ValueTest, outlivesTheState) {
	std::optional<Value> value;
	{
		State lua(State::LibNone);
		lua.loadAndExecuteScript("t = { a = { 'text' } }");
		value = lua.variables.read<Value>("t");
	}
	ASSERT_TRUE(value.has_value());
	EXPECT_EQ(value->get("a").get(1), Value("text"));
}

} //namespace Lua
