#include <Stack.hpp>

#include <Basics.hpp>
#include <Value.hpp>

namespace Lua {

void Stack<const std::string&>::push(lua_State* state, const std::string& value) {
	Basics::pushString(state, value.c_str(), value.length());
}

void Stack<Value>::push(lua_State* state, Value value) {
	Value::toStack(value, state);
}

} // namespace Lua